// Copyright Max Harris

// DynMesh | Set / Clear Sharp Edges and Set / Clear UV Seams (2026-12-09). The designer's case: Builder | Disc -> Extrude
// gives a hard-shaded side wall, Builder | Cylinder a smooth one; Clear Sharp Edges on the side edges must make the first
// shade like the second, keep the cap rim sharp, and do the same as a Builder chain as on the realised mesh.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "Elements/Attributes/PCGDynMeshEdgeSeams.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGContext.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace PCGUtilsDynMeshEdgeSeamsTests
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshBuilderParity;
	constexpr EAutomationTestFlags EdgeSeamsTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGDynMeshNormalSelectionFactoryData* EdgeSeamsByNormal(const FVector& Direction, double Dot, EPCGUtilsDynMeshDistanceComparison Compare,
		bool bUnsigned, EPCGUtilsDynMeshSelectorDomain Domain)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = Compare;
		Factory->Comparison.bUnsignedComparison = bUnsigned;
		Factory->Comparison.DotConstant = Dot;
		Factory->SelectionDomain = Domain;
		return Factory;
	}

	/** The recommended "vertical side edges" Selector: By Normal, Edges, |edge normal . Z| <= 0.1. */
	UPCGDynMeshNormalSelectionFactoryData* VerticalSideEdges()
	{
		return EdgeSeamsByNormal(FVector::UpVector, 0.1, EPCGUtilsDynMeshDistanceComparison::EqualOrSmaller, true, EPCGUtilsDynMeshSelectorDomain::Edges);
	}

	const UPCGUtilsDynMeshBuilderFactoryData* DiscBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGDiscBuilderSettings>()->CreateFactory(nullptr));
	}

	const UPCGUtilsDynMeshBuilderFactoryData* CylinderBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGCylinderBuilderSettings>()->CreateFactory(nullptr));
	}

	UPCGDynMeshEdgeSeamsSettings* MakeSeams(EPCGDynMeshEdgeSeamTarget Target, EPCGDynMeshEdgeSeamOperation Operation)
	{
		UPCGDynMeshEdgeSeamsSettings* Settings = NewObject<UPCGDynMeshEdgeSeamsSettings>();
		Settings->Target = Target;
		Settings->Operation = Operation;
		return Settings;
	}

	FStep EdgeSeamsStep(UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		FStep Step;
		Step.Settings = Settings;
		Step.Selector = Selector;
		return Step;
	}

	/** Disc -> Extrude (the whole disc, up) as the designer wired it. */
	TArray<FStep> DiscExtrudeSteps()
	{
		return { EdgeSeamsStep(NewObject<UPCGDynMeshExtrudeSettings>(), EdgeSeamsByNormal(FVector::UpVector, 0.9,
			EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, false, EPCGUtilsDynMeshSelectorDomain::Auto)) };
	}

	/** Runs Steps on a realised mesh, one after the other, and returns the last mesh. */
	const UPCGDynamicMeshData* RunRealised(const UPCGDynamicMeshData* Mesh, const TArray<FStep>& Steps)
	{
		const UPCGData* Current = Mesh;
		for (const FStep& Step : Steps)
		{
			FPCGTaggedData Main;
			Main.Data = Current;
			TArray<FPCGTaggedData> Extra;
			if (Step.Selector)
			{
				FPCGTaggedData& Selector = Extra.Emplace_GetRef();
				Selector.Data = Step.Selector;
				Selector.Pin = PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
			}
			const FPCGDataCollection Output = RunNode(Step.Settings, { Main }, Extra);
			const TArray<FPCGTaggedData> Out = Output.GetInputsByPin(PCGUtilsDynMeshProcessConstants::OutputPin);
			if (Out.IsEmpty()) { return nullptr; }
			Current = Out[0].Data;
		}
		return Cast<UPCGDynamicMeshData>(Current);
	}

	bool IsSideTriangle(const FDynamicMesh3& Mesh, int32 TriangleID) { return FMath::Abs(Mesh.GetTriNormal(TriangleID).Z) < 0.1; }

	/** Shading of a round wall: how many vertical side edges and cap rim edges are normal seams. */
	struct FWallShading
	{
		int32 VerticalEdges = 0;
		int32 SharpVerticalEdges = 0;
		int32 RimEdges = 0;
		int32 SharpRimEdges = 0;
		/** Side corners whose normal is not the horizontal radial direction (a smooth round wall has none). */
		int32 NonRadialSideCorners = 0;
		int32 SideCorners = 0;
	};

	FWallShading MeasureWall(const FDynamicMesh3& Mesh)
	{
		FWallShading Result;
		const FDynamicMeshNormalOverlay* Normals = Mesh.HasAttributes() ? Mesh.Attributes()->PrimaryNormals() : nullptr;
		if (!Normals) { return Result; }
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			const FIndex2i Tris = Mesh.GetEdgeT(EdgeID);
			if (Tris.B == FDynamicMesh3::InvalidID) { continue; }
			const bool bSideA = IsSideTriangle(Mesh, Tris.A), bSideB = IsSideTriangle(Mesh, Tris.B);
			FVector3d A, B;
			Mesh.GetEdgeV(EdgeID, A, B);
			const bool bVertical = FMath::Abs((B - A).GetSafeNormal().Z) > 0.99;
			if (bSideA && bSideB && bVertical)
			{
				++Result.VerticalEdges;
				Result.SharpVerticalEdges += Normals->IsSeamEdge(EdgeID) ? 1 : 0;
			}
			else if (bSideA != bSideB && FMath::Max(Mesh.GetTriNormal(Tris.A).Z, Mesh.GetTriNormal(Tris.B).Z) > 0.9)
			{
				// Between a side face and the top cap.
				++Result.RimEdges;
				Result.SharpRimEdges += Normals->IsSeamEdge(EdgeID) ? 1 : 0;
			}
		}
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (!IsSideTriangle(Mesh, TriangleID) || !Normals->IsSetTriangle(TriangleID)) { continue; }
			const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
			const FIndex3i NormalTri = Normals->GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector3d Position = Mesh.GetVertex(Tri[Corner]);
				const FVector3d Radial = FVector3d(Position.X, Position.Y, 0.0).GetSafeNormal();
				const FVector3d Normal = FVector3d(Normals->GetElement(NormalTri[Corner]));
				++Result.SideCorners;
				Result.NonRadialSideCorners += Normal.Equals(Radial, 2.e-3) ? 0 : 1;
			}
		}
		return Result;
	}

	FString Describe(const FWallShading& Shading)
	{
		return FString::Printf(TEXT("%d of %d vertical edges sharp, %d of %d rim edges sharp, %d of %d side corners not radial"),
			Shading.SharpVerticalEdges, Shading.VerticalEdges, Shading.SharpRimEdges, Shading.RimEdges, Shading.NonRadialSideCorners, Shading.SideCorners);
	}

	/** Every normal of A equals the normal of B at the same triangle corner position (both meshes have the same triangles). */
	bool SameCornerNormals(const FDynamicMesh3& A, const FDynamicMesh3& B, FString& OutWhy)
	{
		auto Key = [](const FDynamicMesh3& Mesh, int32 TriangleID, int32 Corner)
		{
			const FVector3d Centroid = Mesh.GetTriCentroid(TriangleID);
			const FVector3d Position = Mesh.GetVertex(Mesh.GetTriangle(TriangleID)[Corner]);
			return FString::Printf(TEXT("%.2f,%.2f,%.2f|%.2f,%.2f,%.2f"), Centroid.X, Centroid.Y, Centroid.Z, Position.X, Position.Y, Position.Z);
		};
		const FDynamicMeshNormalOverlay* NA = A.Attributes()->PrimaryNormals();
		const FDynamicMeshNormalOverlay* NB = B.Attributes()->PrimaryNormals();
		TMap<FString, FVector3f> NormalsOfB;
		for (const int32 TriangleID : B.TriangleIndicesItr())
		{
			for (int32 Corner = 0; Corner < 3; ++Corner) { NormalsOfB.Add(Key(B, TriangleID, Corner), NB->GetElement(NB->GetTriangle(TriangleID)[Corner])); }
		}
		for (const int32 TriangleID : A.TriangleIndicesItr())
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const FVector3f* Other = NormalsOfB.Find(Key(A, TriangleID, Corner));
				const FVector3f Mine = NA->GetElement(NA->GetTriangle(TriangleID)[Corner]);
				if (!Other) { OutWhy = TEXT("no matching corner ") + Key(A, TriangleID, Corner); return false; }
				if (!Mine.Equals(*Other, 1.e-3f)) { OutWhy = FString::Printf(TEXT("corner %s: %s vs %s"), *Key(A, TriangleID, Corner), *Mine.ToString(), *Other->ToString()); return false; }
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshEdgeSeamsPaletteTest,
	"PCGUtils.DynMesh.EdgeSeams.PaletteEntries", PCGUtilsDynMeshEdgeSeamsTests::EdgeSeamsTestFlags)
