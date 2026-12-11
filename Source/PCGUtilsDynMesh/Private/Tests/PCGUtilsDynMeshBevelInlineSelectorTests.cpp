// Copyright Max Harris

// Inline Selectors on the process base (2026-12-11), with Bevel Edges' Filter By Face Angle as the first user, and
// Filter By Face Angle on by default.
//
// Bevel's filter used to run inside its operation: every incoming edge (or every mesh edge for a bare mesh) was
// tested with PCGUtilsDynMeshFaceAngles::TestEdge and the failures removed, keeping the order. It is now a
// Select | By Face Angle Selector the settings return from CreateInlineSelectors, ANDed in the shared resolver. These
// tests check the result is identical to the old filter: each case runs Bevel with the filter on, and a reference
// Bevel with the filter off fed exactly the edges the old code kept, in the order it kept them (a hand-filtered
// selection). The meshes must match element for element (same vertex and triangle IDs, positions and PolyGroup
// layers), which also proves the edge order the bevel walks did not change.

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Geometry/PCGUtilsDynMeshFaceAngles.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBevelInlineSelectorTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const FName MeshPin = TEXT("Mesh");
	const FName SelectorPin = TEXT("Selector");
	const FName OutPin = TEXT("Out");

	UPCGDynamicMeshData* MakeBox(double Size = 100.0)
	{
		auto* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, Size, Size, Size, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGDynamicMeshData* MakeCylinder()
	{
		auto* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 50.0f, 100.0f, 12, 0, true, EGeometryScriptPrimitiveOriginMode::Base);
		return Data;
	}

	const FDynamicMesh3& MeshOf(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	/** A Bevel node with the settings these tests vary; everything else at its defaults. */
	UPCGBevelEdgesSettings* MakeBevel(bool bFilter)
	{
		auto* Settings = NewObject<UPCGBevelEdgesSettings>();
		Settings->bFilterByFaceAngle = bFilter;
		Settings->BevelDistance.Constant = 5.0;
		return Settings;
	}

	TArray<FPCGTaggedData> Run(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Pins)
	{
		FPCGDataCollection Input;
		for (const auto& Pin : Pins) { auto& D = Input.TaggedData.Emplace_GetRef(); D.Pin = Pin.Key; D.Data = Pin.Value; }
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const auto Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true; Context->AsyncState.NumAvailableTasks = 1;
		for (int32 I = 0; I < 10; ++I) { if (Element->Execute(Context.Get())) { return Context->OutputData.TaggedData; } }
		return {};
	}

	TArray<const UPCGData*> Outputs(const TArray<FPCGTaggedData>& Data, FName Pin)
	{
		TArray<const UPCGData*> Found;
		for (const FPCGTaggedData& D : Data) { if (D.Pin == Pin && D.Data) { Found.Add(D.Data); } }
		return Found;
	}

	const UPCGDynamicMeshData* OutMesh(const TArray<FPCGTaggedData>& Data, int32 Index = 0)
	{
		const TArray<const UPCGData*> Found = Outputs(Data, OutPin);
		if (!Found.IsValidIndex(Index)) { return nullptr; }
		if (const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(Found[Index])) { return Selection->GetSourceMeshData(); }
		return Cast<UPCGDynamicMeshData>(Found[Index]);
	}

	/** Every edge (both stored forms) in mesh order: what the old filter tested for a bare mesh. */
	FGeometrySelection AllEdges(const FDynamicMesh3& Mesh)
	{
		FGeometrySelection Selection; Selection.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			Mesh.EnumerateTriEdgeIDsFromEdgeID(EdgeID, [&Selection](FMeshTriEdgeID ID) { Selection.Selection.Add(FGeoSelectionID::MeshEdge(ID).Encoded()); });
		}
		return Selection;
	}

	/** The old Bevel filter, by hand: drops stored edges whose edge fails TestEdge, keeping the order of the rest. */
	FGeometrySelection OldFilter(const FDynamicMesh3& Mesh, const FGeometrySelection& In, const FPCGUtilsDotComparison& Comparison, double ThresholdDot)
	{
		FGeometrySelection Out; Out.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
		for (const uint64 Encoded : In.Selection)
		{
			const FMeshTriEdgeID TriEdge(FGeoSelectionID(Encoded).GeometryID);
			if (!Mesh.IsTriangle(TriEdge.TriangleID)) { continue; }
			const int32 EdgeID = Mesh.GetTriEdge(TriEdge.TriangleID, TriEdge.TriEdgeIndex);
			if (PCGUtilsDynMeshFaceAngles::TestEdge(Mesh, EdgeID, Comparison, ThresholdDot)) { Out.Selection.Add(Encoded); }
		}
		return Out;
	}

	double DefaultThreshold()
	{
		double Threshold = 0.0; FText Error;
		PCGUtilsDynMeshFaceAngles::ResolveComparison(PCGUtilsDynMeshFaceAngles::MakeDefaultComparison(), nullptr, Threshold, Error);
		return Threshold;
	}

	UPCGDynamicMeshSelectionData* Bind(const UPCGDynamicMeshData* Data, FGeometrySelection Selection)
	{
		auto* Result = NewObject<UPCGDynamicMeshSelectionData>(); Result->Initialize(Data, MoveTemp(Selection)); return Result;
	}

	int32 UniqueEdges(const FDynamicMesh3& Mesh, const FGeometrySelection& Selection)
	{
		TSet<int32> Edges;
		for (const uint64 Encoded : Selection.Selection)
		{
			const FMeshTriEdgeID TriEdge(FGeoSelectionID(Encoded).GeometryID);
			Edges.Add(Mesh.GetTriEdge(TriEdge.TriangleID, TriEdge.TriEdgeIndex));
		}
		return Edges.Num();
	}

	/** Element for element: the same vertex IDs at the same positions, the same triangles by ID, the same PolyGroups and layers. */
	bool Identical(FAutomationTestBase& Test, const FString& What, const UPCGDynamicMeshData* A, const UPCGDynamicMeshData* B)
	{
		if (!Test.TestNotNull(What + TEXT(": filtered output"), A) || !Test.TestNotNull(What + TEXT(": reference output"), B)) { return false; }
		const FDynamicMesh3& MA = MeshOf(A); const FDynamicMesh3& MB = MeshOf(B);
		bool bOk = Test.TestEqual(What + TEXT(": vertex ID space"), MA.MaxVertexID(), MB.MaxVertexID())
			& Test.TestEqual(What + TEXT(": triangle ID space"), MA.MaxTriangleID(), MB.MaxTriangleID())
			& Test.TestEqual(What + TEXT(": triangle count"), MA.TriangleCount(), MB.TriangleCount());
		if (!bOk) { return false; }
		for (int32 V = 0; V < MA.MaxVertexID(); ++V)
		{
			if (MA.IsVertex(V) != MB.IsVertex(V) || (MA.IsVertex(V) && !MA.GetVertex(V).Equals(MB.GetVertex(V), 1.e-9)))
			{
				Test.AddError(FString::Printf(TEXT("%s: vertex %d differs"), *What, V)); return false;
			}
		}
		for (int32 T = 0; T < MA.MaxTriangleID(); ++T)
		{
			if (MA.IsTriangle(T) != MB.IsTriangle(T) || (MA.IsTriangle(T) && (MA.GetTriangle(T) != MB.GetTriangle(T) ||
				(MA.HasTriangleGroups() && MB.HasTriangleGroups() && MA.GetTriangleGroup(T) != MB.GetTriangleGroup(T)))))
			{
				Test.AddError(FString::Printf(TEXT("%s: triangle %d differs"), *What, T)); return false;
			}
		}
		const int32 LayersA = MA.HasAttributes() ? MA.Attributes()->NumPolygroupLayers() : 0;
		const int32 LayersB = MB.HasAttributes() ? MB.Attributes()->NumPolygroupLayers() : 0;
		if (!Test.TestEqual(What + TEXT(": PolyGroup layer count"), LayersA, LayersB)) { return false; }
		for (int32 L = 0; L < LayersA; ++L)
		{
			const auto* LA = MA.Attributes()->GetPolygroupLayer(L); const auto* LB = MB.Attributes()->GetPolygroupLayer(L);
			if (LA->GetName() != LB->GetName()) { Test.AddError(FString::Printf(TEXT("%s: layer %d name differs"), *What, L)); return false; }
			for (const int32 T : MA.TriangleIndicesItr())
			{
				if (LA->GetValue(T) != LB->GetValue(T)) { Test.AddError(FString::Printf(TEXT("%s: layer %s differs at triangle %d"), *What, *LA->GetName().ToString(), T)); return false; }
			}
		}
		return true;
	}

	/** Runs Settings with the filter on (Pins) and off (ReferencePins), on the same settings object (the automatic layer names match). */
	bool CompareOnOff(FAutomationTestBase& Test, const FString& What, UPCGBevelEdgesSettings* Settings,
		const TArray<TPair<FName, const UPCGData*>>& Pins, const TArray<TPair<FName, const UPCGData*>>& ReferencePins,
		TArray<FPCGTaggedData>* OutFiltered = nullptr, TArray<FPCGTaggedData>* OutReference = nullptr)
	{
		Settings->bFilterByFaceAngle = true;
		const TArray<FPCGTaggedData> Filtered = Run(Settings, Pins);
		Settings->bFilterByFaceAngle = false;
		const TArray<FPCGTaggedData> Reference = Run(Settings, ReferencePins);
		Settings->bFilterByFaceAngle = true;
		if (OutFiltered) { *OutFiltered = Filtered; }
		if (OutReference) { *OutReference = Reference; }
		const int32 Count = Outputs(Filtered, OutPin).Num();
		bool bOk = Test.TestEqual(What + TEXT(": same number of outputs"), Count, Outputs(Reference, OutPin).Num());
		for (int32 Index = 0; bOk && Index < Count; ++Index)
		{
			bOk = Identical(Test, FString::Printf(TEXT("%s, output %d"), *What, Index), OutMesh(Filtered, Index), OutMesh(Reference, Index));
		}
		return bOk;
	}

	void SetThreshold(UPCGDynamicMeshData* Data, double Value)
	{
		auto* Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		auto* Attribute = Domain->FindOrCreateAttribute<double>(TEXT("FaceAngleThreshold"), 0.0, false, false, true);
		Domain->AddEntry(); Attribute->SetValue(PCGFirstEntryKey, Value);
	}

	UPCGDynMeshNormalSelectionFactoryData* Upward()
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		return Factory;
	}

	FGeometrySelection EvaluateEdges(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* Data)
	{
		FPCGUtilsDynMeshSelectionDomain Domain; Domain.ElementType = EGeometryElementType::Edge;
		FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, MeshOf(Data), Domain);
		FGeometrySelection Selection;
		PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Factory, Evaluation, nullptr, Selection);
		return Selection;
	}

	const UPCGUtilsDynMeshBuilderFactoryData* BoxBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
	}
	const UPCGUtilsDynMeshBuilderFactoryData* CylinderBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGCylinderBuilderSettings>()->CreateFactory(nullptr));
	}
	const UPCGUtilsDynMeshBuilderFactoryData* StarBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineDefaultTest, "PCGUtils.DynMesh.BevelInlineSelector.DefaultOnLoadsOldOff", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineDefaultTest::RunTest(const FString&)
{
	auto* Fresh = NewObject<UPCGBevelEdgesSettings>();
	TestTrue(TEXT("A new Bevel node filters by face angle"), Fresh->bFilterByFaceAngle);
	TestTrue(TEXT("The class default filters by face angle"), GetDefault<UPCGBevelEdgesSettings>()->bFilterByFaceAngle);

	// Saved data from a node left at the default: the default (on) is not written, so the load decides.
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive Archive(Writer, false);
		Fresh->Serialize(Archive);
	}
	auto Load = [&Bytes](int32 Version)
	{
		auto* Loaded = NewObject<UPCGBevelEdgesSettings>();
		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		Reader.SetCustomVersion(FPCGUtilsCustomVersion::GUID, Version, TEXT("PCGUtilsVer"));
		FObjectAndNameAsStringProxyArchive Archive(Reader, true);
		Loaded->Serialize(Archive);
		return Loaded->bFilterByFaceAngle;
	};
	TestFalse(TEXT("A node saved before the default changed loads with the filter off (its old default)"),
		Load(FPCGUtilsCustomVersion::BevelFaceAngleFilterOnByDefault - 1));
	TestTrue(TEXT("A node saved since loads with the filter on"), Load(FPCGUtilsCustomVersion::LatestVersion));
	TestTrue(TEXT("Duplicating keeps the current value"), DuplicateObject(Fresh, GetTransientPackage())->bFilterByFaceAngle);

	// What the default means: a box keeps its 12 creases (not the 6 flat diagonals), a 12-sided cylinder only its cap rims.
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	const auto* Box = MakeBox(); const auto* Cylinder = MakeCylinder();
	const auto Comparison = PCGUtilsDynMeshFaceAngles::MakeDefaultComparison();
	TestEqual(TEXT("Box: the default keeps 12 of 18 edges"), UniqueEdges(MeshOf(Box), OldFilter(MeshOf(Box), AllEdges(MeshOf(Box)), Comparison, DefaultThreshold())), 12);
	TestEqual(TEXT("12-sided cylinder: the default keeps only the 24 cap rim edges"),
		UniqueEdges(MeshOf(Cylinder), OldFilter(MeshOf(Cylinder), AllEdges(MeshOf(Cylinder)), Comparison, DefaultThreshold())), 24);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineBareTest, "PCGUtils.DynMesh.BevelInlineSelector.BareMeshMatchesOldFilter", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineBareTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	const auto Comparison = PCGUtilsDynMeshFaceAngles::MakeDefaultComparison();
	for (const UPCGDynamicMeshData* Data : { static_cast<const UPCGDynamicMeshData*>(MakeBox()), static_cast<const UPCGDynamicMeshData*>(MakeCylinder()) })
	{
		const FString What = MeshOf(Data).TriangleCount() == 12 ? TEXT("Box") : TEXT("Cylinder");
		// Old: every edge in mesh order, failures removed. Reference: that list as a selection, filter off.
		const auto* Reference = Bind(Data, OldFilter(MeshOf(Data), AllEdges(MeshOf(Data)), Comparison, DefaultThreshold()));
		auto* Settings = MakeBevel(true);
		CompareOnOff(*this, What + TEXT(" bare"), Settings, { { MeshPin, Data } }, { { MeshPin, Reference } });
		Settings->ClampMode = EPCGUtilsDynMeshAmountClampMode::SelectionIsland;
		CompareOnOff(*this, What + TEXT(" bare, Clamp Mode Selection Island"), Settings, { { MeshPin, Data } }, { { MeshPin, Reference } });
		Settings->ClampMode = EPCGUtilsDynMeshAmountClampMode::WholeMesh;
		CompareOnOff(*this, What + TEXT(" bare, Clamp Mode Whole Mesh"), Settings, { { MeshPin, Data } }, { { MeshPin, Reference } });
		Settings->ClampMode = EPCGUtilsDynMeshAmountClampMode::Regional;
		Settings->bClampOverlap = false;
		CompareOnOff(*this, What + TEXT(" bare, no Clamp Overlap"), Settings, { { MeshPin, Data } }, { { MeshPin, Reference } });

		// Filter off on a bare mesh still bevels every edge (Require Selection is off on Bevel).
		auto* Off = MakeBevel(false);
		const auto* All = OutMesh(Run(Off, { { MeshPin, Data } }));
		const auto* Filtered = OutMesh(Run(Settings, { { MeshPin, Data } }));
		if (TestNotNull(What + TEXT(": filter off bevels"), All) && TestNotNull(What + TEXT(": filter on bevels"), Filtered))
		{
			TestTrue(What + TEXT(": filter off bevels more edges than filter on"), MeshOf(All).TriangleCount() > MeshOf(Filtered).TriangleCount());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineSelectionTest, "PCGUtils.DynMesh.BevelInlineSelector.SelectionAndSelectorMatchOldFilter", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	const auto Comparison = PCGUtilsDynMeshFaceAngles::MakeDefaultComparison();
	const double Threshold = DefaultThreshold();
	const auto* Data = MakeCylinder(); const FDynamicMesh3& Mesh = MeshOf(Data);

	// Incoming Selection data, stored in reverse mesh order (so the order the bevel walks is not the mesh's), with one
	// stored form per edge: every third edge, creased or flat.
	FGeometrySelection Incoming; Incoming.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
	TArray<int32> EdgeIDs; for (const int32 E : Mesh.EdgeIndicesItr()) { EdgeIDs.Add(E); }
	for (int32 Index = EdgeIDs.Num() - 1; Index >= 0; Index -= 3)
	{
		Incoming.Selection.Add(FGeoSelectionID::MeshEdge(Mesh.GetTriEdgeIDFromEdgeID(EdgeIDs[Index])).Encoded());
	}
	auto* Settings = MakeBevel(true);
	CompareOnOff(*this, TEXT("Incoming selection"), Settings,
		{ { MeshPin, Bind(Data, Incoming) } }, { { MeshPin, Bind(Data, OldFilter(Mesh, Incoming, Comparison, Threshold)) } });

	// Selector pin on a bare mesh: the old code filtered the Selector's result.
	const auto* Up = Upward();
	const FGeometrySelection PinResult = EvaluateEdges(Up, Data);
	TestTrue(TEXT("The upward Selector picks flat cap edges too (so the filter has something to remove)"),
		UniqueEdges(Mesh, PinResult) > UniqueEdges(Mesh, OldFilter(Mesh, PinResult, Comparison, Threshold)));
	CompareOnOff(*this, TEXT("Selector pin"), Settings,
		{ { MeshPin, Data }, { SelectorPin, Up } }, { { MeshPin, Bind(Data, OldFilter(Mesh, PinResult, Comparison, Threshold)) } });

	// Both: incoming INTERSECT Selector (the resolver's own intersection), then the filter.
	FGeometrySelection Both = Incoming; Both.Selection = Incoming.Selection.Intersect(PinResult.Selection);
	CompareOnOff(*this, TEXT("Incoming selection and Selector pin"), Settings,
		{ { MeshPin, Bind(Data, Incoming) }, { SelectorPin, Up } }, { { MeshPin, Bind(Data, OldFilter(Mesh, Both, Comparison, Threshold)) } });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineEmptyTest, "PCGUtils.DynMesh.BevelInlineSelector.EmptyFilterStillEmits", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineEmptyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	const auto* Data = MakeBox(); const FDynamicMesh3& Mesh = MeshOf(Data);
	FGeometrySelection Flat; Flat.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
	for (const int32 E : Mesh.EdgeIndicesItr())
	{
		const FIndex2i T = Mesh.GetEdgeT(E);
		if (Mesh.GetTriNormal(T.A).Dot(Mesh.GetTriNormal(T.B)) > 0.99) { Flat.Selection.Add(FGeoSelectionID::MeshEdge(Mesh.GetTriEdgeIDFromEdgeID(E)).Encoded()); }
	}
	FGeometrySelection None; None.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
	auto* Settings = MakeBevel(true);
	Settings->PointFilletOutput.bEnabled = true; Settings->EdgeFilletOutput.bEnabled = true;
	TArray<FPCGTaggedData> Filtered, Reference;
	CompareOnOff(*this, TEXT("Only flat edges selected"), Settings, { { MeshPin, Bind(Data, Flat) } }, { { MeshPin, Bind(Data, None) } }, &Filtered, &Reference);
	const auto* Out = OutMesh(Filtered);
	if (TestNotNull(TEXT("The mesh is still emitted"), Out)) { TestEqual(TEXT("Nothing was beveled"), MeshOf(Out).TriangleCount(), 12); }
	for (const FName Pin : { PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin, FName(TEXT("Point Fillet")), FName(TEXT("Edge Fillet")) })
	{
		TestEqual(FString::Printf(TEXT("%s emitted as before"), *Pin.ToString()), Outputs(Filtered, Pin).Num(), Outputs(Reference, Pin).Num());
		TestEqual(FString::Printf(TEXT("%s emitted"), *Pin.ToString()), Outputs(Filtered, Pin).Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineOutputsTest, "PCGUtils.DynMesh.BevelInlineSelector.OutputsAndLaterSteps", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	const auto Comparison = PCGUtilsDynMeshFaceAngles::MakeDefaultComparison();
	const auto* Data = MakeBox();
	const auto* Reference = Bind(Data, OldFilter(MeshOf(Data), AllEdges(MeshOf(Data)), Comparison, DefaultThreshold()));

	// Result, Point Fillet and Edge Fillet: the region layer they read is compared by Identical, the pins here.
	auto* Settings = MakeBevel(true);
	Settings->PointFilletOutput.bEnabled = true; Settings->EdgeFilletOutput.bEnabled = true; Settings->BevelFacesOutput.bEnabled = true;
	Settings->bOutputSelectionData = true;
	TArray<FPCGTaggedData> Filtered, Ref;
	CompareOnOff(*this, TEXT("Box with every selection output"), Settings, { { MeshPin, Data } }, { { MeshPin, Reference } }, &Filtered, &Ref);
	for (const FName Pin : { PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin, FName(TEXT("Point Fillet")), FName(TEXT("Edge Fillet")), FName(TEXT("Bevel Faces")) })
	{
		TestEqual(FString::Printf(TEXT("%s emitted"), *Pin.ToString()), Outputs(Filtered, Pin).Num(), 1);
	}
	const auto* OutSelection = Outputs(Filtered, OutPin).Num() ? Cast<UPCGDynamicMeshSelectionData>(Outputs(Filtered, OutPin)[0]) : nullptr;
	const auto* RefSelection = Outputs(Ref, OutPin).Num() ? Cast<UPCGDynamicMeshSelectionData>(Outputs(Ref, OutPin)[0]) : nullptr;
	if (TestNotNull(TEXT("Output Selection Data emitted"), OutSelection) && TestNotNull(TEXT("Reference selection emitted"), RefSelection))
	{
		TestTrue(TEXT("Output Selection Data is the same result faces"), OutSelection->GetSelection().Selection.Num() == RefSelection->GetSelection().Selection.Num() &&
			OutSelection->GetSelection().Selection.Includes(RefSelection->GetSelection().Selection));
	}

	// Filter By Edge Length runs after the face-angle filter: it sees the 12 creases, not all 18 edges. A 100 cm box with a
	// 60 cm bevel and factor 2 (120 cm needed) removes every run, and the warning counts what it saw.
	auto* Long = MakeBevel(true);
	Long->BevelDistance.Constant = 60.0; Long->bFilterByEdgeLength = true;
	AddExpectedMessage(TEXT("Filter By Edge Length removed all 12 selected edges"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const auto* Unbeveled = OutMesh(Run(Long, { { MeshPin, Data } }));
	if (TestNotNull(TEXT("Edge length filter emits the mesh"), Unbeveled)) { TestEqual(TEXT("Edge length filter removed every crease"), MeshOf(Unbeveled).TriangleCount(), 12); }

	// Require Selection still asks for Selection data or a Selector: the inline filter does not count.
	auto* Required = MakeBevel(true); Required->bRequireSelection = true;
	AddExpectedMessage(TEXT("requires either DynMesh Selection data or a connected Selector"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestNull(TEXT("Require Selection skips a bare mesh even with the filter on"), OutMesh(Run(Required, { { MeshPin, Data } })));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineAttributeTest, "PCGUtils.DynMesh.BevelInlineSelector.DataThresholdPerInput", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineAttributeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	auto* A = MakeBox(); auto* B = MakeBox();
	SetThreshold(A, 60.0); SetThreshold(B, 120.0);
	auto* Settings = MakeBevel(true);
	Settings->FaceAngleComparison.bUnsignedComparison = false;
	Settings->FaceAngleComparison.ThresholdInput = EPCGUtilsPointInputValueType::Attribute;
	TestFalse(TEXT("An @Data threshold refuses Builders"), Settings->SupportsDeferredBuilderProcessing());

	// Each input reads its own threshold: 60 keeps the 90 degree creases, 120 keeps none.
	FPCGUtilsDotComparison ForA = Settings->FaceAngleComparison; double DotA = 0, DotB = 0; FText Error;
	TestTrue(TEXT("A's threshold resolves"), PCGUtilsDynMeshFaceAngles::ResolveComparison(ForA, A, DotA, Error));
	TestTrue(TEXT("B's threshold resolves"), PCGUtilsDynMeshFaceAngles::ResolveComparison(ForA, B, DotB, Error));
	const auto* RefA = Bind(A, OldFilter(MeshOf(A), AllEdges(MeshOf(A)), ForA, DotA));
	const auto* RefB = Bind(B, OldFilter(MeshOf(B), AllEdges(MeshOf(B)), ForA, DotB));
	TestEqual(TEXT("60 degrees keeps 12 edges"), UniqueEdges(MeshOf(A), RefA->GetSelection()), 12);
	TestEqual(TEXT("120 degrees keeps none"), UniqueEdges(MeshOf(B), RefB->GetSelection()), 0);
	CompareOnOff(*this, TEXT("Per-input @Data thresholds"), Settings, { { MeshPin, A }, { MeshPin, B } }, { { MeshPin, RefA }, { MeshPin, RefB } });

	// A missing attribute fails that input only, never falling back to the constant.
	auto* Missing = MakeBox();
	AddExpectedError(TEXT("threshold attribute '@Data.FaceAngleThreshold' does not exist"), EAutomationExpectedErrorFlags::Contains, 1, false);
	AddExpectedError(TEXT("one of the node's own filters"), EAutomationExpectedErrorFlags::Contains, 1, false);
	const TArray<FPCGTaggedData> Partial = Run(Settings, { { MeshPin, A }, { MeshPin, Missing } });
	TestEqual(TEXT("Only the input with the attribute is emitted"), Outputs(Partial, OutPin).Num(), 1);

	// Builders are refused while the threshold is read from @Data, with Bevel's own reason.
	AddExpectedError(TEXT("reads the Face Normal Comparison threshold from @Data"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("A Builder input is refused"), Outputs(Run(Settings, { { MeshPin, BoxBuilder() } }), OutPin).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineDeferredTest, "PCGUtils.DynMesh.BevelInlineSelector.DeferredCapture", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineDeferredTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	auto Decorate = [this](UPCGBevelEdgesSettings* Settings)
	{
		const TArray<const UPCGData*> Found = Outputs(Run(Settings, { { MeshPin, BoxBuilder() } }), OutPin);
		return Found.Num() ? Cast<UPCGUtilsDynMeshProcessBuilderFactoryData>(Found[0]) : nullptr;
	};
	auto* Settings = MakeBevel(true);
	const auto* On = Decorate(Settings);
	Settings->FaceAngleComparison.DegreesConstant = 60.0;
	const auto* Changed = Decorate(Settings);
	Settings->bFilterByFaceAngle = false;
	const auto* Off = Decorate(Settings);
	if (!TestNotNull(TEXT("Filter on emits a Builder"), On) || !TestNotNull(TEXT("Changed comparison emits a Builder"), Changed) ||
		!TestNotNull(TEXT("Filter off emits a Builder"), Off)) { return false; }
	TestEqual(TEXT("The decorator captures the inline Selector"), On->InlineSelectors.Num(), 1);
	TestTrue(TEXT("It is a By Face Angle Selector"), On->InlineSelectors.Num() == 1 && On->InlineSelectors[0]->IsA<UPCGDynMeshFaceAngleSelectionFactoryData>());
	TestEqual(TEXT("No inline Selector with the filter off"), Off->InlineSelectors.Num(), 0);
	TestNotEqual(TEXT("Changing the comparison changes the operation configuration"), On->OperationConfigCrc, Changed->OperationConfigCrc);
	TestNotEqual(TEXT("Changing the comparison changes the Builder's cache identity"),
		On->GetOrComputeCrc(true).GetValue(), Changed->GetOrComputeCrc(true).GetValue());
	TestNotEqual(TEXT("Turning the filter off changes the Builder's cache identity"),
		On->GetOrComputeCrc(true).GetValue(), Off->GetOrComputeCrc(true).GetValue());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGBevelInlineParityTest, "PCGUtils.DynMesh.BevelInlineSelector.BuilderParity", PCGUtilsDynMeshBevelInlineSelectorTests::Flags)
bool FPCGBevelInlineParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelInlineSelectorTests;
	using namespace PCGUtilsDynMeshBuilderParity;
	auto Step = [](UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr)
	{
		FStep Result; Result.Settings = Settings; Result.Selector = Selector; return Result;
	};
	auto Check = [this](const FString& What, const FReport& Report)
	{
		TestTrue(What + TEXT(": produced a mesh"), !Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("%s: Builder chain matches realised mesh (%s)"), *What, *Report.Summary()), Report.Matches());
	};
	for (const auto& Leaf : { TPair<FString, const UPCGUtilsDynMeshBuilderFactoryData*>(TEXT("Box"), BoxBuilder()),
		TPair<FString, const UPCGUtilsDynMeshBuilderFactoryData*>(TEXT("Cylinder"), CylinderBuilder()),
		TPair<FString, const UPCGUtilsDynMeshBuilderFactoryData*>(TEXT("Star"), StarBuilder()) })
	{
		Check(Leaf.Key + TEXT(" -> Bevel (filter on)"), Run(Leaf.Value, { Step(MakeBevel(true)) }));
		Check(Leaf.Key + TEXT(" -> Bevel (filter on) [Upward]"), Run(Leaf.Value, { Step(MakeBevel(true), Upward()) }));
		Check(Leaf.Key + TEXT(" -> Extrude [Upward] -> Bevel (filter on)"),
			Run(Leaf.Value, { Step(NewObject<UPCGDynMeshExtrudeSettings>(), Upward()), Step(MakeBevel(true)) }));
	}
	return true;
}

#endif
