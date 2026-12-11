// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.h"
#include "GeometryScript/MeshSelectionFunctions.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshStarBuilderTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGStarBuilderSettings* MakeStar()
	{
		UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
		Star->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		Star->Fitting.Justification.bDoJustifyX = Star->Fitting.Justification.bDoJustifyY = Star->Fitting.Justification.bDoJustifyZ = false;
		return Star;
	}

	/** Realises Star through DynMesh | Realize Builders at one seed with bounds -50..50 on every axis. */
	UDynamicMesh* Realize(FAutomationTestBase& Test, UPCGStarBuilderSettings* Star)
	{
		const UPCGUtilsDynMeshFactoryData* Builder = Star->CreateFactory(nullptr);
		if (!Test.TestNotNull(TEXT("Star Builder factory"), Builder))
		{
			return nullptr;
		}
		UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
		Seeds->SetNumPoints(1, /*bInitializeValues=*/false);
		Seeds->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPoint SeedPoint{};
		SeedPoint.SetLocalBounds(FBox(FVector(-50.0), FVector(50.0)));
		FPCGPointValueRanges(Seeds, false).SetFromPoint(0, SeedPoint);

		FPCGContext Context;
		FPCGTaggedData& SeedInput = Context.InputData.TaggedData.Emplace_GetRef();
		SeedInput.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
		SeedInput.Data = Seeds;
		FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
		BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
		BuilderInput.Data = Builder;
		Test.TestTrue(TEXT("Realize Builders executes"), PCGUtilsDynMeshBuilderRealization::Realize(
			&Context, /*bConvertSeedsToLocalSpace=*/false, EPCGUtilsDynMeshBuilderOutputMode::PerSeed,
			FText::FromString(TEXT("Star test"))));
		if (!Test.TestEqual(TEXT("One realised mesh"), Context.OutputData.TaggedData.Num(), 1))
		{
			return nullptr;
		}
		const UPCGDynamicMeshData* Data = Cast<UPCGDynamicMeshData>(Context.OutputData.TaggedData[0].Data);
		return Data ? const_cast<UDynamicMesh*>(Data->GetDynamicMesh()) : nullptr;
	}

	FBox Bounds(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		const UE::Geometry::FAxisAlignedBox3d B = Mesh.GetBounds();
		return FBox(FVector(B.Min), FVector(B.Max));
	}

	double OrientedVolume(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		double Volume = 0.0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			FVector3d A, B, C;
			Mesh.GetTriVertices(TriangleID, A, B, C);
			const double Area = 0.5 * ((B - A).Cross(C - A)).Length();
			Volume += Area * Mesh.GetTriNormal(TriangleID).Dot((A + B + C) / 3.0) / 3.0;
		}
		return Volume;
	}

	int32 BoundaryEdges(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStarBuilderShapeTest, "PCGUtils.DynMesh.Builder.Star.CountsRadiiAndClosedSolid",
	PCGUtilsDynMeshStarBuilderTests::Flags)
bool FPCGUtilsStarBuilderShapeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStarBuilderTests;
	UPCGStarBuilderSettings* Star = MakeStar(); // 5 points, outer 50, inner 20, height 20, base origin.
	UDynamicMesh* Object = Realize(*this, Star);
	if (!TestNotNull(TEXT("Realised"), Object)) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = *Object->GetMeshPtr();
	TestEqual(TEXT("5-point star: 2 rings of 10 outline vertices + 2 cap centres = 22 vertices"), Mesh.VertexCount(), 22);
	TestEqual(TEXT("5-point star: 20 wall triangles + 10 per cap = 40 triangles"), Mesh.TriangleCount(), 40);
	TestEqual(TEXT("No boundary edges (closed)"), BoundaryEdges(Mesh), 0);
	// Ten triangles of sides 50 and 20 meeting at 36 degrees, 20 tall.
	const double Expected = 10.0 * 0.5 * 50.0 * 20.0 * FMath::Sin(FMath::DegreesToRadians(36.0)) * 20.0;
	TestEqual(TEXT("Positive signed volume equal to the star prism's: faces point out"), OrientedVolume(Mesh), Expected, 1e-2);

	int32 Tips = 0, Notches = 0, Centres = 0;
	for (const int32 VertexID : Mesh.VertexIndicesItr())
	{
		const FVector3d P = Mesh.GetVertex(VertexID);
		const double R = FVector2d(P.X, P.Y).Length();
		Tips += FMath::IsNearlyEqual(R, 50.0, 1e-3) ? 1 : 0;
		Notches += FMath::IsNearlyEqual(R, 20.0, 1e-3) ? 1 : 0;
		Centres += FMath::IsNearlyZero(R, 1e-3) ? 1 : 0;
		TestTrue(TEXT("Z within 0..20 (Base origin)"), P.Z > -1e-3 && P.Z < 20.0 + 1e-3);
	}
	TestEqual(TEXT("10 tip vertices at Outer Radius"), Tips, 10);
	TestEqual(TEXT("10 notch vertices at Inner Radius"), Notches, 10);
	TestEqual(TEXT("2 centre vertices"), Centres, 2);
	const FBox B = Bounds(Mesh);
	TestEqual(TEXT("Rotation 0: the first tip is on +X (max X = Outer Radius)"), B.Max.X, 50.0, 1e-3);
	TestEqual(TEXT("Rotation 0: min X is the two tips at 144 and 216 degrees"), B.Min.X, -50.0 * FMath::Cos(FMath::DegreesToRadians(36.0)), 1e-3);
	TestEqual(TEXT("Rotation 0: Y reaches 50 sin 72"), B.Max.Y, 50.0 * FMath::Sin(FMath::DegreesToRadians(72.0)), 1e-3);

	// Height Steps and a flat star.
	Star->HeightSteps = 2;
	if (UDynamicMesh* Stepped = Realize(*this, Star))
	{
		TestEqual(TEXT("Height Steps 2: 4 rings x 10 + 2 = 42 vertices"), Stepped->GetMeshPtr()->VertexCount(), 42);
		TestEqual(TEXT("Height Steps 2: 60 wall + 20 cap = 80 triangles"), Stepped->GetMeshPtr()->TriangleCount(), 80);
	}
	Star->HeightSteps = 0;
	Star->Height = 0.0f;
	if (UDynamicMesh* Flat = Realize(*this, Star))
	{
		TestEqual(TEXT("Flat: 10 outline vertices + 1 centre"), Flat->GetMeshPtr()->VertexCount(), 11);
		TestEqual(TEXT("Flat: one fan of 10 triangles"), Flat->GetMeshPtr()->TriangleCount(), 10);
		bool bAllUp = true;
		for (const int32 TriangleID : Flat->GetMeshPtr()->TriangleIndicesItr())
		{
			bAllUp &= Flat->GetMeshPtr()->GetTriNormal(TriangleID).Z > 0.999;
		}
		TestTrue(TEXT("Flat: every triangle faces +Z"), bAllUp);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStarBuilderRotationTest, "PCGUtils.DynMesh.Builder.Star.RotationAndAttributes",
	PCGUtilsDynMeshStarBuilderTests::Flags)
bool FPCGUtilsStarBuilderRotationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStarBuilderTests;
	UPCGStarBuilderSettings* Star = MakeStar();
	Star->Rotation = 90.0f;
	Star->Origin = EGeometryScriptPrimitiveOriginMode::Center;
	Star->PrimitiveOptions.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerQuad;
	Star->PrimitiveOptions.MaterialID = 3;
	UDynamicMesh* Object = Realize(*this, Star);
	if (!TestNotNull(TEXT("Realised"), Object)) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = *Object->GetMeshPtr();
	const FBox B = Bounds(Mesh);
	TestEqual(TEXT("Rotation 90: the first tip is on +Y"), B.Max.Y, 50.0, 1e-3);
	TestEqual(TEXT("Rotation 90: X is now symmetric (50 sin 72)"), B.Max.X, 50.0 * FMath::Sin(FMath::DegreesToRadians(72.0)), 1e-3);
	TestEqual(TEXT("Center origin: Z -10..10 (min)"), B.Min.Z, -10.0, 1e-3);
	TestEqual(TEXT("Center origin: Z -10..10 (max)"), B.Max.Z, 10.0, 1e-3);

	TSet<int32> Groups;
	for (const int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		Groups.Add(Mesh.GetTriangleGroup(TriangleID));
	}
	TestEqual(TEXT("Per Quad polygroups: one per wall quad (10) + one per cap (2)"), Groups.Num(), 12);
	const UE::Geometry::FDynamicMeshMaterialAttribute* Materials = Mesh.HasAttributes() ? Mesh.Attributes()->GetMaterialID() : nullptr;
	if (TestNotNull(TEXT("Material IDs enabled"), Materials))
	{
		bool bAll = true;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			bAll &= Materials->GetValue(TriangleID) == 3;
		}
		TestTrue(TEXT("Material ID 3 on every triangle"), bAll);
	}
	TestTrue(TEXT("UVs present"), Mesh.HasAttributes() && Mesh.Attributes()->NumUVLayers() > 0);
	TestTrue(TEXT("Normals present"), Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals() != nullptr);

	// Hard edges at tips and notches: the wall normal elements at one tip vertex differ.
	const UE::Geometry::FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
	int32 MaxElementsAtAVertex = 0;
	for (const int32 VertexID : Mesh.VertexIndicesItr())
	{
		TArray<int32> Elements;
		Normals->GetVertexElements(VertexID, Elements);
		MaxElementsAtAVertex = FMath::Max(MaxElementsAtAVertex, Elements.Num());
	}
	TestEqual(TEXT("Each rim vertex has 3 normals: two wall faces and its cap"), MaxElementsAtAVertex, 3);

	Star->PrimitiveOptions.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::SingleGroup;
	if (UDynamicMesh* Single = Realize(*this, Star))
	{
		TSet<int32> SingleGroups;
		for (const int32 TriangleID : Single->GetMeshPtr()->TriangleIndicesItr())
		{
			SingleGroups.Add(Single->GetMeshPtr()->GetTriangleGroup(TriangleID));
		}
		TestEqual(TEXT("Single Group: one polygroup"), SingleGroups.Num(), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStarBuilderCapFanTest, "PCGUtils.DynMesh.Builder.Star.CapIsAFanFromACentreVertex",
	PCGUtilsDynMeshStarBuilderTests::Flags)
bool FPCGUtilsStarBuilderCapFanTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStarBuilderTests;
	UDynamicMesh* Object = Realize(*this, MakeStar());
	if (!TestNotNull(TEXT("Realised"), Object)) { return false; }

	// Select the top cap (+Z normals), as vertices, then contract that selection by one ring.
	FGeometryScriptMeshSelection CapTriangles, CapVertices, Contracted;
	UGeometryScriptLibrary_MeshSelectionFunctions::SelectMeshElementsByNormalAngle(
		Object, CapTriangles, FVector::UpVector, 1.0, EGeometryScriptMeshSelectionType::Triangles);
	UGeometryScriptLibrary_MeshSelectionFunctions::ConvertMeshSelection(
		Object, CapTriangles, CapVertices, EGeometryScriptMeshSelectionType::Vertices, /*bAllowPartialInclusion=*/true);
	UGeometryScriptLibrary_MeshSelectionFunctions::ExpandContractMeshSelection(
		Object, CapVertices, Contracted, /*Iterations=*/1, /*bContract=*/true);
	TArray<int32> CapIDs, Remaining;
	EGeometryScriptMeshSelectionType Type;
	UGeometryScriptLibrary_MeshSelectionFunctions::ConvertMeshSelectionToIndexArray(Object, CapVertices, CapIDs, Type);
	UGeometryScriptLibrary_MeshSelectionFunctions::ConvertMeshSelectionToIndexArray(Object, Contracted, Remaining, Type);
	TestEqual(TEXT("The top cap has 10 outline vertices and a centre"), CapIDs.Num(), 11);
	const UE::Geometry::FDynamicMesh3& Mesh = *Object->GetMeshPtr();
	if (TestEqual(TEXT("Contracting the cap's vertices by one ring leaves exactly one vertex"), Remaining.Num(), 1))
	{
		const FVector3d Centre = Mesh.GetVertex(Remaining[0]);
		TestTrue(TEXT("... the centre of the top cap"), Centre.Equals(FVector3d(0, 0, 20), 1e-3));
	}

	// The same fact read straight from the topology: one top-cap vertex is off the outline, joined to all 10 outline vertices.
	int32 OffOutline = 0;
	int32 CentreID = INDEX_NONE;
	for (const int32 VertexID : CapIDs)
	{
		if (FVector2d(Mesh.GetVertex(VertexID).X, Mesh.GetVertex(VertexID).Y).Length() < 1e-3)
		{
			++OffOutline;
			CentreID = VertexID;
		}
	}
	TestEqual(TEXT("Exactly one top-cap vertex is off the outline"), OffOutline, 1);
	if (CentreID != INDEX_NONE)
	{
		int32 Neighbours = 0;
		for (const int32 Neighbour : Mesh.VtxVerticesItr(CentreID))
		{
			const FVector3d P = Mesh.GetVertex(Neighbour);
			const double R = FVector2d(P.X, P.Y).Length();
			Neighbours += (FMath::IsNearlyEqual(P.Z, 20.0, 1e-3) && (FMath::IsNearlyEqual(R, 50.0, 1e-3) || FMath::IsNearlyEqual(R, 20.0, 1e-3))) ? 1 : 0;
		}
		TestEqual(TEXT("The centre is adjacent to all 2 x Points outline vertices"), Neighbours, 10);
		TestEqual(TEXT("... and to nothing else"), Mesh.GetVtxEdgeCount(CentreID), 10);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStarBuilderFittingTest, "PCGUtils.DynMesh.Builder.Star.FittingUsesItsBounds",
	PCGUtilsDynMeshStarBuilderTests::Flags)
bool FPCGUtilsStarBuilderFittingTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStarBuilderTests;
	// Uniform Min: uniform scale by the smallest fill ratio, centred in the seed's -50..50 box. The star is
	// widest along Y (2 x 50 sin 72 = 95.1), so Y fills exactly 100.
	UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
	TestTrue(TEXT("A new Builder has Scale To Fit off"), Star->Fitting.ScaleToFit.ScaleToFitMode == EPCGUtilsFitMode::None);
	Star->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
	UDynamicMesh* Object = Realize(*this, Star);
	if (!TestNotNull(TEXT("Realised"), Object)) { return false; }
	const FBox B = Bounds(*Object->GetMeshPtr());
	TestEqual(TEXT("Uniform Min fit: Y fills the seed (100)"), B.GetSize().Y, 100.0, 1e-3);
	TestTrue(TEXT("Uniform Min fit: X stays inside"), B.GetSize().X < 100.0);
	TestEqual(TEXT("Uniform scale keeps the aspect"), B.GetSize().X / B.GetSize().Y,
		(50.0 + 50.0 * FMath::Cos(FMath::DegreesToRadians(36.0))) / (100.0 * FMath::Sin(FMath::DegreesToRadians(72.0))), 1e-4);
	TestEqual(TEXT("Centred in the seed box"), B.GetCenter(), FVector::ZeroVector, 1e-3);

	// Individual Fill on every axis: the star spans the seed box exactly.
	Star->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Star->Fitting.ScaleToFit.ScaleToFitX = Star->Fitting.ScaleToFit.ScaleToFitY = Star->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
	if (UDynamicMesh* Filled = Realize(*this, Star))
	{
		const FBox F = Bounds(*Filled->GetMeshPtr());
		TestEqual(TEXT("Fill: min corner"), F.Min, FVector(-50.0), 1e-3);
		TestEqual(TEXT("Fill: max corner"), F.Max, FVector(50.0), 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsStarBuilderValidationTest, "PCGUtils.DynMesh.Builder.Star.Validation",
	PCGUtilsDynMeshStarBuilderTests::Flags)
bool FPCGUtilsStarBuilderValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshStarBuilderTests;
	auto Expect = [this](const TCHAR* Message, TFunctionRef<void(UPCGStarBuilderSettings&)> Edit)
	{
		UPCGStarBuilderSettings* Star = MakeStar();
		Edit(*Star);
		AddExpectedError(Message, EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(*FString::Printf(TEXT("No Builder after: %s"), Message), Star->CreateFactory(nullptr));
	};
	Expect(TEXT("Builder | Star: Points is 2; a star needs at least 3."), [](UPCGStarBuilderSettings& S) { S.Points = 2; });
	Expect(TEXT("Builder | Star: Outer Radius is 0; it must be greater than 0."), [](UPCGStarBuilderSettings& S) { S.OuterRadius = 0.0f; });
	Expect(TEXT("Builder | Star: Inner Radius is -1; it must be greater than 0."), [](UPCGStarBuilderSettings& S) { S.InnerRadius = -1.0f; });
	Expect(TEXT("Builder | Star: Inner Radius (60) must be less than Outer Radius (50)."), [](UPCGStarBuilderSettings& S) { S.InnerRadius = 60.0f; });
	Expect(TEXT("Builder | Star: Inner Radius (50) must be less than Outer Radius (50)."), [](UPCGStarBuilderSettings& S) { S.InnerRadius = 50.0f; });
	Expect(TEXT("Builder | Star: Height is -5; it must be 0 or more."), [](UPCGStarBuilderSettings& S) { S.Height = -5.0f; });
	Expect(TEXT("Builder | Star: Height Steps is -1; it must be 0 or more."), [](UPCGStarBuilderSettings& S) { S.HeightSteps = -1; });
	return true;
}

#endif
