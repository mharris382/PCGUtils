// Copyright Max Harris

// Select | PolyGroup Edges, the Star's wall-column groups, and result faces that keep their default groups
// (slice 2 of the 2026-12-07 overhaul: "select PolyGroup edges, not triangle diagonals").

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.h"
#include "Elements/PCGUtilsDynMeshOperandProcessBase.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshPolyGroupEdgesSelection.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDynMeshArray.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshInset.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Elements/Topology/PCGDynMeshPlanarCut.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshPolyGroupEdgesTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags PgeFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const FDynamicMesh3& PgeMesh(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	/** 100 cm box centred on the origin, Geometry Script's default options (Per Face groups: one per side). */
	UPCGDynamicMeshData* PgeBox()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 100, 100, 100, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGDynMeshPolyGroupEdgesSelectionFactoryData* PgeSelector(FName Layer = NAME_None, bool bBoundary = true,
		EPCGUtilsDynMeshPolyGroupEdgeFilter Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders, int32 A = 0, int32 B = 1, bool bInvert = false)
	{
		UPCGDynMeshPolyGroupEdgesSelectionFactoryData* Factory = NewObject<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>();
		Factory->GroupLayerName = Layer;
		Factory->bIncludeOpenBoundary = bBoundary;
		Factory->Filter = Filter;
		Factory->GroupA = A;
		Factory->GroupB = B;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	UPCGDynMeshNormalSelectionFactoryData* PgeUp()
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		return Factory;
	}

	/** Evaluates a selector in one domain; false when it refuses (an error was logged). */
	bool PgeEvaluate(const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* Data, EGeometryElementType Type, TSet<int32>& Out)
	{
		FPCGContext Context;
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, PgeMesh(Data), Domain);
		FGeometrySelection Selection;
		Out.Reset();
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Factory, Evaluation, &Context, Selection)) { return false; }
		if (Selection.IsEmpty()) { return true; }
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> IDs;
		Script.ConvertToMeshIndexArray(PgeMesh(Data), IDs, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		Out.Append(IDs);
		return true;
	}

	TSet<int32> PgeEdges(FAutomationTestBase& Test, const UPCGUtilsDynMeshSelectionFactoryData* Factory, const UPCGDynamicMeshData* Data, const FString& What)
	{
		TSet<int32> Edges;
		Test.TestTrue(What + TEXT(": the selector evaluates"), PgeEvaluate(Factory, Data, EGeometryElementType::Edge, Edges));
		return Edges;
	}

	FVector3d PgeEdgeDirection(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		return Normalized(Mesh.GetVertex(V.B) - Mesh.GetVertex(V.A));
	}

	/** Along X, Y or Z: every modelling edge of a box-built mesh is; a quad diagonal never is. */
	bool PgeIsAxisAligned(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FVector3d D = PgeEdgeDirection(Mesh, EdgeID);
		return FMath::Abs(D.X) > 0.9999 || FMath::Abs(D.Y) > 0.9999 || FMath::Abs(D.Z) > 0.9999;
	}

	int32 PgeCountNotAxisAligned(const FDynamicMesh3& Mesh, const TSet<int32>& Edges)
	{
		int32 Count = 0;
		for (int32 EdgeID : Edges) { Count += PgeIsAxisAligned(Mesh, EdgeID) ? 0 : 1; }
		return Count;
	}

	/** An interior edge whose two faces are coplanar: a diagonal, or a split of one flat face. */
	bool PgeIsFlat(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FIndex2i T = Mesh.GetEdgeT(EdgeID);
		return T.B != FDynamicMesh3::InvalidID && Mesh.GetTriNormal(T.A).Dot(Mesh.GetTriNormal(T.B)) > 0.9999;
	}

	/** An interior edge folding more than 30 degrees: a modelling edge any useful group layout must border. */
	bool PgeIsCrease(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FIndex2i T = Mesh.GetEdgeT(EdgeID);
		return T.B != FDynamicMesh3::InvalidID && Mesh.GetTriNormal(T.A).Dot(Mesh.GetTriNormal(T.B)) < FMath::Cos(FMath::DegreesToRadians(30.0));
	}

	int32 PgeGroupCount(const FDynamicMesh3& Mesh)
	{
		TSet<int32> Groups;
		for (int32 TriangleID : Mesh.TriangleIndicesItr()) { Groups.Add(Mesh.GetTriangleGroup(TriangleID)); }
		return Groups.Num();
	}

	/** "groups G, PolyGroup edges E of M, flat F, creases not on a border C": one survey row. */
	FString PgeDescribe(const FDynamicMesh3& Mesh, const TSet<int32>& GroupEdges)
	{
		int32 Flat = 0, MissedCreases = 0;
		for (int32 EdgeID : GroupEdges) { Flat += PgeIsFlat(Mesh, EdgeID) ? 1 : 0; }
		for (int32 EdgeID : Mesh.EdgeIndicesItr()) { MissedCreases += (PgeIsCrease(Mesh, EdgeID) && !GroupEdges.Contains(EdgeID)) ? 1 : 0; }
		return FString::Printf(TEXT("%d triangles, %d groups, PolyGroup edges %d of %d (on flat pairs %d), creases not on a border %d"),
			Mesh.TriangleCount(), PgeGroupCount(Mesh), GroupEdges.Num(), Mesh.EdgeCount(), Flat, MissedCreases);
	}

	TArray<FPCGTaggedData> PgeRunNode(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Pins)
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Pin : Pins)
		{
			FPCGTaggedData& Data = Input.TaggedData.Emplace_GetRef();
			Data.Pin = Pin.Key;
			Data.Data = Pin.Value;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData.TaggedData; }
		}
		return {};
	}

	template<typename T>
	const T* PgeFirst(const TArray<FPCGTaggedData>& Outputs, FName Pin = NAME_None)
	{
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (!Pin.IsNone() && Output.Pin != Pin) { continue; }
			if (const T* Typed = Cast<const T>(Output.Data)) { return Typed; }
		}
		return nullptr;
	}

	/** A process node run on a mesh with a Selector; null when it emitted no mesh. */
	const UPCGDynamicMeshData* PgeProcess(UPCGSettings* Settings, const UPCGData* Mesh, const UPCGData* Selector = nullptr,
		FName MeshPin = PCGUtilsDynMeshProcessConstants::InputPin, TArray<TPair<FName, const UPCGData*>> Extra = {})
	{
		TArray<TPair<FName, const UPCGData*>> Pins = { { MeshPin, Mesh } };
		if (Selector) { Pins.Add({ PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Selector }); }
		Pins.Append(Extra);
		const TArray<FPCGTaggedData> Out = PgeRunNode(Settings, Pins);
		if (const UPCGDynamicMeshData* Data = PgeFirst<UPCGDynamicMeshData>(Out, PCGUtilsDynMeshProcessConstants::OutputPin)) { return Data; }
		const UPCGDynamicMeshSelectionData* Selection = PgeFirst<UPCGDynamicMeshSelectionData>(Out, PCGUtilsDynMeshProcessConstants::OutputPin);
		return Selection ? Selection->GetSourceMeshData() : nullptr;
	}

	/** Realises a primitive Builder node at one seed of bounds -50..50, without fitting. */
	const UPCGDynamicMeshData* PgeRealize(UPCGPrimitiveBuilderProviderSettingsBase* Settings)
	{
		Settings->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		Settings->Fitting.Justification.bDoJustifyX = Settings->Fitting.Justification.bDoJustifyY = Settings->Fitting.Justification.bDoJustifyZ = false;
		const UPCGData* Builder = Settings->CreateFactory(nullptr);
		if (!Builder) { return nullptr; }
		UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
		Seeds->SetNumPoints(1, /*bInitializeValues=*/false);
		Seeds->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPoint Seed{};
		Seed.SetLocalBounds(FBox(FVector(-50.0), FVector(50.0)));
		FPCGPointValueRanges(Seeds, false).SetFromPoint(0, Seed);
		UPCGDynMeshRealizeBuildersSettings* Realize = NewObject<UPCGDynMeshRealizeBuildersSettings>();
		Realize->bConvertSeedsToLocalSpace = false;
		return PgeFirst<UPCGDynamicMeshData>(PgeRunNode(Realize, { { TEXT("Seeds"), Seeds }, { TEXT("Builders"), Builder } }));
	}

	bool PgeTouchesCentre(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		auto Radius = [&Mesh](int32 VertexID) { const FVector3d P = Mesh.GetVertex(VertexID); return FVector2d(P.X, P.Y).Length(); };
		return Radius(V.A) < 1.e-3 || Radius(V.B) < 1.e-3;
	}

	/** Adds a named extended PolyGroup layer: 1 on the faces facing up, 0 elsewhere. */
	void PgeAddTopLayer(UPCGDynamicMeshData* Data, FName Name)
	{
		Data->GetMutableDynamicMesh()->EditMesh([Name](FDynamicMesh3& Mesh)
		{
			Mesh.EnableAttributes();
			const int32 Index = Mesh.Attributes()->NumPolygroupLayers();
			Mesh.Attributes()->SetNumPolygroupLayers(Index + 1);
			FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(Index);
			Layer->SetName(Name);
			for (int32 TriangleID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TriangleID, Mesh.GetTriNormal(TriangleID).Z > 0.9 ? 1 : 0); }
		});
	}

	int32 PgeGroupFacing(const FDynamicMesh3& Mesh, const FVector3d& Normal)
	{
		for (int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriNormal(TriangleID).Dot(Normal) > 0.999) { return Mesh.GetTriangleGroup(TriangleID); }
		}
		return INDEX_NONE;
	}
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesBoxTest, "PCGUtils.DynMesh.PolyGroupEdges.BoxGivesItsTwelveEdges",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesBoxTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	const UPCGDynamicMeshData* Box = PgeBox();
	const FDynamicMesh3& Mesh = PgeMesh(Box);
	TestEqual(TEXT("A box has 18 mesh edges: 12 real ones and one diagonal per face"), Mesh.EdgeCount(), 18);

	const TSet<int32> Edges = PgeEdges(*this, PgeSelector(), Box, TEXT("Box"));
	TestEqual(TEXT("Box: exactly the 12 box edges"), Edges.Num(), 12);
	TestEqual(TEXT("Box: no diagonal (every selected edge is along X, Y or Z)"), PgeCountNotAxisAligned(Mesh, Edges), 0);

	const TSet<int32> Inverted = PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders, 0, 1, true), Box, TEXT("Box inverted"));
	TestEqual(TEXT("Box inverted: the 6 diagonals"), Inverted.Num(), 6);
	TestEqual(TEXT("Box inverted: none of them is along an axis"), PgeCountNotAxisAligned(Mesh, Inverted), 6);

	// Converted for other consumers, any adjacent element.
	TSet<int32> Vertices, Triangles;
	TestTrue(TEXT("Vertex domain evaluates"), PgeEvaluate(PgeSelector(), Box, EGeometryElementType::Vertex, Vertices));
	TestTrue(TEXT("Face domain evaluates"), PgeEvaluate(PgeSelector(), Box, EGeometryElementType::Face, Triangles));
	TestEqual(TEXT("As vertices: the 8 corners"), Vertices.Num(), 8);
	TestEqual(TEXT("As faces: every triangle touches a box edge"), Triangles.Num(), 12);

	// Filters on the default groups.
	const int32 Top = PgeGroupFacing(Mesh, FVector3d::UnitZ());
	const int32 Side = PgeGroupFacing(Mesh, FVector3d::UnitX());
	TestEqual(TEXT("Touching the top group: its 4 rim edges"),
		PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup, Top), Box, TEXT("Touching top")).Num(), 4);
	const TSet<int32> Between = PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, Top, Side), Box, TEXT("Between top and +X"));
	TestEqual(TEXT("Between the top and +X groups: one edge"), Between.Num(), 1);
	for (int32 EdgeID : Between)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		TestTrue(TEXT("That edge is the top +X edge"), Mesh.GetVertex(V.A).X > 49.0 && Mesh.GetVertex(V.B).X > 49.0 && Mesh.GetVertex(V.A).Z > 49.0 && Mesh.GetVertex(V.B).Z > 49.0);
	}
	TestEqual(TEXT("Between two groups that do not touch (top and bottom): nothing"),
		PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, Top, PgeGroupFacing(Mesh, -FVector3d::UnitZ())), Box, TEXT("Top and bottom")).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesNamedLayerTest, "PCGUtils.DynMesh.PolyGroupEdges.NamedLayer",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesNamedLayerTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	UPCGDynamicMeshData* Box = PgeBox();
	PgeAddTopLayer(Box, TEXT("TopRegion"));
	const FDynamicMesh3& Mesh = PgeMesh(Box);

	const TSet<int32> Rim = PgeEdges(*this, PgeSelector(TEXT("TopRegion")), Box, TEXT("Named layer"));
	TestEqual(TEXT("Named layer: the border of the region is the top rim, 4 edges"), Rim.Num(), 4);
	for (int32 EdgeID : Rim)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		TestTrue(TEXT("Each is on the top"), Mesh.GetVertex(V.A).Z > 49.0 && Mesh.GetVertex(V.B).Z > 49.0);
	}
	TestEqual(TEXT("Named layer, between 0 and 1: the same 4"),
		PgeEdges(*this, PgeSelector(TEXT("TopRegion"), true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, 0, 1), Box, TEXT("Between 0|1")).Num(), 4);
	TestEqual(TEXT("Named layer, between 1 and 0 (order does not matter): the same 4"),
		PgeEdges(*this, PgeSelector(TEXT("TopRegion"), true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, 1, 0), Box, TEXT("Between 1|0")).Num(), 4);
	TestEqual(TEXT("The default layer is still read when no name is set: 12"), PgeEdges(*this, PgeSelector(), Box, TEXT("Default")).Num(), 12);

	AddExpectedError(TEXT("PolyGroup Layer Name is 'NotThere', but the mesh has no PolyGroup layer of that name. Layers on the mesh: TopRegion."),
		EAutomationExpectedErrorFlags::Contains, 1, false);
	TSet<int32> Missing;
	TestFalse(TEXT("A missing named layer refuses (and says which)"), PgeEvaluate(PgeSelector(TEXT("NotThere")), Box, EGeometryElementType::Edge, Missing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesBoundaryTest, "PCGUtils.DynMesh.PolyGroupEdges.OpenBoundary",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesBoundaryTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	UPCGDynamicMeshData* Open = PgeBox();
	Open->GetMutableDynamicMesh()->EditMesh([](FDynamicMesh3& Mesh)
	{
		TArray<int32> Top;
		for (int32 TriangleID : Mesh.TriangleIndicesItr()) { if (Mesh.GetTriNormal(TriangleID).Z > 0.9) { Top.Add(TriangleID); } }
		for (int32 TriangleID : Top) { Mesh.RemoveTriangle(TriangleID, false, false); }
	});
	const FDynamicMesh3& Mesh = PgeMesh(Open);
	const int32 Side = PgeGroupFacing(Mesh, FVector3d::UnitX());
	const int32 Bottom = PgeGroupFacing(Mesh, -FVector3d::UnitZ());

	TestEqual(TEXT("Open box, boundary included: 4 open rim + 4 bottom + 4 vertical edges"), PgeEdges(*this, PgeSelector(), Open, TEXT("With boundary")).Num(), 12);
	TestEqual(TEXT("Open box, boundary excluded: 8"), PgeEdges(*this, PgeSelector(NAME_None, false), Open, TEXT("Without boundary")).Num(), 8);
	TestEqual(TEXT("Touching the +X side, boundary included: its 4 edges"),
		PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup, Side), Open, TEXT("Touching side")).Num(), 4);
	TestEqual(TEXT("Touching the +X side, boundary excluded: 3"),
		PgeEdges(*this, PgeSelector(NAME_None, false, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup, Side), Open, TEXT("Touching side, no boundary")).Num(), 3);
	TestEqual(TEXT("Between +X and bottom: 1 (a boundary edge never counts as between)"),
		PgeEdges(*this, PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, Side, Bottom), Open, TEXT("Between")).Num(), 1);

	// Every face in one group (what UDynamicMesh holds for a mesh "without" groups: it always enables them, all 0):
	// no borders, only the open rim, and a warning saying why.
	UPCGDynamicMeshData* NoGroups = NewObject<UPCGDynamicMeshData>();
	NoGroups->Initialize(FDynamicMesh3(Mesh));
	NoGroups->GetMutableDynamicMesh()->EditMesh([](FDynamicMesh3& Edit)
	{
		for (int32 TriangleID : Edit.TriangleIndicesItr()) { Edit.SetTriangleGroup(TriangleID, 0); }
	});
	AddExpectedMessagePlain(TEXT("every face of the mesh is in one default PolyGroup"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TestEqual(TEXT("One group: only the 4 open boundary edges"), PgeEdges(*this, PgeSelector(), NoGroups, TEXT("No groups")).Num(), 4);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesStarTest, "PCGUtils.DynMesh.PolyGroupEdges.StarWallColumns",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesStarTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	for (const int32 HeightSteps : { 0, 2 })
	{
		UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>(); // 5 points, Per Face
		Star->HeightSteps = HeightSteps;
		TestFalse(TEXT("A new Star node has no legacy wall group"), Star->bLegacySharedWallGroup);
		const UPCGDynamicMeshData* Data = PgeRealize(Star);
		if (!TestNotNull(TEXT("Star realised"), Data)) { return false; }
		const FDynamicMesh3& Mesh = PgeMesh(Data);
		const FString Where = FString::Printf(TEXT("Star, Height Steps %d"), HeightSteps);
		TestEqual(Where + TEXT(": one group per wall column (10) and per cap (2)"), PgeGroupCount(Mesh), 12);
		const TSet<int32> Edges = PgeEdges(*this, PgeSelector(), Data, Where);
		// The 10 tip/notch verticals (each in Height Steps + 1 pieces: the rings inside a column are not borders) and
		// the two cap rims of 10.
		TestEqual(Where + TEXT(": verticals + 2 cap rims of 10 PolyGroup edges"), Edges.Num(), 10 * (HeightSteps + 1) + 20);
		int32 Vertical = 0, Spokes = 0, Slanted = 0;
		for (int32 EdgeID : Edges)
		{
			const FVector3d D = PgeEdgeDirection(Mesh, EdgeID);
			Spokes += PgeTouchesCentre(Mesh, EdgeID) ? 1 : 0;
			Vertical += FMath::Abs(D.Z) > 0.9999 ? 1 : 0;
			Slanted += (FMath::Abs(D.Z) > 1.e-4 && FMath::Abs(D.Z) < 0.9999) ? 1 : 0;
		}
		TestEqual(Where + TEXT(": no cap spoke"), Spokes, 0);
		TestEqual(Where + TEXT(": no wall diagonal"), Slanted, 0);
		TestEqual(Where + TEXT(": the vertical pieces at the 10 tips and notches"), Vertical, 10 * (HeightSteps + 1));
		AddInfo(Where + TEXT(": ") + PgeDescribe(Mesh, Edges));
	}

	// Groups are numbered in creation order from 1 (walls 1-10, then the caps), the order Realize Builders renumbers in,
	// so a Builder chain sees the same IDs as a realised mesh.
	{
		UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
		if (const UPCGDynamicMeshData* Data = PgeRealize(Star))
		{
			TestEqual(TEXT("Top cap is group 11 (after the 10 wall columns)"), PgeGroupFacing(PgeMesh(Data), FVector3d::UnitZ()), 11);
			TestEqual(TEXT("Bottom cap is group 12"), PgeGroupFacing(PgeMesh(Data), -FVector3d::UnitZ()), 12);
		}
	}

	// Per Quad: every wall quad its own group, so the height rings appear too.
	{
		UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
		Star->HeightSteps = 2;
		Star->PrimitiveOptions.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerQuad;
		if (const UPCGDynamicMeshData* Data = PgeRealize(Star))
		{
			TestEqual(TEXT("Per Quad, Height Steps 2: 30 vertical pieces + 4 rings of 10"), PgeEdges(*this, PgeSelector(), Data, TEXT("Per Quad")).Num(), 70);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesLegacyStarTest, "PCGUtils.DynMesh.PolyGroupEdges.LegacyStarKeepsSharedWallGroup",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesLegacyStarTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	// What PostLoad applies to a Star saved before FPCGUtilsCustomVersion::StarWallColumnGroups.
	UPCGStarBuilderSettings* Old = NewObject<UPCGStarBuilderSettings>();
	Old->ApplyStarWallGroupLegacyLoadDefaults();
	TestTrue(TEXT("The legacy load sets Shared Wall PolyGroup"), Old->bLegacySharedWallGroup);
	const UPCGDynamicMeshData* Data = PgeRealize(Old);
	if (!TestNotNull(TEXT("Old Star realised"), Data)) { return false; }
	const FDynamicMesh3& Mesh = PgeMesh(Data);
	TestEqual(TEXT("Old layout: walls one group, caps one each"), PgeGroupCount(Mesh), 3);
	TestEqual(TEXT("Old layout: PolyGroup edges are only the two cap rims"), PgeEdges(*this, PgeSelector(), Data, TEXT("Old Star")).Num(), 20);
	TSet<int32> WallGroups;
	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		if (FMath::Abs(Mesh.GetTriNormal(TriangleID).Z) < 0.5) { WallGroups.Add(Mesh.GetTriangleGroup(TriangleID)); }
	}
	TestEqual(TEXT("Old layout: every wall triangle shares one group"), WallGroups.Num(), 1);

	// The Star options object inside a withdrawn Create Primitive node carries its own flag.
	UPCGCreatePrimitiveStarSettings* Inline = NewObject<UPCGCreatePrimitiveStarSettings>();
	UDynamicMesh* Shared = NewObject<UDynamicMesh>();
	UDynamicMesh* Columns = NewObject<UDynamicMesh>();
	Inline->bLegacySharedWallGroup = true;
	Inline->AppendPrimitive(Shared, FTransform::Identity);
	Inline->bLegacySharedWallGroup = false;
	Inline->AppendPrimitive(Columns, FTransform::Identity);
	TestEqual(TEXT("Inline Star, legacy flag: 3 groups"), PgeGroupCount(*Shared->GetMeshPtr()), 3);
	TestEqual(TEXT("Inline Star, new layout: 12 groups"), PgeGroupCount(*Columns->GetMeshPtr()), 12);

	// The flag is part of the Builder's identity, so turning it off reaches the graph cache.
	UPCGStarBuilderSettings* New = NewObject<UPCGStarBuilderSettings>();
	const UPCGData* OldBuilder = Old->CreateFactory(nullptr);
	const UPCGData* NewBuilder = New->CreateFactory(nullptr);
	if (TestNotNull(TEXT("Old Builder"), OldBuilder) && TestNotNull(TEXT("New Builder"), NewBuilder))
	{
		TestNotEqual(TEXT("Legacy and new Stars have different full CRCs"), OldBuilder->GetOrComputeCrc(true).GetValue(), NewBuilder->GetOrComputeCrc(true).GetValue());
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesExtrudeTest, "PCGUtils.DynMesh.PolyGroupEdges.AfterExtrude",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesExtrudeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	const UPCGDynamicMeshData* Box = PgeBox();
	struct FCase { const TCHAR* Name; bool bResultSelector; EPCGUtilsDynMeshFaceRegionResult Region; bool bMerge; int32 Expected; };
	const FCase Cases[] = {
		// Box -> extrude the top 20: the 12 box edges stay (the old top rim is now between a side and its strip), plus
		// the 4 new top rim edges and the 4 new verticals.
		{ TEXT("plain"), false, EPCGUtilsDynMeshFaceRegionResult::Faces, false, 20 },
		{ TEXT("Result Selector on the cap"), true, EPCGUtilsDynMeshFaceRegionResult::Faces, false, 20 },
		{ TEXT("Result Selector on the sides"), true, EPCGUtilsDynMeshFaceRegionResult::Border, false, 20 },
		// The old behaviour, opted in: the 4 side strips merge into one group and lose their 4 verticals.
		{ TEXT("sides, Result Faces Share One PolyGroup"), true, EPCGUtilsDynMeshFaceRegionResult::Border, true, 16 },
	};
	for (const FCase& Case : Cases)
	{
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		Extrude->Distance.Constant = 20;
		Extrude->bOutputResultSelector = Case.bResultSelector;
		Extrude->ResultRegion = Case.Region;
		Extrude->bMergeResultIntoOneDefaultGroup = Case.bMerge;
		const UPCGDynamicMeshData* Out = PgeProcess(Extrude, Box, PgeUp());
		if (!TestNotNull(FString::Printf(TEXT("Extrude (%s) emitted a mesh"), Case.Name), Out)) { continue; }
		const FDynamicMesh3& Mesh = PgeMesh(Out);
		const TSet<int32> Edges = PgeEdges(*this, PgeSelector(), Out, Case.Name);
		AddInfo(FString::Printf(TEXT("Box -> Extrude top (%s): %s"), Case.Name, *PgeDescribe(Mesh, Edges)));
		TestEqual(FString::Printf(TEXT("Box -> Extrude top (%s): PolyGroup edges"), Case.Name), Edges.Num(), Case.Expected);
		TestEqual(FString::Printf(TEXT("Box -> Extrude top (%s): no diagonal"), Case.Name), PgeCountNotAxisAligned(Mesh, Edges), 0);
	}

	// Turning Output Result Selector on no longer touches the default groups: every triangle keeps the group the
	// extrude itself gave it (the extrude gives its moved cap a new group of its own either way).
	UPCGDynMeshExtrudeSettings* Plain = NewObject<UPCGDynMeshExtrudeSettings>();
	Plain->Distance.Constant = 20;
	UPCGDynMeshExtrudeSettings* Keep = NewObject<UPCGDynMeshExtrudeSettings>();
	Keep->Distance.Constant = 20;
	Keep->bOutputResultSelector = true;
	const UPCGDynamicMeshData* PlainOut = PgeProcess(Plain, Box, PgeUp());
	const UPCGDynamicMeshData* KeepOut = PgeProcess(Keep, Box, PgeUp());
	if (TestNotNull(TEXT("Plain extrude"), PlainOut) && TestNotNull(TEXT("Extrude with Result"), KeepOut))
	{
		int32 Different = 0;
		for (int32 TriangleID : PgeMesh(PlainOut).TriangleIndicesItr())
		{
			Different += (!PgeMesh(KeepOut).IsTriangle(TriangleID) || PgeMesh(KeepOut).GetTriangleGroup(TriangleID) != PgeMesh(PlainOut).GetTriangleGroup(TriangleID)) ? 1 : 0;
		}
		TestEqual(TEXT("Result Selector on: every triangle has the default group it has with it off"), Different, 0);
		AddInfo(FString::Printf(TEXT("Extrude: source top group %d, extruded cap group %d"),
			PgeGroupFacing(PgeMesh(Box), FVector3d::UnitZ()), PgeGroupFacing(PgeMesh(KeepOut), FVector3d::UnitZ())));
	}

	// Legacy load: only a node that wrote result groups gets the merge back.
	UPCGDynMeshExtrudeSettings* OldWithResult = NewObject<UPCGDynMeshExtrudeSettings>();
	OldWithResult->bOutputResultSelector = true;
	OldWithResult->ApplyResultGroupLegacyLoadDefaults();
	TestTrue(TEXT("Saved with Output Result Selector on: Result Faces Share One PolyGroup is set"), OldWithResult->bMergeResultIntoOneDefaultGroup);
	UPCGDynMeshExtrudeSettings* OldAssign = NewObject<UPCGDynMeshExtrudeSettings>();
	OldAssign->bAssignResultPolygroup = true;
	OldAssign->ApplyResultGroupLegacyLoadDefaults();
	TestTrue(TEXT("Saved with Assign Result PolyGroup on: set"), OldAssign->bMergeResultIntoOneDefaultGroup);
	// A node saved with neither on, loaded as the engine loads it: Serialize first restores the defaults it was saved
	// under (Output Result Selector off; on by default only since 2026-12-09), then PostLoad applies this migration.
	UPCGDynMeshExtrudeSettings* OldPlain = NewObject<UPCGDynMeshExtrudeSettings>();
	OldPlain->ApplySelectorOutputLegacyLoadDefaults();
	TestFalse(TEXT("Saved with neither on: Output Result Selector loads off"), OldPlain->bOutputResultSelector);
	OldPlain->ApplyResultGroupLegacyLoadDefaults();
	TestFalse(TEXT("Saved with neither on: not set"), OldPlain->bMergeResultIntoOneDefaultGroup);
	TestFalse(TEXT("A new node does not merge"), NewObject<UPCGDynMeshExtrudeSettings>()->bMergeResultIntoOneDefaultGroup);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesBevelTest, "PCGUtils.DynMesh.PolyGroupEdges.BevelTheQuadEdges",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesBevelTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	const UPCGDynamicMeshData* Box = PgeBox();
	UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
	const UPCGDynamicMeshData* ByGroups = PgeProcess(Bevel, Box, PgeSelector(), TEXT("Mesh"));
	const UPCGDynamicMeshData* ByAngle = PgeProcess(Bevel, Box, NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>(), TEXT("Mesh"));
	if (!TestNotNull(TEXT("Bevel [PolyGroup Edges]"), ByGroups) || !TestNotNull(TEXT("Bevel [By Face Angle]"), ByAngle)) { return false; }
	const FDynamicMesh3& Mesh = PgeMesh(ByGroups);
	// 12 bevelled edges: 12 original triangles + 12 strips of 2 + 8 corner triangles.
	TestEqual(TEXT("Box -> Bevel [PolyGroup Edges]: 12 edges bevelled (12 + 24 + 8 triangles)"), Mesh.TriangleCount(), 44);
	TestEqual(TEXT("The same bevel as By Face Angle (the 12 creases of a box)"), Mesh.TriangleCount(), PgeMesh(ByAngle).TriangleCount());

	const TSet<int32> After = PgeEdges(*this, PgeSelector(), ByGroups, TEXT("After bevel"));
	AddInfo(TEXT("Box -> Bevel: ") + PgeDescribe(Mesh, After));
	int32 Flat = 0;
	for (int32 EdgeID : After) { Flat += PgeIsFlat(Mesh, EdgeID) ? 1 : 0; }
	TestEqual(TEXT("After bevel: no PolyGroup edge between two coplanar triangles (no face or strip diagonal)"), Flat, 0);
	// Each strip borders two faces and two corners: 12 x 4.
	TestEqual(TEXT("After bevel: every strip outline, 48 edges"), After.Num(), 48);

	// Bevelling again through PolyGroup Edges takes only real edges: the chamfer's outlines, never a diagonal.
	if (const UPCGDynamicMeshData* Twice = PgeProcess(NewObject<UPCGBevelEdgesSettings>(), ByGroups, PgeSelector(), TEXT("Mesh")))
	{
		AddInfo(TEXT("Box -> Bevel -> Bevel [PolyGroup Edges]: ") + PgeDescribe(PgeMesh(Twice), PgeEdges(*this, PgeSelector(), Twice, TEXT("Twice"))));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesNodeTest, "PCGUtils.DynMesh.PolyGroupEdges.NodeAndCacheIdentity",
	PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	// Full CRC: equal for equal settings, different for each setting.
	auto Full = [](const UPCGData* Data) { return Data->GetOrComputeCrc(true).GetValue(); };
	const uint32 Base = Full(PgeSelector());
	TestEqual(TEXT("Same settings, same full CRC"), Full(PgeSelector()), Base);
	TestNotEqual(TEXT("Layer name changes it"), Full(PgeSelector(TEXT("Layer"))), Base);
	TestNotEqual(TEXT("Include Open Boundary changes it"), Full(PgeSelector(NAME_None, false)), Base);
	TestNotEqual(TEXT("Filter changes it"), Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup)), Base);
	TestNotEqual(TEXT("Group A changes it"), Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup, 3)),
		Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup, 4)));
	TestNotEqual(TEXT("Group B changes it"), Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, 0, 2)),
		Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups, 0, 3)));
	TestNotEqual(TEXT("Invert changes it"), Full(PgeSelector(NAME_None, true, EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders, 0, 1, true)), Base);
	TestNotEqual(TEXT("Each object has its own cheap CRC"), PgeSelector()->GetOrComputeCrc(false).GetValue(), PgeSelector()->GetOrComputeCrc(false).GetValue());

	// The node: a Selector by default, edges when materialized, and the settings reach the Selector.
	UPCGDynMeshPolyGroupEdgesSelectionSettings* Node = NewObject<UPCGDynMeshPolyGroupEdgesSelectionSettings>();
	Node->GroupLayerName = TEXT("Layer");
	Node->bIncludeOpenBoundary = false;
	Node->Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups;
	Node->GroupA = 4;
	Node->GroupB = 7;
	const UPCGDynMeshPolyGroupEdgesSelectionFactoryData* Made = PgeFirst<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>(PgeRunNode(Node, {}));
	if (TestNotNull(TEXT("The node emits a PolyGroup Edges Selector"), Made))
	{
		TestEqual(TEXT("Layer name passed on"), Made->GroupLayerName, FName(TEXT("Layer")));
		TestFalse(TEXT("Include Open Boundary passed on"), Made->bIncludeOpenBoundary);
		TestEqual(TEXT("Filter passed on"), Made->Filter, EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups);
		TestEqual(TEXT("Group A passed on"), Made->GroupA, 4);
		TestEqual(TEXT("Group B passed on"), Made->GroupB, 7);
	}
	TestEqual(TEXT("Subtitle names the layer and the two groups"), Node->GetAdditionalTitleInformation(), FString(TEXT("Layer 4 | 7")));
	TestEqual(TEXT("Default subtitle is empty"), NewObject<UPCGDynMeshPolyGroupEdgesSelectionSettings>()->GetAdditionalTitleInformation(), FString());

	UPCGDynMeshPolyGroupEdgesSelectionSettings* Materialize = NewObject<UPCGDynMeshPolyGroupEdgesSelectionSettings>();
	Materialize->Representation = EPCGUtilsDynMeshSelectionRepresentation::Selection;
	TestEqual(TEXT("Materialized element type defaults to edges"), Materialize->SelectionElementType, EPCGUtilsDynMeshSelectionElementType::Edge);
	const UPCGDynamicMeshSelectionData* Selection = PgeFirst<UPCGDynamicMeshSelectionData>(PgeRunNode(Materialize, { { TEXT("Candidates"), PgeBox() } }));
	if (TestNotNull(TEXT("Materialized Selection"), Selection))
	{
		TestEqual(TEXT("Materialized on a box: edges"), Selection->GetSelection().ElementType, EGeometryElementType::Edge);
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection->GetSelection());
		TArray<int32> IDs;
		Script.ConvertToMeshIndexArray(PgeMesh(Selection->GetSourceMeshData()), IDs, EGeometryScriptIndexType::Edge);
		TSet<int32> Unique;
		Unique.Append(IDs);
		TestEqual(TEXT("Materialized on a box: 12 edges"), Unique.Num(), 12);
	}

	// Between Two Groups with the same group twice is refused, naming both settings and the value.
	UPCGDynMeshPolyGroupEdgesSelectionSettings* Same = NewObject<UPCGDynMeshPolyGroupEdgesSelectionSettings>();
	Same->Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups;
	Same->GroupA = Same->GroupB = 2;
	AddExpectedError(TEXT("Filter is Between Two Groups, so Group A and Group B must differ, but both are 2."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("Same groups: no Selector"), PgeFirst<UPCGUtilsDynMeshSelectionFactoryData>(PgeRunNode(Same, {})));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Survey: the group layout of every primitive Builder and of the new faces of each topology node, measured. A useful
// layout has no crease (fold over 30 degrees) that is not a PolyGroup border, and no border on a flat diagonal.
// The rows are informational (AddInfo); the cases the slice fixed are asserted above.
// ---------------------------------------------------------------------------------------------------------------------

/** Single-group primitives (Rectangle, Disc) make the selector warn that nothing separates two groups: expected here. */
class FPCGDynMeshPolyGroupEdgesSurveyTestBase : public FAutomationTestBase
{
public:
	FPCGDynMeshPolyGroupEdgesSurveyTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGDynMeshPolyGroupEdgesSurveyTest, FPCGDynMeshPolyGroupEdgesSurveyTestBase,
	"PCGUtils.DynMesh.PolyGroupEdges.GroupLayoutSurvey", PCGUtilsDynMeshPolyGroupEdgesTests::PgeFlags)
bool FPCGDynMeshPolyGroupEdgesSurveyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshPolyGroupEdgesTests;
	auto Row = [this](const FString& Name, const UPCGDynamicMeshData* Data)
	{
		if (!Data) { AddInfo(Name + TEXT(": produced nothing")); return; }
		TSet<int32> Edges;
		PgeEvaluate(PgeSelector(), Data, EGeometryElementType::Edge, Edges);
		AddInfo(Name + TEXT(": ") + PgeDescribe(PgeMesh(Data), Edges));
	};

	auto Sphere = [] { return NewObject<UPCGSphereBuilderSettings>(); };
	UPCGSphereBuilderSettings* BoxSphere = Sphere();
	BoxSphere->Topology = EPCGCreatePrimitiveSphereTopology::Box;
	UPCGStarBuilderSettings* OldStar = NewObject<UPCGStarBuilderSettings>();
	OldStar->ApplyStarWallGroupLegacyLoadDefaults();
	const TPair<FString, UPCGPrimitiveBuilderProviderSettingsBase*> Primitives[] = {
		{ TEXT("Builder | Box"), NewObject<UPCGBoxBuilderSettings>() },
		{ TEXT("Builder | Sphere (LatLong)"), Sphere() },
		{ TEXT("Builder | Sphere (Box)"), BoxSphere },
		{ TEXT("Builder | Capsule"), NewObject<UPCGCapsuleBuilderSettings>() },
		{ TEXT("Builder | Cylinder"), NewObject<UPCGCylinderBuilderSettings>() },
		{ TEXT("Builder | Cone"), NewObject<UPCGConeBuilderSettings>() },
		{ TEXT("Builder | Torus"), NewObject<UPCGTorusBuilderSettings>() },
		{ TEXT("Builder | Rectangle"), NewObject<UPCGRectangleBuilderSettings>() },
		{ TEXT("Builder | Rounded Rectangle"), NewObject<UPCGRoundedRectangleBuilderSettings>() },
		{ TEXT("Builder | Disc"), NewObject<UPCGDiscBuilderSettings>() },
		{ TEXT("Builder | Linear Stairs"), NewObject<UPCGLinearStairsBuilderSettings>() },
		{ TEXT("Builder | Curved Stairs"), NewObject<UPCGCurvedStairsBuilderSettings>() },
		{ TEXT("Builder | Star"), NewObject<UPCGStarBuilderSettings>() },
		{ TEXT("Builder | Star (legacy shared walls)"), OldStar },
	};
	for (const TPair<FString, UPCGPrimitiveBuilderProviderSettingsBase*>& Primitive : Primitives)
	{
		Row(Primitive.Key + TEXT(" (Per Face)"), PgeRealize(Primitive.Value));
	}

	// New faces of topology nodes, on the 100 cm box.
	const UPCGDynamicMeshData* Box = PgeBox();
	Row(TEXT("Box"), Box);
	{
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		Extrude->Distance.Constant = 20;
		Row(TEXT("Box -> Extrude Faces [top]"), PgeProcess(Extrude, Box, PgeUp()));
	}
	{
		UPCGDynMeshInsetSettings* Inset = NewObject<UPCGDynMeshInsetSettings>();
		Inset->Distance.Constant = 10;
		Row(TEXT("Box -> Inset Faces [top]"), PgeProcess(Inset, Box, PgeUp()));
	}
	Row(TEXT("Box -> Bevel Edges [PolyGroup Edges]"), PgeProcess(NewObject<UPCGBevelEdgesSettings>(), Box, PgeSelector(), TEXT("Mesh")));
	Row(TEXT("Box -> Planar Cut (defaults)"), PgeProcess(NewObject<UPCGDynMeshPlanarCutSettings>(), Box));
	{
		UPCGDynamicMeshData* Tool = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Tool->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform(FVector(50, 50, 50)), 100, 100, 100, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		UPCGDynMeshBooleanSettings* Subtract = NewObject<UPCGDynMeshBooleanSettings>();
		Subtract->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		Row(TEXT("Box -> Boolean Subtract [offset box]"), PgeProcess(Subtract, Box, nullptr, PCGUtilsDynMeshOperandProcessConstants::InputPin,
			{ { PCGUtilsDynMeshOperandProcessConstants::OperandPin, Tool } }));
		UPCGDynMeshBooleanSettings* Union = NewObject<UPCGDynMeshBooleanSettings>();
		Union->BooleanOperation = EGeometryScriptBooleanOperation::Union;
		Row(TEXT("Box -> Boolean Union [offset box]"), PgeProcess(Union, Box, nullptr, PCGUtilsDynMeshOperandProcessConstants::InputPin,
			{ { PCGUtilsDynMeshOperandProcessConstants::OperandPin, Tool } }));
	}
	Row(TEXT("Box -> Mirror (defaults)"), PgeProcess(NewObject<UPCGDynMeshMirrorSettings>(), Box));
	Row(TEXT("Box -> Array (Count 2)"), PgeProcess(NewObject<UPCGDynMeshArraySettings>(), Box));
	return true;
}



#endif
