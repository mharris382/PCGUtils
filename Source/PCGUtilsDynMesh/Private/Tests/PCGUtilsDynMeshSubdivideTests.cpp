// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Topology/PCGDynMeshSubdivide.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "MeshBoundaryLoops.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Serialization/ArchiveCrc32.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshSubdivideTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags SubdivideTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const FName SubdivideIn = TEXT("In");

	/** A 100 cm cube, one PolyGroup per side (the Catmull-Clark cage), 12 triangles. Steps add flat subdivisions. */
	UPCGDynamicMeshData* MakeSubdivideBox(const FTransform& Transform = FTransform::Identity, UPCGDynamicMeshData* Into = nullptr)
	{
		UPCGDynamicMeshData* Data = Into ? Into : NewObject<UPCGDynamicMeshData>();
		FGeometryScriptPrimitiveOptions Options;
		Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), Options, Transform, 100.0f, 100.0f, 100.0f, 0, 0, 0);
		return Data;
	}

	/** A flat 100 x 100 grid, 10 x 10 cells (200 triangles), one boundary loop. */
	UPCGDynamicMeshData* MakeSubdivideGrid()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 10, 10);
		return Data;
	}

	const FDynamicMesh3& SubdivideMeshOf(const UPCGData* Data)
	{
		const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		const UPCGDynamicMeshData* Mesh = Selection ? Selection->GetSourceMeshData() : CastChecked<UPCGDynamicMeshData>(Data);
		return *Mesh->GetDynamicMesh()->GetMeshPtr();
	}

	UPCGDynMeshSubdivideSettings* MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod Method, int32 Level)
	{
		UPCGDynMeshSubdivideSettings* Settings = NewObject<UPCGDynMeshSubdivideSettings>();
		Settings->Method = Method;
		Settings->Level = Level;
		return Settings;
	}

	/** Runs the node and returns its main (Out) outputs. */
	TArray<FPCGTaggedData> RunSubdivide(UPCGSettings* Settings, const UPCGData* Input)
	{
		FPCGDataCollection Collection;
		FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
		Tagged.Pin = SubdivideIn;
		Tagged.Data = Input;
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				TArray<FPCGTaggedData> Out;
				for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
				{
					if (Output.Pin == PCGPinConstants::DefaultOutputLabel) { Out.Add(Output); }
				}
				return Out;
			}
		}
		return {};
	}

	UPCGDynamicMeshSelectionData* SelectTriangles(UPCGDynamicMeshData* Data, TFunctionRef<bool(const FDynamicMesh3&, int32)> Predicate, int32& OutCount)
	{
		const FDynamicMesh3& Mesh = SubdivideMeshOf(Data);
		FGeometrySelection Selection;
		Selection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
		OutCount = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Predicate(Mesh, TriangleID))
			{
				Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
				++OutCount;
			}
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Data, MoveTemp(Selection));
		return SelectionData;
	}

	int32 CountSubdivideBoundaryEdges(const FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0; }
		return Count;
	}

	/** Boundary edges not lying on the grid's outer square: each one is a crack. */
	int32 CountInteriorBoundaryEdges(const FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			if (!Mesh.IsBoundaryEdge(EdgeID)) { continue; }
			const FVector3d Mid = Mesh.GetEdgePoint(EdgeID, 0.5);
			const bool bOnRim = FMath::IsNearlyEqual(FMath::Abs(Mid.X), 50.0, 1e-3) || FMath::IsNearlyEqual(FMath::Abs(Mid.Y), 50.0, 1e-3);
			Count += bOnRim ? 0 : 1;
		}
		return Count;
	}

	/** Gives a mesh every attribute kind the node promises to keep: UV 0 and normals (from the primitive), material IDs, colours, a named PolyGroup layer and a named weight layer. */
	void AddSubdivideAttributes(UPCGDynamicMeshData* Data)
	{
		Data->GetMutableDynamicMesh()->EditMesh([](FDynamicMesh3& Mesh)
		{
			Mesh.EnableAttributes();
			FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
			Attributes->EnableMaterialID();
			Attributes->EnablePrimaryColors();
			Attributes->SetNumPolygroupLayers(1);
			Attributes->GetPolygroupLayer(0)->SetName(TEXT("Tag"));
			Attributes->SetNumWeightLayers(1);
			Attributes->GetWeightLayer(0)->SetName(TEXT("W"));
			FDynamicMeshColorOverlay* Colors = Attributes->PrimaryColors();
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				Attributes->GetMaterialID()->SetValue(TriangleID, 3);
				Attributes->GetPolygroupLayer(0)->SetValue(TriangleID, 7);
				const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
				FIndex3i Elements;
				for (int32 Corner = 0; Corner < 3; ++Corner) { Elements[Corner] = Colors->AppendElement(FVector4f(0.25f, 0.5f, 0.75f, 1.0f)); }
				Colors->SetTriangle(TriangleID, Elements);
			}
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				const float Weight = 0.5f;
				Attributes->GetWeightLayer(0)->SetValue(VertexID, &Weight);
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideCountsTest, "PCGUtils.DynMesh.Subdivide.TriangleCounts",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideCountsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	UPCGDynamicMeshData* Box = MakeSubdivideBox();
	UTEST_EQUAL(TEXT("The box has 12 triangles"), SubdivideMeshOf(Box).TriangleCount(), 12);

	struct FCase { EPCGUtilsDynMeshSubdivideMethod Method; int32 Level; int32 Expected; };
	const FCase Cases[] = {
		// (Level + 1)^2 per triangle.
		{ EPCGUtilsDynMeshSubdivideMethod::Uniform, 1, 12 * 4 },
		{ EPCGUtilsDynMeshSubdivideMethod::Uniform, 2, 12 * 9 },
		{ EPCGUtilsDynMeshSubdivideMethod::Uniform, 3, 12 * 16 },
		{ EPCGUtilsDynMeshSubdivideMethod::PN, 1, 12 * 4 },
		{ EPCGUtilsDynMeshSubdivideMethod::PN, 2, 12 * 9 },
		// The whole mesh selected, concentric rings: 6 triangles per triangle at level 1, 13 at level 2 (measured).
		{ EPCGUtilsDynMeshSubdivideMethod::Selective, 1, 12 * 6 },
		{ EPCGUtilsDynMeshSubdivideMethod::Selective, 2, 12 * 13 },
		// 4 per pass.
		{ EPCGUtilsDynMeshSubdivideMethod::Loop, 1, 12 * 4 },
		{ EPCGUtilsDynMeshSubdivideMethod::Loop, 2, 12 * 16 },
		// The cage is 6 quads (one PolyGroup per side): 6 x 4^Level quads, two triangles each.
		{ EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 1, 6 * 4 * 2 },
		{ EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 2, 6 * 16 * 2 },
		{ EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 3, 6 * 64 * 2 },
	};
	for (const FCase& Case : Cases)
	{
		const FString Name = FString::Printf(TEXT("%s level %d"), *UEnum::GetDisplayValueAsText(Case.Method).ToString(), Case.Level);
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(MakeSubdivideSettings(Case.Method, Case.Level), Box);
		if (!TestEqual(*FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& Out = SubdivideMeshOf(Outputs[0].Data);
		TestEqual(*FString::Printf(TEXT("%s: triangle count"), *Name), Out.TriangleCount(), Case.Expected);
		TestEqual(*FString::Printf(TEXT("%s: still closed"), *Name), CountSubdivideBoundaryEdges(Out), 0);
	}
	TestEqual(TEXT("The input is not changed"), SubdivideMeshOf(Box).TriangleCount(), 12);

	// Flat methods keep the shape; smoothing methods pull the corners in.
	auto MaxX = [&](UPCGDynMeshSubdivideSettings* Settings)
	{
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(Settings, Box);
		return Outputs.Num() == 1 ? SubdivideMeshOf(Outputs[0].Data).GetBounds().Max.X : -1.0;
	};
	TestTrue(TEXT("Uniform keeps the box's bounds"), FMath::IsNearlyEqual(MaxX(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Uniform, 2)), 50.0, 1e-3));
	UPCGDynMeshSubdivideSettings* Bilinear = MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 2);
	Bilinear->bSmooth = false;
	TestTrue(TEXT("Catmull-Clark with Smooth off keeps the box's bounds"), FMath::IsNearlyEqual(MaxX(Bilinear), 50.0, 1e-3));
	TestTrue(TEXT("Catmull-Clark smooths the box inwards"), MaxX(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 2)) < 49.0);
	TestTrue(TEXT("Loop smooths the box inwards"), MaxX(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Loop, 2)) < 49.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideSelectiveTest, "PCGUtils.DynMesh.Subdivide.SelectiveLimitsAndStaysClosed",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideSelectiveTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	UPCGDynamicMeshData* Grid = MakeSubdivideGrid();
	const FDynamicMesh3& In = SubdivideMeshOf(Grid);
	// A block in the middle: it shares edges with unselected faces on every side.
	int32 SelectedCount = 0;
	UPCGDynamicMeshSelectionData* Selection = SelectTriangles(Grid, [](const FDynamicMesh3& Mesh, int32 TriangleID)
	{
		const FVector3d C = Mesh.GetTriCentroid(TriangleID);
		return FMath::Abs(C.X) < 20.0 && FMath::Abs(C.Y) < 20.0;
	}, SelectedCount);
	UTEST_TRUE(TEXT("Some faces are selected"), SelectedCount > 0 && SelectedCount < In.TriangleCount());

	auto CountFar = [](const FDynamicMesh3& Mesh)
	{
		// Faces two cells or more away from the block: Selective must not touch them.
		int32 Count = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const FVector3d C = Mesh.GetTriCentroid(TriangleID);
			Count += (FMath::Abs(C.X) > 30.0 || FMath::Abs(C.Y) > 30.0) ? 1 : 0;
		}
		return Count;
	};

	for (const int32 Level : { 1, 3 })
	{
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Selective, Level), Selection);
		if (!TestEqual(*FString::Printf(TEXT("Level %d: one output"), Level), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& Out = SubdivideMeshOf(Outputs[0].Data);
		TestTrue(*FString::Printf(TEXT("Level %d: the selected block got denser (%d -> %d triangles)"), Level, In.TriangleCount(), Out.TriangleCount()),
			Out.TriangleCount() >= In.TriangleCount() - SelectedCount + SelectedCount * (Level + 1) * (Level + 1));
		TestEqual(*FString::Printf(TEXT("Level %d: faces away from the block are untouched"), Level), CountFar(Out), CountFar(In));
		TestEqual(*FString::Printf(TEXT("Level %d: no crack (no boundary edge inside the grid)"), Level), CountInteriorBoundaryEdges(Out), 0);
		FMeshBoundaryLoops Loops(&Out, true);
		TestEqual(*FString::Printf(TEXT("Level %d: still one boundary loop"), Level), Loops.Loops.Num(), 1);
		TestEqual(*FString::Printf(TEXT("Level %d: the outer boundary is unchanged"), Level), CountSubdivideBoundaryEdges(Out), CountSubdivideBoundaryEdges(In));
	}

	// The other methods, given a selection that cuts through the surface, warn with the shared-edge count and subdivide it
	// with Selective: the same mesh Selective makes, closed (2026-12-10; they refused it before).
	const TArray<FPCGTaggedData> SelectiveOutputs = RunSubdivide(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Selective, 1), Selection);
	UTEST_EQUAL(TEXT("Selective level 1: one output"), SelectiveOutputs.Num(), 1);
	const int32 SelectiveCount = SubdivideMeshOf(SelectiveOutputs[0].Data).TriangleCount();
	for (const EPCGUtilsDynMeshSubdivideMethod Method : { EPCGUtilsDynMeshSubdivideMethod::Uniform, EPCGUtilsDynMeshSubdivideMethod::PN,
		EPCGUtilsDynMeshSubdivideMethod::Loop })
	{
		const FString Name = UEnum::GetDisplayValueAsText(Method).ToString();
		AddExpectedMessage(TEXT("edges of the selection are shared with unselected faces"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(MakeSubdivideSettings(Method, 1), Selection);
		if (!TestEqual(*FString::Printf(TEXT("%s with a cutting selection: still one output"), *Name), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& Out = SubdivideMeshOf(Outputs[0].Data);
		TestEqual(*FString::Printf(TEXT("%s with a cutting selection: subdivided as Selective"), *Name), Out.TriangleCount(), SelectiveCount);
		TestEqual(*FString::Printf(TEXT("%s with a cutting selection: no crack"), *Name), CountInteriorBoundaryEdges(Out), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideIslandsTest, "PCGUtils.DynMesh.Subdivide.WholePartSelections",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideIslandsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	// Two separate boxes; select the one at +X.
	UPCGDynamicMeshData* Boxes = MakeSubdivideBox(FTransform(FVector(-200.0, 0.0, 0.0)));
	MakeSubdivideBox(FTransform(FVector(200.0, 0.0, 0.0)), Boxes);
	UTEST_EQUAL(TEXT("Two boxes, 24 triangles"), SubdivideMeshOf(Boxes).TriangleCount(), 24);
	int32 SelectedCount = 0;
	UPCGDynamicMeshSelectionData* Selection = SelectTriangles(Boxes, [](const FDynamicMesh3& Mesh, int32 TriangleID)
	{
		return Mesh.GetTriCentroid(TriangleID).X > 0.0;
	}, SelectedCount);
	UTEST_EQUAL(TEXT("One box selected"), SelectedCount, 12);

	struct FCase { EPCGUtilsDynMeshSubdivideMethod Method; int32 SelectedBecomes; };
	for (const FCase& Case : { FCase{ EPCGUtilsDynMeshSubdivideMethod::Uniform, 48 }, FCase{ EPCGUtilsDynMeshSubdivideMethod::PN, 48 },
		FCase{ EPCGUtilsDynMeshSubdivideMethod::Loop, 48 }, FCase{ EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 48 } })
	{
		const FString Name = UEnum::GetDisplayValueAsText(Case.Method).ToString();
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(MakeSubdivideSettings(Case.Method, 1), Selection);
		if (!TestEqual(*FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& Out = SubdivideMeshOf(Outputs[0].Data);
		int32 Left = 0, Right = 0;
		for (const int32 TriangleID : Out.TriangleIndicesItr()) { (Out.GetTriCentroid(TriangleID).X > 0.0 ? Right : Left) += 1; }
		TestEqual(*FString::Printf(TEXT("%s: the unselected box is untouched"), *Name), Left, 12);
		TestEqual(*FString::Printf(TEXT("%s: the selected box is subdivided"), *Name), Right, Case.SelectedBecomes);
		TestEqual(*FString::Printf(TEXT("%s: both boxes stay closed"), *Name), CountSubdivideBoundaryEdges(Out), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideCageTest, "PCGUtils.DynMesh.Subdivide.CatmullClarkCage",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideCageTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	// The cage on a named layer: default PolyGroups all one group, layer "Cage" one group per side.
	UPCGDynamicMeshData* Box = MakeSubdivideBox();
	Box->GetMutableDynamicMesh()->EditMesh([](FDynamicMesh3& Mesh)
	{
		Mesh.EnableAttributes();
		Mesh.Attributes()->SetNumPolygroupLayers(1);
		Mesh.Attributes()->GetPolygroupLayer(0)->SetName(TEXT("Cage"));
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			Mesh.Attributes()->GetPolygroupLayer(0)->SetValue(TriangleID, Mesh.GetTriangleGroup(TriangleID));
			Mesh.SetTriangleGroup(TriangleID, 1);
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);

	UPCGDynMeshSubdivideSettings* Layered = MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 2);
	Layered->PolyGroupLayer = TEXT("Cage");
	const TArray<FPCGTaggedData> Outputs = RunSubdivide(Layered, Box);
	UTEST_EQUAL(TEXT("Layer Cage: one output"), Outputs.Num(), 1);
	TestEqual(TEXT("Layer Cage: 6 quads x 16 x 2 triangles"), SubdivideMeshOf(Outputs[0].Data).TriangleCount(), 6 * 16 * 2);

	AddExpectedError(TEXT("Catmull-Clark cannot subdivide the PolyGroup cage: a PolyGroup has no boundary (a closed part made of one group)."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Default PolyGroups (one group): refused"), RunSubdivide(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 1), Box).Num(), 0);

	UPCGDynMeshSubdivideSettings* Missing = MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::CatmullClark, 1);
	Missing->PolyGroupLayer = TEXT("Nope");
	AddExpectedError(TEXT("PolyGroup Layer 'Nope' is not on the mesh (its PolyGroup layers: Cage)."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Missing layer: refused"), RunSubdivide(Missing, Box).Num(), 0);

	AddExpectedError(TEXT("Level is 0; it must be 1 or more."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Level 0: refused"), RunSubdivide(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Uniform, 0), Box).Num(), 0);
	AddExpectedError(TEXT("Level is 7; Loop allows at most 6 passes"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Loop level 7: refused"), RunSubdivide(MakeSubdivideSettings(EPCGUtilsDynMeshSubdivideMethod::Loop, 7), Box).Num(), 0);
	TestTrue(TEXT("Every method is available in the editor"), UPCGDynMeshSubdivideSettings::IsMethodAvailable(EPCGUtilsDynMeshSubdivideMethod::CatmullClark)
		&& UPCGDynMeshSubdivideSettings::IsMethodAvailable(EPCGUtilsDynMeshSubdivideMethod::Loop));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideAttributesTest, "PCGUtils.DynMesh.Subdivide.AttributesPreserved",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideAttributesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	UPCGDynamicMeshData* Box = MakeSubdivideBox();
	AddSubdivideAttributes(Box);

	for (const EPCGUtilsDynMeshSubdivideMethod Method : { EPCGUtilsDynMeshSubdivideMethod::Uniform, EPCGUtilsDynMeshSubdivideMethod::PN,
		EPCGUtilsDynMeshSubdivideMethod::Selective, EPCGUtilsDynMeshSubdivideMethod::CatmullClark, EPCGUtilsDynMeshSubdivideMethod::Loop })
	{
		const FString Name = UEnum::GetDisplayValueAsText(Method).ToString();
		const TArray<FPCGTaggedData> Outputs = RunSubdivide(MakeSubdivideSettings(Method, 1), Box);
		if (!TestEqual(*FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& Out = SubdivideMeshOf(Outputs[0].Data);
		if (!TestTrue(*FString::Printf(TEXT("%s: has attributes"), *Name), Out.HasAttributes())) { continue; }
		const FDynamicMeshAttributeSet* A = Out.Attributes();
		int32 UnsetUV = 0, UnsetNormal = 0, UnsetColor = 0, WrongMaterial = 0, WrongTag = 0, WrongWeight = 0;
		const bool bUV = A->NumUVLayers() > 0, bNormals = A->PrimaryNormals() != nullptr, bColors = A->HasPrimaryColors();
		const bool bMaterial = A->HasMaterialID();
		const FDynamicMeshPolygroupAttribute* Tag = A->NumPolygroupLayers() > 0 ? A->GetPolygroupLayer(0) : nullptr;
		const FDynamicMeshWeightAttribute* Weight = A->NumWeightLayers() > 0 ? A->GetWeightLayer(0) : nullptr;
		for (const int32 TriangleID : Out.TriangleIndicesItr())
		{
			UnsetUV += (bUV && !A->GetUVLayer(0)->IsSetTriangle(TriangleID)) ? 1 : 0;
			UnsetNormal += (bNormals && !A->PrimaryNormals()->IsSetTriangle(TriangleID)) ? 1 : 0;
			UnsetColor += (bColors && !A->PrimaryColors()->IsSetTriangle(TriangleID)) ? 1 : 0;
			WrongMaterial += (bMaterial && A->GetMaterialID()->GetValue(TriangleID) != 3) ? 1 : 0;
			WrongTag += (Tag && Tag->GetValue(TriangleID) != 7) ? 1 : 0;
		}
		for (const int32 VertexID : Out.VertexIndicesItr())
		{
			float Value = 0.0f;
			if (Weight) { Weight->GetValue(VertexID, &Value); }
			WrongWeight += (Weight && !FMath::IsNearlyEqual(Value, 0.5f, 1e-4f)) ? 1 : 0;
		}
		TestTrue(*FString::Printf(TEXT("%s: UV channel 0 kept, set on every face"), *Name), bUV && UnsetUV == 0);
		TestTrue(*FString::Printf(TEXT("%s: normals kept, set on every face"), *Name), bNormals && UnsetNormal == 0);
		TestTrue(*FString::Printf(TEXT("%s: colours kept, set on every face"), *Name), bColors && UnsetColor == 0);
		TestTrue(*FString::Printf(TEXT("%s: material IDs kept"), *Name), bMaterial && WrongMaterial == 0);
		TestTrue(*FString::Printf(TEXT("%s: PolyGroup layer 'Tag' kept with its name and values"), *Name), Tag && Tag->GetName() == FName(TEXT("Tag")) && WrongTag == 0);
		TestTrue(*FString::Printf(TEXT("%s: weight layer 'W' kept with its name and values"), *Name), Weight && Weight->GetName() == FName(TEXT("W")) && WrongWeight == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideCacheKeyTest, "PCGUtils.DynMesh.Subdivide.CacheKeyFollowsSettings",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideCacheKeyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	// The node's cache key: the settings CRC PCG caches, invalidated as the editor does after an edit.
	auto Crc = [](UPCGDynMeshSubdivideSettings* Settings)
	{
		Settings->OnSettingsChangedDelegate.Broadcast(Settings, EPCGChangeType::Settings);
		return Settings->GetSettingsCrc().GetValue();
	};
	// One node, changed and changed back: the key follows each setting and returns with it.
	UPCGDynMeshSubdivideSettings* Settings = NewObject<UPCGDynMeshSubdivideSettings>();
	const uint32 Base = Crc(Settings);
	TestEqual(TEXT("The key is stable"), Crc(Settings), Base);
	struct FChange { const TCHAR* Name; TFunction<void(UPCGDynMeshSubdivideSettings*)> Apply; };
	const FChange Changes[] = {
		{ TEXT("Method"), [](UPCGDynMeshSubdivideSettings* S) { S->Method = EPCGUtilsDynMeshSubdivideMethod::Loop; } },
		{ TEXT("Level"), [](UPCGDynMeshSubdivideSettings* S) { S->Level = 2; } },
		{ TEXT("Recompute Normals"), [](UPCGDynMeshSubdivideSettings* S) { S->bRecomputeNormals = false; } },
		{ TEXT("PolyGroup Layer"), [](UPCGDynMeshSubdivideSettings* S) { S->PolyGroupLayer = TEXT("Cage"); } },
		{ TEXT("Smooth"), [](UPCGDynMeshSubdivideSettings* S) { S->bSmooth = false; } },
		{ TEXT("Boundary"), [](UPCGDynMeshSubdivideSettings* S) { S->Boundary = EPCGUtilsDynMeshSubdivideBoundary::SmoothCorners; } },
		{ TEXT("Normals"), [](UPCGDynMeshSubdivideSettings* S) { S->Normals = EPCGUtilsDynMeshSubdivideNormals::Generated; } },
		{ TEXT("New PolyGroups"), [](UPCGDynMeshSubdivideSettings* S) { S->bNewPolyGroups = true; } },
	};
	for (const FChange& Change : Changes)
	{
		UPCGDynMeshSubdivideSettings* Defaults = NewObject<UPCGDynMeshSubdivideSettings>();
		Change.Apply(Settings);
		TestNotEqual(*FString::Printf(TEXT("%s changes the key"), Change.Name), Crc(Settings), Base);
		// Back to the defaults (copy every Subdivide setting from a fresh node).
		Settings->Method = Defaults->Method; Settings->Level = Defaults->Level; Settings->bRecomputeNormals = Defaults->bRecomputeNormals;
		Settings->PolyGroupLayer = Defaults->PolyGroupLayer; Settings->bSmooth = Defaults->bSmooth; Settings->Boundary = Defaults->Boundary;
		Settings->Normals = Defaults->Normals; Settings->bNewPolyGroups = Defaults->bNewPolyGroups;
		TestEqual(*FString::Printf(TEXT("%s changed back restores the key"), Change.Name), Crc(Settings), Base);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSubdivideBuilderParityTest, "PCGUtils.DynMesh.Subdivide.BuilderParity",
	PCGUtilsDynMeshSubdivideTests::SubdivideTestFlags)
bool FPCGUtilsDynMeshSubdivideBuilderParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSubdivideTests;
	using namespace PCGUtilsDynMeshBuilderParity;
	const UPCGUtilsDynMeshBuilderFactoryData* Box = Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
	if (!TestNotNull(TEXT("A Box Builder"), Box)) { return false; }
	for (const EPCGUtilsDynMeshSubdivideMethod Method : { EPCGUtilsDynMeshSubdivideMethod::Uniform, EPCGUtilsDynMeshSubdivideMethod::PN,
		EPCGUtilsDynMeshSubdivideMethod::Selective, EPCGUtilsDynMeshSubdivideMethod::Loop })
	{
		FStep Step;
		Step.Settings = MakeSubdivideSettings(Method, 1);
		const FReport Report = Run(Box, { Step });
		TestTrue(*FString::Printf(TEXT("%s: Builder chain equals the realised mesh (%s)"), *UEnum::GetDisplayValueAsText(Method).ToString(), *Report.Summary()),
			Report.Matches() && !Report.BothEmpty());
	}
	return true;
}

#endif