bool FPCGUtilsDynMeshEdgeSeamsPaletteTest::RunTest(const FString&)
{
	UPCGDynMeshEdgeSeamsSettings* Settings = NewObject<UPCGDynMeshEdgeSeamsSettings>();
	const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
	if (!TestEqual(TEXT("Four palette entries"), Presets.Num(), 4)) { return false; }
	TestTrue(TEXT("Only the entries are exposed"), Settings->OnlyExposePreconfiguredSettings());
	const TCHAR* Expected[] = { TEXT("DynMesh | Set Sharp Edges"), TEXT("DynMesh | Clear Sharp Edges"), TEXT("DynMesh | Set UV Seams"), TEXT("DynMesh | Clear UV Seams") };
	for (int32 Index = 0; Index < 4; ++Index)
	{
		TestEqual(FString::Printf(TEXT("Entry %d label"), Index), Presets[Index].Label.ToString(), FString(Expected[Index]));
		UPCGDynMeshEdgeSeamsSettings* Placed = NewObject<UPCGDynMeshEdgeSeamsSettings>();
		Placed->ApplyPreconfiguredSettings(Presets[Index]);
		TestEqual(FString::Printf(TEXT("Entry %d: the placed node is titled as the entry"), Index), Placed->GetDefaultNodeTitle().ToString(), FString(Expected[Index]));
	}
	TestEqual(TEXT("A Selector is evaluated as edges by default"), Settings->SelectionFactoryEvaluationDomain, EPCGUtilsDynMeshProcessSelectionEvaluationDomain::Edge);
	TestTrue(TEXT("Works on Builders"), Settings->SupportsDeferredBuilderProcessing());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshEdgeSeamsResolveEdgesTest,
	"PCGUtils.DynMesh.EdgeSeams.SelectionToEdges", PCGUtilsDynMeshEdgeSeamsTests::EdgeSeamsTestFlags)
