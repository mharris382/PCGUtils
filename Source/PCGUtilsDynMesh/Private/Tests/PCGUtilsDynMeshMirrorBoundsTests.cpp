// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "UDynamicMesh.h"
#include <limits>

namespace PCGUtilsDynMeshMirrorBoundsTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A Size cube whose bounds are X, Y -Size/2..Size/2 and Z Bottom..Bottom + Height, appended to Data. */
	void AppendBox(UPCGDynamicMeshData* Data, double Height, double Bottom = 0.0, const FVector& Offset = FVector::ZeroVector, double Size = 20.0)
	{
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
			Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(), FTransform(Offset + FVector(0, 0, Bottom)),
			Size, Size, Height, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Base);
	}

	UPCGDynamicMeshData* MakeBox(double Height, double Bottom = 0.0)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		AppendBox(Data, Height, Bottom);
		return Data;
	}

	FPCGUtilsDynMeshMirrorOperation MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis Axis, EPCGUtilsJustifyFrom Anchor, bool bKeepPositiveSide)
	{
		FPCGUtilsDynMeshMirrorOperation Operation;
		Operation.PlanePlacement = EPCGUtilsPlaneTransformMode::BoundsRelative;
		Operation.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
		Operation.PlaneAxis = Axis;
		Operation.PlaneAnchor = Anchor;
		Operation.Options.bApplyPlaneCut = true;
		Operation.Options.bWeldAlongPlane = true;
		// The cut keeps the side the normal points away from; Flip Cut Side keeps the side it points to.
		Operation.Options.bFlipCutSide = bKeepPositiveSide;
		return Operation;
	}

	const UE::Geometry::FDynamicMesh3* Run(const FPCGUtilsDynMeshMirrorOperation& Operation, UPCGDynamicMeshData* Data,
		const UPCGDynamicMeshSelectionData* Selection = nullptr)
	{
		FPCGUtilsDynMeshProcessInvocation Invocation;
		Invocation.MeshData = Data;
		Invocation.SelectionData = Selection;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		Operation.Execute(Invocation, Outcome);
		return Data->GetDynamicMesh()->GetMeshPtr();
	}

	FBox Bounds(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		const UE::Geometry::FAxisAlignedBox3d B = Mesh.GetBounds();
		return FBox(FVector(B.Min), FVector(B.Max));
	}

	bool IsClosed(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			if (Mesh.IsBoundaryEdge(EdgeID))
			{
				return false;
			}
		}
		return Mesh.TriangleCount() > 0;
	}

	/** Pairs of distinct vertices closer than Tolerance: an unwelded seam leaves them. */
	int32 CoincidentVertexPairs(const UE::Geometry::FDynamicMesh3& Mesh, double Tolerance = 1e-3)
	{
		TArray<FVector> Positions;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			Positions.Add(FVector(Mesh.GetVertex(VertexID)));
		}
		int32 Pairs = 0;
		for (int32 A = 0; A < Positions.Num(); ++A)
		{
			for (int32 B = A + 1; B < Positions.Num(); ++B)
			{
				Pairs += FVector::DistSquared(Positions[A], Positions[B]) < Tolerance * Tolerance ? 1 : 0;
			}
		}
		return Pairs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorBoundsMinTest, "PCGUtils.DynMesh.Mirror.BoundsMinOnZFollowsTheMesh",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorBoundsMinTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	struct FCase { const TCHAR* Name; EPCGUtilsDynMeshProjectAlignAxis Axis; bool bFlipCutSide; };
	for (const FCase& Case : {FCase{TEXT("Z, Flip Cut Side on"), EPCGUtilsDynMeshProjectAlignAxis::Z, true},
		FCase{TEXT("-Z, Flip Cut Side off"), EPCGUtilsDynMeshProjectAlignAxis::NegativeZ, false}})
	{
		// The same settings on boxes of two heights: the plane follows the bottom face, nothing typed.
		for (const double Height : {20.0, 30.0})
		{
			const FString Name = FString::Printf(TEXT("%s, height %g"), Case.Name, Height);
			const UE::Geometry::FDynamicMesh3* Mesh = Run(MakeBoundsMirror(Case.Axis, EPCGUtilsJustifyFrom::Min, Case.bFlipCutSide), MakeBox(Height));
			if (!TestNotNull(*(Name + TEXT(": mesh")), Mesh)) { continue; }
			const FBox B = Bounds(*Mesh);
			TestEqual(*(Name + TEXT(": the box above the bottom plus its reflection below (min Z)")), B.Min.Z, -Height, 1e-3);
			TestEqual(*(Name + TEXT(": max Z unchanged")), B.Max.Z, Height, 1e-3);
			TestEqual(*(Name + TEXT(": X untouched")), B.GetSize().X, 20.0, 1e-3);
			TestTrue(*(Name + TEXT(": closed: the seam is welded and the bottom face cut away")), IsClosed(*Mesh));
			TestEqual(*(Name + TEXT(": no duplicate seam vertices")), CoincidentVertexPairs(*Mesh), 0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorBoundsAnchorsTest, "PCGUtils.DynMesh.Mirror.BoundsAnchorsAndOffset",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorBoundsAnchorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	// Box Z 0..20. Each case: anchor, offset, keep the +Z side?, expected result Z range.
	struct FCase { const TCHAR* Name; EPCGUtilsJustifyFrom Anchor; double Value; double Offset; bool bKeepUp; double MinZ; double MaxZ; };
	const FCase Cases[] = {
		{TEXT("Max, keep below: mirrored across the top"), EPCGUtilsJustifyFrom::Max, 0.5, 0.0, false, 0.0, 40.0},
		{TEXT("Center + offset 5 (plane Z 15), keep below"), EPCGUtilsJustifyFrom::Center, 0.5, 5.0, false, 0.0, 30.0},
		{TEXT("Center (plane Z 10), keep above"), EPCGUtilsJustifyFrom::Center, 0.5, 0.0, true, 0.0, 20.0},
		{TEXT("Custom 0.25 (plane Z 5), keep below"), EPCGUtilsJustifyFrom::Custom, 0.25, 0.0, false, 0.0, 10.0},
		{TEXT("Min + offset -5 (plane Z -5), keep above"), EPCGUtilsJustifyFrom::Min, 0.5, -5.0, true, -30.0, 20.0},
		{TEXT("Pivot (plane Z 0 = the origin)"), EPCGUtilsJustifyFrom::Pivot, 0.5, 0.0, true, -20.0, 20.0},
	};
	for (const FCase& Case : Cases)
	{
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, Case.Anchor, Case.bKeepUp);
		Operation.PlaneAnchorValue = Case.Value;
		Operation.PlaneOffset = Case.Offset;
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, MakeBox(20.0, Case.Anchor == EPCGUtilsJustifyFrom::Pivot ? 5.0 : 0.0));
		if (!TestNotNull(Case.Name, Mesh)) { continue; }
		const FBox B = Bounds(*Mesh);
		TestEqual(*FString::Printf(TEXT("%s: min Z"), Case.Name), B.Min.Z, Case.Anchor == EPCGUtilsJustifyFrom::Pivot ? -25.0 : Case.MinZ, 1e-3);
		TestEqual(*FString::Printf(TEXT("%s: max Z"), Case.Name), B.Max.Z, Case.Anchor == EPCGUtilsJustifyFrom::Pivot ? 25.0 : Case.MaxZ, 1e-3);
		TestTrue(*FString::Printf(TEXT("%s: closed"), Case.Name), IsClosed(*Mesh));
	}
	// The plane itself, straight from the placement maths: X axis, Max anchor on a box measured X -10..10.
	FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::NegativeX, EPCGUtilsJustifyFrom::Max, false);
	Operation.PlaneOffset = 3.0;
	const FTransform Plane = Operation.ComputeBoundsPlane(FBox(FVector(-10, -10, 0), FVector(10, 10, 20)));
	TestEqual(TEXT("-X plane normal"), Plane.GetUnitAxis(EAxis::Z), FVector(-1, 0, 0), 1e-6);
	TestEqual(TEXT("Max face at X 10, then 3 along the -X normal"), Plane.GetLocation().X, 7.0, 1e-6);
	const FTransform Flat = Operation.ComputeBoundsPlane(FBox(FVector(4, -10, 0), FVector(4, 10, 20)));
	TestEqual(TEXT("A box with no thickness on the axis is still a valid anchor"), Flat.GetLocation().X, 1.0, 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorBoundsBuilderTest, "PCGUtils.DynMesh.Mirror.BoundsRotatedBuilderUsesItsOwnBottom",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorBoundsBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	// A 20 cube Builder with its base at its origin (local Z 0..20), placed by a seed turned 90 degrees about X so its
	// local Z lies along world Y. Mirrored at Bounds / Z / Min with the cut and weld on.
	auto Realize = [this](EPCGUtilsDynMeshTransformSpace Space) -> FBox
	{
		UPCGCreatePrimitiveBoxSettings* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->DimensionX = Box->DimensionY = Box->DimensionZ = 20.0f;
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Base;
		UPCGPrimitiveBuilderFactoryData* Leaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Leaf->Primitive = Box;
		Leaf->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		Leaf->Fitting.Justification.bDoJustifyX = Leaf->Fitting.Justification.bDoJustifyY = Leaf->Fitting.Justification.bDoJustifyZ = false;

		TSharedPtr<FPCGUtilsDynMeshMirrorOperation> Operation = MakeShared<FPCGUtilsDynMeshMirrorOperation>(
			MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, /*bKeepPositiveSide=*/true));
		Operation->Space = Space;
		UPCGUtilsDynMeshProcessBuilderFactoryData* Mirror = NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>();
		Mirror->ChildBuilder = Leaf;
		Mirror->Operation = Operation;
		Mirror->ProcessLabel = TEXT("DynMeshMirror");

		FPCGUtilsDynMeshBuildContext Seed;
		Seed.Context = nullptr;
		Seed.SeedTransform = FTransform(FRotator(0.0, 0.0, 90.0), FVector(100, 200, 300));
		Seed.SeedLocalBounds = FBox(FVector(-50.0), FVector(50.0));
		FPCGUtilsDynMeshBuildResult Result;
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Built = Mirror->CreateOperation(nullptr);
		if (!TestTrue(TEXT("Builder realises"), Built.IsValid() && Built->Build(Seed, Result)) || !Result.MeshData)
		{
			return FBox(ForceInit);
		}
		const UE::Geometry::FDynamicMesh3* Mesh = Result.MeshData->GetDynamicMesh()->GetMeshPtr();
		TestTrue(TEXT("Builder result closed"), Mesh && IsClosed(*Mesh));
		return Mesh ? Bounds(*Mesh) : FBox(ForceInit);
	};

	const FBox Own = Realize(EPCGUtilsDynMeshTransformSpace::BuilderLocal);
	TestEqual(TEXT("Builder Local: doubled along the builder's own Z, which is world Y (40)"), Own.GetSize().Y, 40.0, 1e-3);
	TestEqual(TEXT("Builder Local: world Z keeps the cube's 20"), Own.GetSize().Z, 20.0, 1e-3);
	TestEqual(TEXT("Builder Local: centred on the builder's base, at the seed"), Own.GetCenter(), FVector(100, 200, 300), 1e-3);

	// Actor Local measures the placed mesh along actor axes: its world-Z bottom is a side face of the turned cube.
	const FBox Actor = Realize(EPCGUtilsDynMeshTransformSpace::ActorLocal);
	TestEqual(TEXT("Actor Local: doubled along world Z instead (40)"), Actor.GetSize().Z, 40.0, 1e-3);
	TestEqual(TEXT("Actor Local: world Y keeps the cube's 20"), Actor.GetSize().Y, 20.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorBoundsSelectionTest, "PCGUtils.DynMesh.Mirror.BoundsSelectionRegionOrWholeMesh",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorBoundsSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	// Box A: Z 0..20 at the origin, selected. Box B: Z -50..-30 at X 100, not selected.
	auto Make = [](UPCGDynamicMeshData*& OutData) -> const UPCGDynamicMeshSelectionData*
	{
		OutData = NewObject<UPCGDynamicMeshData>();
		AppendBox(OutData, 20.0, 0.0);
		const int32 BoxATriangles = OutData->GetDynamicMesh()->GetMeshPtr()->TriangleCount();
		AppendBox(OutData, 20.0, -50.0, FVector(100, 0, 0));
		UE::Geometry::FGeometrySelection Selection;
		Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
		for (int32 TriangleID = 0; TriangleID < BoxATriangles; ++TriangleID)
		{
			Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(OutData, MoveTemp(Selection));
		return SelectionData;
	};
	{
		UPCGDynamicMeshData* Data = nullptr;
		const UPCGDynamicMeshSelectionData* Selection = Make(Data);
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, true);
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data, Selection);
		if (TestNotNull(TEXT("Region: mesh"), Mesh))
		{
			const FBox B = Bounds(*Mesh);
			TestEqual(TEXT("Mirrored Region (default): A mirrored across its own bottom, Z -20..20; B untouched below"), B.Min.Z, -50.0, 1e-3);
			TestEqual(TEXT("Mirrored Region: max Z"), B.Max.Z, 20.0, 1e-3);
			int32 BelowA = 0;
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FVector3d P = Mesh->GetVertex(VertexID);
				BelowA += (FMath::Abs(P.X) < 11.0 && P.Z < -19.0 && P.Z > -21.0) ? 1 : 0;
			}
			TestTrue(TEXT("Mirrored Region: A's reflection reaches Z -20"), BelowA > 0);
		}
	}
	{
		UPCGDynamicMeshData* Data = nullptr;
		const UPCGDynamicMeshSelectionData* Selection = Make(Data);
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, true);
		Operation.BoundsSource = EPCGUtilsDynMeshMirrorBoundsSource::WholeMesh;
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data, Selection);
		if (TestNotNull(TEXT("Whole: mesh"), Mesh))
		{
			const FBox B = Bounds(*Mesh);
			TestEqual(TEXT("Whole Mesh: the plane is the whole mesh's bottom (Z -50), so A's reflection lands at Z -120..-100"), B.Min.Z, -120.0, 1e-3);
			TestEqual(TEXT("Whole Mesh: max Z"), B.Max.Z, 20.0, 1e-3);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorExplicitUnchangedTest, "PCGUtils.DynMesh.Mirror.ExplicitTransformMatchesDirectMirror",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorExplicitUnchangedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	// Before Plane Placement existed the node called ApplyMeshMirror(Mirror Plane * Space frame, Options) and nothing
	// else. Explicit Transform (the default) must still give exactly that, vertex for vertex.
	const FTransform Plane(FRotator(10.0, 20.0, 30.0), FVector(1, 2, 7));
	for (const EPCGUtilsDynMeshTransformSpace Space : {EPCGUtilsDynMeshTransformSpace::ActorLocal, EPCGUtilsDynMeshTransformSpace::DynMeshLocal})
	{
		FPCGUtilsDynMeshMirrorOperation Operation;
		TestEqual(TEXT("Default placement is Explicit Transform"), Operation.PlanePlacement, EPCGUtilsPlaneTransformMode::Explicit);
		Operation.MirrorPlane = Plane;
		Operation.Space = Space;
		UPCGDynamicMeshData* Data = MakeBox(20.0);
		UPCGDynamicMeshData* Reference = MakeBox(20.0);
		const FTransform Frame = Space == EPCGUtilsDynMeshTransformSpace::DynMeshLocal
			? FTransform(FVector(Reference->GetDynamicMesh()->GetMeshPtr()->GetBounds().Center())) : FTransform::Identity;
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshMirror(Reference->GetMutableDynamicMesh(), Plane * Frame, Operation.Options);
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data);
		const UE::Geometry::FDynamicMesh3* Expected = Reference->GetDynamicMesh()->GetMeshPtr();
		if (!TestNotNull(TEXT("mesh"), Mesh) || !TestEqual(TEXT("Same vertex count"), Mesh->VertexCount(), Expected->VertexCount())) { continue; }
		TestEqual(TEXT("Same triangle count"), Mesh->TriangleCount(), Expected->TriangleCount());
		double Worst = 0.0;
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			Worst = FMath::Max(Worst, FVector3d::Distance(Mesh->GetVertex(VertexID), Expected->GetVertex(VertexID)));
		}
		TestTrue(*FString::Printf(TEXT("Every vertex where the direct mirror puts it (worst %g)"), Worst), Worst == 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorBoundsValidationTest, "PCGUtils.DynMesh.Mirror.BoundsValidation",
	PCGUtilsDynMeshMirrorBoundsTests::Flags)
bool FPCGDynMeshMirrorBoundsValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorBoundsTests;
	{
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, true);
		Operation.PlaneOffset = TNumericLimits<double>::Max() * 2.0;
		AddExpectedError(TEXT("DynMesh | Mirror: Plane Offset is "), EAutomationExpectedErrorFlags::Contains, 1, false);
		UPCGDynamicMeshData* Data = MakeBox(20.0);
		const int32 Before = Data->GetDynamicMesh()->GetMeshPtr()->VertexCount();
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data);
		TestEqual(TEXT("Non-finite offset leaves the input unchanged"), Mesh->VertexCount(), Before);
		TestEqual(TEXT("... and its bounds"), Bounds(*Mesh).Min.Z, 0.0, 1e-6);
	}
	{
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Custom, true);
		Operation.PlaneAnchorValue = std::numeric_limits<double>::quiet_NaN();
		AddExpectedError(TEXT("DynMesh | Mirror: Plane Anchor Value is "), EAutomationExpectedErrorFlags::Contains, 1, false);
		UPCGDynamicMeshData* Data = MakeBox(20.0);
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data);
		TestEqual(TEXT("Non-finite anchor value leaves the input unchanged"), Bounds(*Mesh).Min.Z, 0.0, 1e-6);
	}
	{
		// An empty mesh is not an error: the plane goes through the Space origin and there is nothing to mirror.
		FPCGUtilsDynMeshMirrorOperation Operation = MakeBoundsMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, true);
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		const UE::Geometry::FDynamicMesh3* Mesh = Run(Operation, Data);
		TestTrue(TEXT("Empty stays empty"), Mesh && Mesh->TriangleCount() == 0);
	}
	return true;
}

#endif
