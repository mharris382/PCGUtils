// Copyright Max Harris
//
// Bevel Edges (2026-12-10): the Point Fillet / Edge Fillet Selector outputs and Filter By Edge Length.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBevelFilletTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	void FilletAppendBox(UPCGDynamicMeshData* Data, double Size, const FVector& Center, int32 Steps = 0)
	{
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform(Center), Size, Size, Size, Steps, Steps, Steps, EGeometryScriptPrimitiveOriginMode::Center);
	}
	UPCGDynamicMeshData* FilletBox(double Size = 100, int32 Steps = 0)
	{
		auto* Data = NewObject<UPCGDynamicMeshData>();
		FilletAppendBox(Data, Size, FVector::ZeroVector, Steps);
		return Data;
	}
	const FDynamicMesh3& FilletMesh(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	FPCGDataCollection FilletRun(UPCGSettings* Settings, const UPCGData* Data)
	{
		FPCGDataCollection Input;
		FPCGTaggedData& Main = Input.TaggedData.Emplace_GetRef();
		Main.Data = Data;
		Main.Pin = TEXT("Mesh");
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 10; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}
	const UPCGData* FilletOut(const FPCGDataCollection& Output, FName Pin = TEXT("Out"))
	{
		const TArray<FPCGTaggedData> Values = Output.GetInputsByPin(Pin);
		return Values.Num() == 1 ? Values[0].Data.Get() : nullptr;
	}
	const UPCGDynamicMeshData* FilletResultMesh(const UPCGData* Data)
	{
		const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		return Selection ? Selection->GetSourceMeshData() : Cast<UPCGDynamicMeshData>(Data);
	}
	TSet<int32> FilletSelect(const UPCGData* SelectorData, const UPCGDynamicMeshData* Data, EGeometryElementType Type)
	{
		TSet<int32> IDs;
		const auto* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(SelectorData);
		if (!Selector || !Data) { return IDs; }
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		const FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, FilletMesh(Data), Domain);
		FGeometrySelection Selection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Evaluation, nullptr, Selection) || Selection.IsEmpty()) { return IDs; }
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> Array;
		Script.ConvertToMeshIndexArray(FilletMesh(Data), Array, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		IDs.Append(Array);
		return IDs;
	}
	TSet<int32> FilletResultFaces(const FPCGDataCollection& Output)
	{
		TSet<int32> Triangles;
		if (const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(FilletOut(Output)))
		{
			for (const uint64 ID : Selection->GetSelection().Selection) { Triangles.Add(FGeoSelectionID(ID).GeometryID); }
		}
		return Triangles;
	}
	/**
	 * Bevel width of a box of half-size Half centred at the origin, from its vertices with |X| below Limit. After a chamfer
	 * every corner vertex sits Width in from the box on two axes and on the box on the third (eg (40, 40, 50) for a 10 bevel
	 * of a 100 box), so Width = Half - the largest middle |coordinate|. An unbeveled corner gives 0.
	 */
	double FilletBoxWidth(const FDynamicMesh3& Mesh, double Half, double Limit)
	{
		double MaxMiddle = 0.0;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector3d P = Mesh.GetVertex(VertexID);
			if (FMath::Abs(P.X) >= Limit) { continue; }
			double C[3] = { FMath::Abs(P.X), FMath::Abs(P.Y), FMath::Abs(P.Z) };
			Algo::Sort(C);
			MaxMiddle = FMath::Max(MaxMiddle, C[1]);
		}
		return Half - MaxMiddle;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBevelFilletOutputsTest, "PCGUtils.DynMesh.BevelFillet.BoxCornersAndStrips", PCGUtilsDynMeshBevelFilletTests::Flags)
bool FPCGDynMeshBevelFilletOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelFilletTests;
	auto* Settings = NewObject<UPCGBevelEdgesSettings>();
	TestFalse(TEXT("Point Fillet is off by default"), Settings->PointFilletOutput.bEnabled);
	TestFalse(TEXT("Edge Fillet is off by default"), Settings->EdgeFilletOutput.bEnabled);
	Settings->bFilterByFaceAngle = true; // the 12 box edges, not the flat diagonals
	Settings->BevelDistance.Constant = 10;
	Settings->bOutputSelectionData = true;
	Settings->PointFilletOutput.bEnabled = Settings->EdgeFilletOutput.bEnabled = true;
	Settings->BevelFacesOutput.bEnabled = Settings->BevelBorderOutput.bEnabled = true;

	for (const bool bClamp : { true, false })
	for (const int32 Subdivisions : { 0, 2 })
	{
		Settings->bClampOverlap = bClamp;
		Settings->Subdivisions = Subdivisions;
		const FString Case = FString::Printf(TEXT("[clamp %d, subdivisions %d]"), bClamp ? 1 : 0, Subdivisions);
		const FPCGDataCollection Output = FilletRun(Settings, FilletBox());
		const UPCGDynamicMeshData* Beveled = FilletResultMesh(FilletOut(Output));
		if (!TestNotNull(*FString::Printf(TEXT("%s mesh produced"), *Case), Beveled)) { continue; }
		const FDynamicMesh3& Mesh = FilletMesh(Beveled);
		const TSet<int32> Corners = FilletSelect(FilletOut(Output, TEXT("Point Fillet")), Beveled, EGeometryElementType::Face);
		const TSet<int32> Strips = FilletSelect(FilletOut(Output, TEXT("Edge Fillet")), Beveled, EGeometryElementType::Face);
		const TSet<int32> All = FilletSelect(FilletOut(Output, TEXT("Bevel Faces")), Beveled, EGeometryElementType::Face);
		const TSet<int32> Result = FilletResultFaces(Output);
		AddInfo(FString::Printf(TEXT("%s point fillet %d, edge fillet %d, bevel faces %d, result %d"), *Case, Corners.Num(), Strips.Num(), All.Num(), Result.Num()));
		TestEqual(*FString::Printf(TEXT("%s Bevel Faces are still every Result face"), *Case), All.Num(), Result.Num());
		TestEqual(*FString::Printf(TEXT("%s fillets partition the bevel faces"), *Case), Corners.Num() + Strips.Num(), All.Num());
		TestEqual(*FString::Printf(TEXT("%s fillets do not overlap"), *Case), Corners.Intersect(Strips).Num(), 0);
		TestEqual(*FString::Printf(TEXT("%s fillets lie inside Bevel Faces"), *Case), Corners.Union(Strips).Intersect(All).Num(), All.Num());
		if (Subdivisions == 0)
		{
			TestEqual(*FString::Printf(TEXT("%s Point Fillet: one triangle at each of the 8 corners"), *Case), Corners.Num(), 8);
			TestEqual(*FString::Printf(TEXT("%s Edge Fillet: a two-triangle strip along each of the 12 edges"), *Case), Strips.Num(), 24);
			TestEqual(*FString::Printf(TEXT("%s Bevel Border: the 4 edges round each of the 6 shrunken faces"), *Case),
				FilletSelect(FilletOut(Output, TEXT("Bevel Border")), Beveled, EGeometryElementType::Edge).Num(), 24);
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s round corners make several faces per corner"), *Case), Corners.Num() > 8);
		}
		// A corner patch lies within the bevel of all three axes (every |coordinate| at least 40); an edge strip has one
		// coordinate along its edge within the unbeveled span (|coordinate| at most 40).
		int32 CornersOutside = 0, StripsAtCorners = 0;
		for (const int32 TriangleID : Corners)
		{
			const FVector3d C = Mesh.GetTriCentroid(TriangleID);
			CornersOutside += FMath::Min3(FMath::Abs(C.X), FMath::Abs(C.Y), FMath::Abs(C.Z)) < 40.0 - 1.e-3 ? 1 : 0;
		}
		for (const int32 TriangleID : Strips)
		{
			const FVector3d C = Mesh.GetTriCentroid(TriangleID);
			StripsAtCorners += FMath::Min3(FMath::Abs(C.X), FMath::Abs(C.Y), FMath::Abs(C.Z)) > 40.0 + 1.e-3 ? 1 : 0;
		}
		TestEqual(*FString::Printf(TEXT("%s every Point Fillet face is at a corner"), *Case), CornersOutside, 0);
		TestEqual(*FString::Printf(TEXT("%s no Edge Fillet face is inside a corner patch"), *Case), StripsAtCorners, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBevelEdgeLengthFilterTest, "PCGUtils.DynMesh.BevelFillet.EdgeLengthFilter", PCGUtilsDynMeshBevelFilletTests::Flags)
bool FPCGDynMeshBevelEdgeLengthFilterTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBevelFilletTests;
	// A 100 box and, in the same mesh, a 2 box: twelve 100 edges and twelve 2 edges, all selected by the face angle filter.
	auto* Data = FilletBox();
	FilletAppendBox(Data, 2, FVector(300, 0, 0));
	auto* Settings = NewObject<UPCGBevelEdgesSettings>();
	TestFalse(TEXT("Filter By Edge Length is off by default"), Settings->bFilterByEdgeLength);
	TestEqual(TEXT("Minimum Length Factor defaults to 2"), Settings->MinimumEdgeLengthFactor.Constant, 2.0);
	Settings->bFilterByFaceAngle = true;
	Settings->BevelDistance.Constant = 10;
	Settings->bClampOverlap = true;

	auto Width = [&](EPCGUtilsDynMeshAmountClampMode Mode, bool bFilter, int32* OutSmallBoxVertices = nullptr) -> double
	{
		Settings->ClampMode = Mode;
		Settings->bFilterByEdgeLength = bFilter;
		const UPCGDynamicMeshData* Result = FilletResultMesh(FilletOut(FilletRun(Settings, Data)));
		if (!Result) { return -1.0; }
		if (OutSmallBoxVertices)
		{
			*OutSmallBoxVertices = 0;
			for (const int32 VertexID : FilletMesh(Result).VertexIndicesItr()) { *OutSmallBoxVertices += FilletMesh(Result).GetVertex(VertexID).X > 200 ? 1 : 0; }
		}
		return FilletBoxWidth(FilletMesh(Result), 50.0, 200.0);
	};
	const double WholeOff = Width(EPCGUtilsDynMeshAmountClampMode::WholeMesh, false);
	int32 SmallVertices = 0;
	const double WholeOn = Width(EPCGUtilsDynMeshAmountClampMode::WholeMesh, true, &SmallVertices);
	const double PerVertexOn = Width(EPCGUtilsDynMeshAmountClampMode::Regional, true);
	AddInfo(FString::Printf(TEXT("Whole Mesh width: filter off %.4f, filter on %.4f; Per Vertex filter on %.4f"), WholeOff, WholeOn, PerVertexOn));
	TestTrue(TEXT("Without the filter the 2 box's edges shrink the Whole Mesh bevel to under 1"), WholeOff > 0.0 && WholeOff < 1.0);
	TestEqual(TEXT("With the filter the long edges keep the full 10 under Whole Mesh clamping"), WholeOn, 10.0, 1.e-6);
	TestEqual(TEXT("With the filter Per Vertex keeps the full 10"), PerVertexOn, 10.0, 1.e-6);
	TestEqual(TEXT("The filtered 2 box is left untouched (8 vertices)"), SmallVertices, 8);

	// Every edge too short: nothing is beveled and the node says why.
	Settings->BevelDistance.Constant = 60;
	Settings->ClampMode = EPCGUtilsDynMeshAmountClampMode::Regional;
	Settings->bFilterByEdgeLength = true;
	AddExpectedError(TEXT("Filter By Edge Length removed all 24 selected edges"), EAutomationExpectedErrorFlags::Contains, 1, false);
	const UPCGDynamicMeshData* Nothing = FilletResultMesh(FilletOut(FilletRun(Settings, Data)));
	TestTrue(TEXT("All-short selection leaves the mesh unchanged"), Nothing && FilletMesh(Nothing).TriangleCount() == FilletMesh(Data).TriangleCount());

	// A run is measured through vertices where two selected edges meet: a box whose edges are split into 10-long pieces
	// keeps every edge (each run is 100), so the result matches the unfiltered bevel.
	auto* Split = FilletBox(100, 10);
	Settings->BevelDistance.Constant = 10;
	Settings->bClampOverlap = false;
	Settings->bFilterByEdgeLength = false;
	const UPCGDynamicMeshData* SplitOff = FilletResultMesh(FilletOut(FilletRun(Settings, Split)));
	Settings->bFilterByEdgeLength = true;
	const UPCGDynamicMeshData* SplitOn = FilletResultMesh(FilletOut(FilletRun(Settings, Split)));
	TestTrue(TEXT("Split edges count as one run and are kept"), SplitOff && SplitOn && FilletMesh(SplitOn).TriangleCount() == FilletMesh(SplitOff).TriangleCount()
		&& FilletMesh(SplitOn).TriangleCount() > FilletMesh(Split).TriangleCount());

	// @Data factor: required on the input, refuses Builders, never falls back to the constant.
	Settings->MinimumEdgeLengthFactor.Input = EPCGUtilsInputValueType::Attribute;
	TestFalse(TEXT("Attribute factor refuses unrealized Builders"), Settings->SupportsDeferredBuilderProcessing());
	AddExpectedError(TEXT("Minimum Length Factor (input 0):"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("Missing factor attribute does not use the constant"), FilletOut(FilletRun(Settings, FilletBox())));
	auto* WithFactor = FilletBox();
	FilletAppendBox(WithFactor, 2, FVector(300, 0, 0));
	auto* Domain = WithFactor->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
	auto* Attribute = Domain->FindOrCreateAttribute<double>(TEXT("MinimumEdgeLengthFactor"), 0.0, false, false, true);
	Domain->AddEntry();
	Attribute->SetValue(PCGFirstEntryKey, 0.1); // 0.1 x 10 = 1: the 2 edges pass, so the small box is beveled too
	Settings->bClampOverlap = true;
	const UPCGDynamicMeshData* Factored = FilletResultMesh(FilletOut(FilletRun(Settings, WithFactor)));
	int32 FactoredSmall = 0;
	if (TestNotNull(TEXT("Per-mesh factor is read"), Factored))
	{
		for (const int32 VertexID : FilletMesh(Factored).VertexIndicesItr()) { FactoredSmall += FilletMesh(Factored).GetVertex(VertexID).X > 200 ? 1 : 0; }
	}
	TestTrue(TEXT("A low @Data factor keeps the short edges"), FactoredSmall > 8);
	Settings->bFilterByEdgeLength = false;
	TestTrue(TEXT("Disabled filter ignores the factor's Builder restriction"), Settings->SupportsDeferredBuilderProcessing());
	return true;
}

#endif