bool FPCGUtilsDynMeshEdgeSeamsResolveEdgesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshEdgeSeamsTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Box = Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
	const UPCGDynamicMeshData* Realised = RealizeWithoutSeeds(Box, EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	if (!TestNotNull(TEXT("The box realises"), Realised)) { return false; }
	const FDynamicMesh3& Mesh = Realised->GetDynamicMesh()->GetMeshRef();

	FGeometrySelection Top;
	Top.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	TSet<int32> TopVertices;
	for (const int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		if (Mesh.GetTriNormal(TriangleID).Z < 0.9) { continue; }
		Top.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
		const FIndex3i Tri = Mesh.GetTriangle(TriangleID);
		TopVertices.Append({ Tri.A, Tri.B, Tri.C });
	}
	TestEqual(TEXT("The top face is two triangles"), Top.Selection.Num(), 2);
	TestEqual(TEXT("No selection: every edge"), PCGDynMeshEdgeSeams::ResolveEdges(Mesh, nullptr, EPCGDynMeshEdgeSeamOperation::Set).Num(), Mesh.EdgeCount());
	TestEqual(TEXT("Faces, Set: every edge of the faces (4 rim + 1 diagonal)"), PCGDynMeshEdgeSeams::ResolveEdges(Mesh, &Top, EPCGDynMeshEdgeSeamOperation::Set).Num(), 5);
	TestEqual(TEXT("Faces, Clear: only edges between two selected faces (the diagonal)"), PCGDynMeshEdgeSeams::ResolveEdges(Mesh, &Top, EPCGDynMeshEdgeSeamOperation::Clear).Num(), 1);

	FGeometrySelection Corners;
	Corners.InitializeTypes(EGeometryElementType::Vertex, EGeometryTopologyType::Triangle);
	for (const int32 VertexID : TopVertices) { Corners.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded()); }
	TestEqual(TEXT("Vertices: edges with both ends selected (the top face's 5)"), PCGDynMeshEdgeSeams::ResolveEdges(Mesh, &Corners, EPCGDynMeshEdgeSeamOperation::Clear).Num(), 5);

	FGeometrySelection OneEdge;
	OneEdge.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
	int32 AnyEdge = INDEX_NONE;
	for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { if (!Mesh.IsBoundaryEdge(EdgeID)) { AnyEdge = EdgeID; break; } }
	const FIndex2i EdgeTris = Mesh.GetEdgeT(AnyEdge);
	const int32 TriEdgeIndex = Mesh.GetTriEdges(EdgeTris.A).IndexOf(AnyEdge);
	OneEdge.Selection.Add(FGeoSelectionID(FMeshTriEdgeID(EdgeTris.A, TriEdgeIndex).Encoded(), 0).Encoded());
	const TSet<int32> Resolved = PCGDynMeshEdgeSeams::ResolveEdges(Mesh, &OneEdge, EPCGDynMeshEdgeSeamOperation::Set);
	TestTrue(TEXT("Edges: as they are"), Resolved.Num() == 1 && Resolved.Contains(AnyEdge));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshEdgeSeamsDiscLikeCylinderTest,
	"PCGUtils.DynMesh.EdgeSeams.DiscExtrudeShadesLikeCylinder", PCGUtilsDynMeshEdgeSeamsTests::EdgeSeamsTestFlags)
bool FPCGUtilsDynMeshEdgeSeamsDiscLikeCylinderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshEdgeSeamsTests;

	// Reference: Builder | Cylinder has a smooth wall (no vertical seam, radial normals) and sharp rims.
	const UPCGDynamicMeshData* Cylinder = RealizeWithoutSeeds(CylinderBuilder(), EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	if (!TestNotNull(TEXT("The cylinder realises"), Cylinder)) { return false; }
	const FWallShading CylinderWall = MeasureWall(Cylinder->GetDynamicMesh()->GetMeshRef());
	AddInfo(TEXT("Cylinder: ") + Describe(CylinderWall));
	TestTrue(TEXT("Cylinder: has vertical side edges"), CylinderWall.VerticalEdges > 0);
	TestEqual(TEXT("Cylinder: no vertical edge is sharp"), CylinderWall.SharpVerticalEdges, 0);
	TestEqual(TEXT("Cylinder: every rim edge is sharp"), CylinderWall.SharpRimEdges, CylinderWall.RimEdges);
	TestEqual(TEXT("Cylinder: side normals are radial"), CylinderWall.NonRadialSideCorners, 0);

	// Disc -> Extrude: hard wall, the designer's complaint.
	const UPCGDynamicMeshData* Disc = RealizeWithoutSeeds(DiscBuilder(), EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	if (!TestNotNull(TEXT("The disc realises"), Disc)) { return false; }
	const UPCGDynamicMeshData* Extruded = RunRealised(Disc, DiscExtrudeSteps());
	if (!TestNotNull(TEXT("Disc -> Extrude runs"), Extruded)) { return false; }
	const FWallShading Hard = MeasureWall(Extruded->GetDynamicMesh()->GetMeshRef());
	AddInfo(TEXT("Disc -> Extrude: ") + Describe(Hard));
	TestTrue(TEXT("Disc -> Extrude: has vertical side edges"), Hard.VerticalEdges > 0);
	TestEqual(TEXT("Disc -> Extrude: every vertical edge is sharp (the reported look)"), Hard.SharpVerticalEdges, Hard.VerticalEdges);

	// Two ways to fix it: the vertical-edge Selector, or no Selector with Angle Threshold 60.
	UPCGDynMeshEdgeSeamsSettings* BySelector = MakeSeams(EPCGDynMeshEdgeSeamTarget::SharpEdges, EPCGDynMeshEdgeSeamOperation::Clear);
	UPCGDynMeshEdgeSeamsSettings* ByAngle = MakeSeams(EPCGDynMeshEdgeSeamTarget::SharpEdges, EPCGDynMeshEdgeSeamOperation::Clear);
	ByAngle->bUseAngleThreshold = true;
	ByAngle->AngleThreshold = 60.0;
	struct FVariant { const TCHAR* Name; FStep Step; };
	const FVariant Variants[] = {
		{ TEXT("Selector: By Normal, Edges, |dot Z| <= 0.1"), EdgeSeamsStep(BySelector, VerticalSideEdges()) },
		{ TEXT("No Selector, Angle Threshold 60"), EdgeSeamsStep(ByAngle, nullptr) } };
	for (const FVariant& Variant : Variants)
	{
		TArray<FStep> Steps = DiscExtrudeSteps();
		Steps.Add(Variant.Step);

		const UPCGDynamicMeshData* Smoothed = RunRealised(Disc, Steps);
		if (!TestNotNull(FString::Printf(TEXT("%s: realised chain runs"), Variant.Name), Smoothed)) { continue; }
		const FWallShading Wall = MeasureWall(Smoothed->GetDynamicMesh()->GetMeshRef());
		AddInfo(FString::Printf(TEXT("%s, realised: %s"), Variant.Name, *Describe(Wall)));
		TestEqual(FString::Printf(TEXT("%s: as many vertical edges as before"), Variant.Name), Wall.VerticalEdges, Hard.VerticalEdges);
		TestEqual(FString::Printf(TEXT("%s: no vertical edge is sharp, as on the cylinder"), Variant.Name), Wall.SharpVerticalEdges, 0);
		TestEqual(FString::Printf(TEXT("%s: the cap rim stays sharp, as on the cylinder"), Variant.Name), Wall.SharpRimEdges, Wall.RimEdges);
		TestEqual(FString::Printf(TEXT("%s: side normals are radial, as on the cylinder"), Variant.Name), Wall.NonRadialSideCorners, 0);

		// The same chain as a Builder, realised at the end: same geometry, same normals.
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(DiscBuilder(), Steps);
		const UPCGDynamicMeshData* FromBuilder = Chain ? RealizeWithoutSeeds(Chain, EPCGUtilsDynMeshBuilderSpace::ActorLocal) : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: the Builder chain realises"), Variant.Name), FromBuilder)) { continue; }
		const FWallShading BuilderWall = MeasureWall(FromBuilder->GetDynamicMesh()->GetMeshRef());
		AddInfo(FString::Printf(TEXT("%s, Builder: %s"), Variant.Name, *Describe(BuilderWall)));
		TestEqual(FString::Printf(TEXT("%s: Builder, no vertical edge is sharp"), Variant.Name), BuilderWall.SharpVerticalEdges, 0);
		TestEqual(FString::Printf(TEXT("%s: Builder, rim stays sharp"), Variant.Name), BuilderWall.SharpRimEdges, BuilderWall.RimEdges);
		TArray<FString> Differences;
		TestTrue(FString::Printf(TEXT("%s: Builder geometry = realised (%s)"), Variant.Name, *FString::Join(Differences, TEXT("; "))),
			CompareMeshes(FromBuilder->GetDynamicMesh()->GetMeshRef(), Smoothed->GetDynamicMesh()->GetMeshRef(), 1.e-3, Differences));
		FString Why;
		TestTrue(FString::Printf(TEXT("%s: Builder normals = realised normals at every corner (%s)"), Variant.Name, *Why),
			SameCornerNormals(FromBuilder->GetDynamicMesh()->GetMeshRef(), Smoothed->GetDynamicMesh()->GetMeshRef(), Why));

		// And the shared parity harness over seeds (moved and turned seeds included).
		const FReport Report = Run(DiscBuilder(), Steps);
		TestTrue(FString::Printf(TEXT("%s: parity over seeds (%s)"), Variant.Name, *Report.Summary()), Report.Matches() && !Report.BothEmpty());
	}

	// Set Sharp Edges on the cylinder's vertical edges makes it faceted, like Disc -> Extrude.
	const UPCGDynamicMeshData* Faceted = RunRealised(Cylinder, { EdgeSeamsStep(MakeSeams(EPCGDynMeshEdgeSeamTarget::SharpEdges, EPCGDynMeshEdgeSeamOperation::Set), VerticalSideEdges()) });
	if (TestNotNull(TEXT("Set Sharp Edges on the cylinder runs"), Faceted))
	{
		const FWallShading Wall = MeasureWall(Faceted->GetDynamicMesh()->GetMeshRef());
		AddInfo(TEXT("Cylinder -> Set Sharp Edges: ") + Describe(Wall));
		TestEqual(TEXT("Set: every vertical edge is now sharp"), Wall.SharpVerticalEdges, Wall.VerticalEdges);
		TestEqual(TEXT("Set: the rims are still sharp"), Wall.SharpRimEdges, Wall.RimEdges);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshEdgeSeamsUVTest,
	"PCGUtils.DynMesh.EdgeSeams.UVSeams", PCGUtilsDynMeshEdgeSeamsTests::EdgeSeamsTestFlags)
bool FPCGUtilsDynMeshEdgeSeamsUVTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshEdgeSeamsTests;
	const UPCGDynamicMeshData* Cylinder = RealizeWithoutSeeds(CylinderBuilder(), EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	if (!TestNotNull(TEXT("The cylinder realises"), Cylinder)) { return false; }
	auto CountUVSeams = [](const UPCGDynamicMeshData* Data)
	{
		const FDynamicMesh3& Mesh = Data->GetDynamicMesh()->GetMeshRef();
		const FDynamicMeshUVOverlay* UVs = Mesh.Attributes()->GetUVLayer(0);
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Count += !Mesh.IsBoundaryEdge(EdgeID) && UVs->IsSeamEdge(EdgeID) ? 1 : 0; }
		return Count;
	};
	const int32 Before = CountUVSeams(Cylinder);

	// Set on every edge: every interior edge becomes a UV seam. Clear on every edge: none is.
	const UPCGDynamicMeshData* AllSeams = RunRealised(Cylinder, { EdgeSeamsStep(MakeSeams(EPCGDynMeshEdgeSeamTarget::UVSeams, EPCGDynMeshEdgeSeamOperation::Set), nullptr) });
	const UPCGDynamicMeshData* NoSeams = RunRealised(Cylinder, { EdgeSeamsStep(MakeSeams(EPCGDynMeshEdgeSeamTarget::UVSeams, EPCGDynMeshEdgeSeamOperation::Clear), nullptr) });
	if (TestNotNull(TEXT("Set UV Seams runs"), AllSeams) && TestNotNull(TEXT("Clear UV Seams runs"), NoSeams))
	{
		const FDynamicMesh3& Mesh = AllSeams->GetDynamicMesh()->GetMeshRef();
		int32 Interior = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Interior += Mesh.IsBoundaryEdge(EdgeID) ? 0 : 1; }
		AddInfo(FString::Printf(TEXT("UV seams: before %d, after Set %d of %d interior edges, after Clear %d"), Before, CountUVSeams(AllSeams), Interior, CountUVSeams(NoSeams)));
		TestEqual(TEXT("Set on every edge: every interior edge is a UV seam"), CountUVSeams(AllSeams), Interior);
		TestEqual(TEXT("Clear on every edge: no interior edge is a UV seam"), CountUVSeams(NoSeams), 0);
		TestEqual(TEXT("UV seams leave the normals alone"), MeasureWall(AllSeams->GetDynamicMesh()->GetMeshRef()).SharpVerticalEdges, 0);
	}

	// A UV channel the mesh does not have: an error naming the channel and the count, and no output.
	UPCGDynMeshEdgeSeamsSettings* Missing = MakeSeams(EPCGDynMeshEdgeSeamTarget::UVSeams, EPCGDynMeshEdgeSeamOperation::Set);
	Missing->UVChannel = 5;
	const int32 Layers = Cylinder->GetDynamicMesh()->GetMeshRef().Attributes()->NumUVLayers();
	AddExpectedError(FString::Printf(TEXT("UV Channel is 5, but the mesh has %d UV channel(s)"), Layers), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("Missing UV channel: nothing emitted"), RunRealised(Cylinder, { EdgeSeamsStep(Missing, nullptr) }));

	// Angle Threshold outside 0 to 180: an error naming the value.
	UPCGDynMeshEdgeSeamsSettings* BadAngle = MakeSeams(EPCGDynMeshEdgeSeamTarget::SharpEdges, EPCGDynMeshEdgeSeamOperation::Clear);
	BadAngle->bUseAngleThreshold = true;
	BadAngle->AngleThreshold = 200.0;
	AddExpectedError(TEXT("Angle Threshold is 200 degrees; it must be between 0 and 180"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("Bad angle: nothing emitted"), RunRealised(Cylinder, { EdgeSeamsStep(BadAngle, nullptr) }));
	return true;
}

#endif
