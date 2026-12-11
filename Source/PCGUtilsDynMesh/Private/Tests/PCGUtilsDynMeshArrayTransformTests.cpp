// Copyright Max Harris

// DynMesh | Array's Copy Transform (2026-12-11): cumulative move / turn / scale per copy in Count mode, the load fix that
// moves a saved Constant Offset into it, its cache identity, the selection-region path, and Builder chain parity.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Topology/PCGDynMeshArray.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Selections/GeometrySelection.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"

namespace PCGDynMeshArrayTransformTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGDynamicMeshData* MakeBoxData(const FVector& Size, const FVector& Centre = FVector::ZeroVector)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
			Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(), FTransform(Centre),
			Size.X, Size.Y, Size.Z, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	const UE::Geometry::FDynamicMesh3& MeshOf(const UPCGDynamicMeshData* Data)
	{
		return *Data->GetDynamicMesh()->GetMeshPtr();
	}

	/** Bounds of the corners of triangles [First, First + Num) in ID order: one appended copy. */
	FBox CopyBounds(const UE::Geometry::FDynamicMesh3& Mesh, int32 CopyIndex, int32 TrianglesPerCopy)
	{
		FBox Box(ForceInit);
		int32 Ordinal = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Ordinal >= CopyIndex * TrianglesPerCopy && Ordinal < (CopyIndex + 1) * TrianglesPerCopy)
			{
				const UE::Geometry::FIndex3i T = Mesh.GetTriangle(TriangleID);
				Box += FVector(Mesh.GetVertex(T.A));
				Box += FVector(Mesh.GetVertex(T.B));
				Box += FVector(Mesh.GetVertex(T.C));
			}
			++Ordinal;
		}
		return Box;
	}

	/** Six times the signed volume of one copy's triangles: positive when its faces point outward. */
	double CopySignedVolume(const UE::Geometry::FDynamicMesh3& Mesh, int32 CopyIndex, int32 TrianglesPerCopy)
	{
		double Volume = 0.0;
		int32 Ordinal = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Ordinal >= CopyIndex * TrianglesPerCopy && Ordinal < (CopyIndex + 1) * TrianglesPerCopy)
			{
				const UE::Geometry::FIndex3i T = Mesh.GetTriangle(TriangleID);
				Volume += Mesh.GetVertex(T.A).Dot(Mesh.GetVertex(T.B).Cross(Mesh.GetVertex(T.C)));
			}
			++Ordinal;
		}
		return Volume;
	}

	bool RunOperation(const FPCGUtilsDynMeshArrayOperation& Operation, UPCGDynamicMeshData* Data,
		bool bHasBuilderFrame = false, const FTransform& BuilderFrame = FTransform::Identity)
	{
		FPCGUtilsDynMeshProcessInvocation Invocation;
		Invocation.MeshData = Data;
		Invocation.bHasBuilderFrame = bHasBuilderFrame;
		Invocation.BuilderFrame = BuilderFrame;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		return Operation.Execute(Invocation, Outcome);
	}

	/** The operation the node captures from its settings, run on Data. */
	bool RunSettings(const UPCGDynMeshArraySettings* Settings, UPCGDynamicMeshData* Data,
		bool bHasBuilderFrame = false, const FTransform& BuilderFrame = FTransform::Identity)
	{
		const TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation = Settings->CreateProcessOperation(nullptr);
		const FPCGUtilsDynMeshArrayOperation* Array = static_cast<const FPCGUtilsDynMeshArrayOperation*>(Operation.Get());
		return Array && RunOperation(*Array, Data, bHasBuilderFrame, BuilderFrame);
	}

	/** Same vertex IDs at the same positions within Tolerance, and the same triangles. */
	bool SameMesh(const UE::Geometry::FDynamicMesh3& A, const UE::Geometry::FDynamicMesh3& B, double Tolerance, FString& OutWhy)
	{
		if (A.VertexCount() != B.VertexCount() || A.TriangleCount() != B.TriangleCount())
		{
			OutWhy = FString::Printf(TEXT("counts differ: %d/%d vertices, %d/%d triangles"), A.VertexCount(), B.VertexCount(), A.TriangleCount(), B.TriangleCount());
			return false;
		}
		for (const int32 VertexID : A.VertexIndicesItr())
		{
			if (!B.IsVertex(VertexID) || FVector(A.GetVertex(VertexID) - B.GetVertex(VertexID)).GetAbsMax() > Tolerance)
			{
				OutWhy = FString::Printf(TEXT("vertex %d differs: %s vs %s"), VertexID, *FVector(A.GetVertex(VertexID)).ToString(),
					B.IsVertex(VertexID) ? *FVector(B.GetVertex(VertexID)).ToString() : TEXT("missing"));
				return false;
			}
		}
		for (const int32 TriangleID : A.TriangleIndicesItr())
		{
			if (!B.IsTriangle(TriangleID) || A.GetTriangle(TriangleID) != B.GetTriangle(TriangleID))
			{
				OutWhy = FString::Printf(TEXT("triangle %d differs"), TriangleID);
				return false;
			}
		}
		return true;
	}

	FPCGUtilsDynMeshArrayOperation StackOperation(int32 Count, const FVector& Offset, const FVector& Scale,
		const FVector& RelativeOffset = FVector::ZeroVector)
	{
		FPCGUtilsDynMeshArrayOperation Operation;
		Operation.Mode = EPCGUtilsDynMeshArrayMode::Count;
		Operation.Count = Count;
		Operation.RelativeOffset = RelativeOffset;
		Operation.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
		// The node's defaults, except Orientation (Actor Local here so no Builder frame is involved).
		Operation.CopyTransform = GetDefault<UPCGDynMeshArraySettings>()->CopyTransform;
		Operation.CopyTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		Operation.CopyTransform.Offset = Offset;
		Operation.CopyTransform.Scale = Scale;
		return Operation;
	}

	const TCHAR* SpaceLabel(EPCGUtilsDynMeshTransformSpace Space)
	{
		switch (Space)
		{
		case EPCGUtilsDynMeshTransformSpace::World: return TEXT("World");
		case EPCGUtilsDynMeshTransformSpace::BuilderLocal: return TEXT("Builder Local");
		case EPCGUtilsDynMeshTransformSpace::DynMeshLocal: return TEXT("DynMesh Local");
		default: return TEXT("Actor Local");
		}
	}

	/** A turned, non-uniformly scaled Builder frame: the case where the legacy closed form is easiest to disturb. */
	FTransform AwkwardBuilderFrame()
	{
		return FTransform(FRotator(10.0, 35.0, -20.0), FVector(40.0, -15.0, 7.0), FVector(1.5, 0.75, 2.0));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayShrinkingStackTest,
	"PCGUtils.DynMesh.Array.CopyTransform.ShrinkingStack", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayShrinkingStackTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	{
		// Offset Z 150, Scale 0.5, default pivot: concentric copies at Z 0, 150, 300, each half the one before.
		UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0));
		const int32 N = MeshOf(Data).TriangleCount();
		TestTrue(TEXT("Stack executes"), RunOperation(StackOperation(3, FVector(0, 0, 150), FVector(0.5)), Data));
		TestEqual(TEXT("Three copies of the source"), MeshOf(Data).TriangleCount(), N * 3);
		const double Sizes[] = { 100.0, 50.0, 25.0 };
		for (int32 Copy = 0; Copy < 3; ++Copy)
		{
			const FBox Box = CopyBounds(MeshOf(Data), Copy, N);
			TestTrue(FString::Printf(TEXT("Copy %d is %g wide (got %s)"), Copy, Sizes[Copy], *Box.GetSize().ToString()),
				Box.GetSize().Equals(FVector(Sizes[Copy]), 1.e-3));
			TestTrue(FString::Printf(TEXT("Copy %d is centred on the axis at Z %g (got %s)"), Copy, 150.0 * Copy, *Box.GetCenter().ToString()),
				Box.GetCenter().Equals(FVector(0, 0, 150.0 * Copy), 1.e-3));
		}
	}
	{
		// The designer's stack: Relative Offset (0, 0, 1) and Scale 0.8. Relative Offset is measured on the source, so the
		// centres step 100 while each ring is 0.8 of the one below.
		UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0));
		const int32 N = MeshOf(Data).TriangleCount();
		TestTrue(TEXT("Relative stack executes"), RunOperation(StackOperation(3, FVector::ZeroVector, FVector(0.8), FVector(0, 0, 1)), Data));
		const double Sizes[] = { 100.0, 80.0, 64.0 };
		for (int32 Copy = 0; Copy < 3; ++Copy)
		{
			const FBox Box = CopyBounds(MeshOf(Data), Copy, N);
			TestTrue(FString::Printf(TEXT("Relative stack copy %d is %g wide (got %s)"), Copy, Sizes[Copy], *Box.GetSize().ToString()),
				Box.GetSize().Equals(FVector(Sizes[Copy]), 1.e-3));
			TestTrue(FString::Printf(TEXT("Relative stack copy %d is concentric at Z %g (got %s)"), Copy, 100.0 * Copy, *Box.GetCenter().ToString()),
				Box.GetCenter().Equals(FVector(0, 0, 100.0 * Copy), 1.e-3));
		}
	}
	{
		// Anchor at the bottom: each copy scales about its own bottom face.
		UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0));
		const int32 N = MeshOf(Data).TriangleCount();
		FPCGUtilsDynMeshArrayOperation Operation = StackOperation(3, FVector(0, 0, 100), FVector(0.5));
		Operation.CopyTransform.PivotAnchor = FVector(0.5, 0.5, 0.0);
		TestTrue(TEXT("Bottom-anchored stack executes"), RunOperation(Operation, Data));
		const double Bottoms[] = { -50.0, 50.0, 150.0 };
		for (int32 Copy = 0; Copy < 3; ++Copy)
		{
			const FBox Box = CopyBounds(MeshOf(Data), Copy, N);
			TestTrue(FString::Printf(TEXT("Bottom-anchored copy %d starts at Z %g (got %g)"), Copy, Bottoms[Copy], Box.Min.Z),
				FMath::IsNearlyEqual(Box.Min.Z, Bottoms[Copy], 1.e-3));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayRotationPerCopyTest,
	"PCGUtils.DynMesh.Array.CopyTransform.RotationPerCopy", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayRotationPerCopyTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	// A 100 x 50 x 20 box, Yaw 30 per copy about each copy's own centre, Offset X 200.
	UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0, 50.0, 20.0));
	const int32 N = MeshOf(Data).TriangleCount();
	FPCGUtilsDynMeshArrayOperation Operation = StackOperation(3, FVector(200, 0, 0), FVector::OneVector);
	Operation.CopyTransform.Rotation = FRotator(0.0, 30.0, 0.0);
	TestTrue(TEXT("Rotating array executes"), RunOperation(Operation, Data));
	for (int32 Copy = 0; Copy < 3; ++Copy)
	{
		const double Angle = FMath::DegreesToRadians(30.0 * Copy);
		const FVector Expected(100.0 * FMath::Abs(FMath::Cos(Angle)) + 50.0 * FMath::Abs(FMath::Sin(Angle)),
			100.0 * FMath::Abs(FMath::Sin(Angle)) + 50.0 * FMath::Abs(FMath::Cos(Angle)), 20.0);
		const FBox Box = CopyBounds(MeshOf(Data), Copy, N);
		TestTrue(FString::Printf(TEXT("Copy %d is turned %g degrees in total (extent %s, expected %s)"), Copy, 30.0 * Copy,
			*Box.GetSize().ToString(), *Expected.ToString()), Box.GetSize().Equals(Expected, 1.e-3));
		TestTrue(FString::Printf(TEXT("Copy %d turns in place at X %g (got %s)"), Copy, 200.0 * Copy, *Box.GetCenter().ToString()),
			Box.GetCenter().Equals(FVector(200.0 * Copy, 0, 0), 1.e-3));
	}

	// A fixed pivot (Actor Local Origin) is Blender's Object Offset: copy 2's centre is the offset turned once more.
	UPCGDynamicMeshData* Spiral = MakeBoxData(FVector(100.0, 50.0, 20.0));
	Operation.CopyTransform.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	Operation.CopyTransform.Rotation = FRotator(0.0, 90.0, 0.0);
	TestTrue(TEXT("Spiral array executes"), RunOperation(Operation, Spiral));
	// Copy 1: turned 90 about the origin, then moved (200, 0, 0). Copy 2: copy 1 turned 90 about the origin, (0, 200, 0), plus (200, 0, 0).
	TestTrue(FString::Printf(TEXT("Fixed pivot: copy 2 centre is (200, 200, 0) (got %s)"), *CopyBounds(MeshOf(Spiral), 2, N).GetCenter().ToString()),
		CopyBounds(MeshOf(Spiral), 2, N).GetCenter().Equals(FVector(200, 200, 0), 1.e-3));

	// A negative scale product mirrors the copy; its faces must still point outward.
	UPCGDynamicMeshData* Mirrored = MakeBoxData(FVector(100.0));
	FPCGUtilsDynMeshArrayOperation Mirror = StackOperation(3, FVector(200, 0, 0), FVector(-1.0, 1.0, 1.0));
	TestTrue(TEXT("Mirroring array executes"), RunOperation(Mirror, Mirrored));
	// Unreal's winding gives an outward closed box a negative signed volume here; each copy must match the source's sign.
	const double SourceVolume = CopySignedVolume(MeshOf(Mirrored), 0, N);
	TestTrue(TEXT("The source box has a non-zero signed volume"), FMath::Abs(SourceVolume) > 1.0);
	for (int32 Copy = 1; Copy < 3; ++Copy)
	{
		const double Volume = CopySignedVolume(MeshOf(Mirrored), Copy, N);
		TestTrue(FString::Printf(TEXT("Copy %d of a mirroring array faces the same way as the source (signed volume %g, source %g)"), Copy, Volume, SourceVolume),
			Volume * SourceVolume > 0.0 && FMath::IsNearlyEqual(Volume, SourceVolume, FMath::Abs(SourceVolume) * 1.e-6));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayIdentityMatchesLegacyTest,
	"PCGUtils.DynMesh.Array.CopyTransform.IdentityMatchesLegacy", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayIdentityMatchesLegacyTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	for (const EPCGUtilsDynMeshTransformSpace Space : { EPCGUtilsDynMeshTransformSpace::ActorLocal, EPCGUtilsDynMeshTransformSpace::World,
		EPCGUtilsDynMeshTransformSpace::DynMeshLocal, EPCGUtilsDynMeshTransformSpace::BuilderLocal })
	for (const bool bBuilderFrame : { false, true })
	for (const EPCGUtilsDynMeshArrayMode Mode : { EPCGUtilsDynMeshArrayMode::Count, EPCGUtilsDynMeshArrayMode::FitBounds })
	{
		const FString Case = FString::Printf(TEXT("%s, %s, %s"), SpaceLabel(Space), bBuilderFrame ? TEXT("Builder frame") : TEXT("no Builder frame"),
			Mode == EPCGUtilsDynMeshArrayMode::Count ? TEXT("Count") : TEXT("Fit Bounds"));
		FPCGUtilsDynMeshArrayOperation Legacy;
		Legacy.Mode = Mode;
		Legacy.Count = 4;
		Legacy.ConstantOffset = FVector(12.0, -7.0, 30.0);
		Legacy.RelativeOffset = FVector(1.0, 0.0, 0.5);
		Legacy.Space = Space;
		Legacy.Bounds.bIsSet = true;
		Legacy.Bounds.WorldTransform = FTransform::Identity;
		Legacy.Bounds.LocalMin = FVector(-2000.0);
		Legacy.Bounds.LocalMax = FVector(2000.0);
		Legacy.CopyTransform.bEnabled = false; // the code path the node took before Copy Transform existed

		FPCGUtilsDynMeshArrayOperation Identity = Legacy;
		Identity.CopyTransform = GetDefault<UPCGDynMeshArraySettings>()->CopyTransform; // enabled, identity
		for (const EPCGUtilsDynMeshTransformOrientation Orientation : { EPCGUtilsDynMeshTransformOrientation::ActorLocal,
			EPCGUtilsDynMeshTransformOrientation::World, EPCGUtilsDynMeshTransformOrientation::BuilderLocal, EPCGUtilsDynMeshTransformOrientation::Normal })
		{
			Identity.CopyTransform.Orientation = Orientation;
			UPCGDynamicMeshData* A = MakeBoxData(FVector(100.0, 60.0, 40.0), FVector(5.0, 3.0, 1.0));
			UPCGDynamicMeshData* B = MakeBoxData(FVector(100.0, 60.0, 40.0), FVector(5.0, 3.0, 1.0));
			TestTrue(Case + TEXT(": legacy runs"), RunOperation(Legacy, A, bBuilderFrame, AwkwardBuilderFrame()));
			TestTrue(Case + TEXT(": identity Copy Transform runs"), RunOperation(Identity, B, bBuilderFrame, AwkwardBuilderFrame()));
			FString Why;
			TestTrue(FString::Printf(TEXT("%s, Orientation %d: an identity Copy Transform gives the legacy mesh exactly (%s)"), *Case,
				static_cast<int32>(Orientation), *Why), SameMesh(MeshOf(A), MeshOf(B), 0.0, Why));
		}
	}

	// And the legacy result itself is what Constant plus Relative Offset always meant: Count 3, Actor Local.
	UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0));
	FPCGUtilsDynMeshArrayOperation Plain;
	Plain.Count = 3;
	Plain.ConstantOffset = FVector(0, 0, 20);
	Plain.RelativeOffset = FVector(0, 0, 1);
	Plain.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
	Plain.CopyTransform = GetDefault<UPCGDynMeshArraySettings>()->CopyTransform;
	TestTrue(TEXT("Plain legacy-style array executes"), RunOperation(Plain, Data));
	TestTrue(TEXT("Copies step 120 in Z (100 relative + 20 constant)"),
		CopyBounds(MeshOf(Data), 2, MeshOf(Data).TriangleCount() / 3).GetCenter().Equals(FVector(0, 0, 240), 1.e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayLegacyLoadTest,
	"PCGUtils.DynMesh.Array.CopyTransform.LegacyConstantOffsetLoad", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayLegacyLoadTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	for (const EPCGUtilsDynMeshTransformSpace Space : { EPCGUtilsDynMeshTransformSpace::ActorLocal, EPCGUtilsDynMeshTransformSpace::World,
		EPCGUtilsDynMeshTransformSpace::DynMeshLocal, EPCGUtilsDynMeshTransformSpace::BuilderLocal })
	for (const bool bBuilderFrame : { false, true })
	{
		// Count mode: Fit Bounds needs its Bounds pin read by a running node; its step goes through the same Space path,
		// covered on the operation by IdentityMatchesLegacy.
		const FString Case = FString::Printf(TEXT("%s, %s"), SpaceLabel(Space), bBuilderFrame ? TEXT("Builder frame") : TEXT("no Builder frame"));
		// A node as an older save loads it: its own values, Copy Transform at the class defaults.
		UPCGDynMeshArraySettings* Saved = NewObject<UPCGDynMeshArraySettings>();
		Saved->Mode = EPCGUtilsDynMeshArrayMode::Count;
		Saved->Count = 3;
		Saved->ConstantOffset = FVector(10.0, 20.0, 30.0);
		Saved->RelativeOffset = FVector(0.0, 0.0, 1.0);
		Saved->Space = Space;

		UPCGDynamicMeshData* Before = MakeBoxData(FVector(100.0, 60.0, 40.0), FVector(5.0, 3.0, 1.0));
		TestTrue(Case + TEXT(": the unmigrated node runs"), RunSettings(Saved, Before, bBuilderFrame, AwkwardBuilderFrame()));

		UPCGDynMeshArraySettings* Migrated = DuplicateObject(Saved, GetTransientPackage());
		TestTrue(Case + TEXT(": the load fix changes the node"), Migrated->ApplyLegacyConstantOffsetLoad(false, false));
		TestTrue(Case + TEXT(": Constant Offset is cleared"), Migrated->ConstantOffset.IsZero());
		TestTrue(Case + TEXT(": Copy Transform carries the offset"), Migrated->CopyTransform.Offset.Equals(FVector(10.0, 20.0, 30.0), 0.0));
		TestTrue(Case + TEXT(": Copy Transform is enabled"), Migrated->CopyTransform.bEnabled);
		const EPCGUtilsDynMeshTransformOrientation ExpectedOrientation =
			Space == EPCGUtilsDynMeshTransformSpace::World ? EPCGUtilsDynMeshTransformOrientation::World :
			Space == EPCGUtilsDynMeshTransformSpace::BuilderLocal ? EPCGUtilsDynMeshTransformOrientation::BuilderLocal :
			EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		TestTrue(Case + TEXT(": Orientation follows Space"), Migrated->CopyTransform.Orientation == ExpectedOrientation);

		UPCGDynamicMeshData* After = MakeBoxData(FVector(100.0, 60.0, 40.0), FVector(5.0, 3.0, 1.0));
		TestTrue(Case + TEXT(": the migrated node runs"), RunSettings(Migrated, After, bBuilderFrame, AwkwardBuilderFrame()));
		FString Why;
		TestTrue(FString::Printf(TEXT("%s: the migrated node gives the same mesh exactly (%s)"), *Case, *Why),
			SameMesh(MeshOf(Before), MeshOf(After), 0.0, Why));

		// A wired Constant Offset or Space override pin leaves the node alone: Constant Offset still works.
		UPCGDynMeshArraySettings* Wired = DuplicateObject(Saved, GetTransientPackage());
		TestFalse(Case + TEXT(": a wired ConstantOffset override pin skips the load fix"), Wired->ApplyLegacyConstantOffsetLoad(true, false));
		TestFalse(Case + TEXT(": a wired Space override pin skips the load fix"), Wired->ApplyLegacyConstantOffsetLoad(false, true));
		TestTrue(Case + TEXT(": a skipped node keeps Constant Offset"), Wired->ConstantOffset.Equals(FVector(10.0, 20.0, 30.0), 0.0));
		TestTrue(Case + TEXT(": a skipped node keeps a zero Copy Transform Offset"), Wired->CopyTransform.Offset.IsZero());
		UPCGDynamicMeshData* WiredMesh = MakeBoxData(FVector(100.0, 60.0, 40.0), FVector(5.0, 3.0, 1.0));
		TestTrue(Case + TEXT(": the skipped node runs"), RunSettings(Wired, WiredMesh, bBuilderFrame, AwkwardBuilderFrame()));
		TestTrue(FString::Printf(TEXT("%s: Constant Offset (Legacy) still moves the copies (%s)"), *Case, *Why),
			SameMesh(MeshOf(Before), MeshOf(WiredMesh), 0.0, Why));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayCopyTransformCrcTest,
	"PCGUtils.DynMesh.Array.CopyTransform.CacheIdentity", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayCopyTransformCrcTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	using namespace PCGUtilsDynMeshBuilderParity;
	UPCGBoxBuilderSettings* Box = NewObject<UPCGBoxBuilderSettings>();
	UPCGDynMeshArraySettings* Array = NewObject<UPCGDynMeshArraySettings>();
	auto Full = [&]() -> uint32
	{
		FStep Step;
		Step.Settings = Array;
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(Box->CreateFactory(nullptr)), { Step });
		return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0u;
	};
	const uint32 Base = Full();
	TestNotEqual(TEXT("The Box -> Array chain builds"), Base, 0u);
	TestEqual(TEXT("An unchanged rebuild has the same CRC"), Full(), Base);

	struct FChange { const TCHAR* What; TFunction<void()> Apply; TFunction<void()> Undo; };
	const FChange Changes[] = {
		{ TEXT("Copy Transform Offset"), [&] { Array->CopyTransform.Offset.Z = 25.0; }, [&] { Array->CopyTransform.Offset.Z = 0.0; } },
		{ TEXT("Copy Transform Rotation"), [&] { Array->CopyTransform.Rotation.Yaw = 15.0; }, [&] { Array->CopyTransform.Rotation.Yaw = 0.0; } },
		{ TEXT("Copy Transform Scale"), [&] { Array->CopyTransform.Scale = FVector(0.8); }, [&] { Array->CopyTransform.Scale = FVector::OneVector; } },
		{ TEXT("Copy Transform Pivot"), [&] { Array->CopyTransform.Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin; }, [&] { Array->CopyTransform.Pivot = EPCGUtilsDynMeshTransformPivot::SelectionBounds; } },
		{ TEXT("Copy Transform Orientation"), [&] { Array->CopyTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::World; }, [&] { Array->CopyTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::BuilderLocal; } },
		{ TEXT("Constant Offset (Legacy)"), [&] { Array->ConstantOffset.X = 5.0; }, [&] { Array->ConstantOffset.X = 0.0; } },
	};
	for (const FChange& Change : Changes)
	{
		Change.Apply();
		TestNotEqual(FString::Printf(TEXT("Changing %s changes the chain's CRC"), Change.What), Full(), Base);
		Change.Undo();
	}
	TestEqual(TEXT("Back to the original settings: the original CRC"), Full(), Base);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArraySelectionRegionTest,
	"PCGUtils.DynMesh.Array.CopyTransform.SelectionRegion", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArraySelectionRegionTest::RunTest(const FString&)
{
	using namespace PCGDynMeshArrayTransformTests;
	using namespace UE::Geometry;
	// Box A at the origin, box B at X 1000. Only A's faces are selected: A is stacked and shrunk, B is untouched.
	UPCGDynamicMeshData* Data = MakeBoxData(FVector(100.0));
	const int32 N = MeshOf(Data).TriangleCount();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
		FTransform(FVector(1000.0, 0.0, 0.0)), 100.0, 100.0, 100.0, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);

	FGeometrySelection Selection;
	Selection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	for (const int32 TriangleID : MeshOf(Data).TriangleIndicesItr())
	{
		const FIndex3i T = MeshOf(Data).GetTriangle(TriangleID);
		if (MeshOf(Data).GetVertex(T.A).X < 500.0) { Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
	}
	UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
	SelectionData->Initialize(Data, MoveTemp(Selection));

	FPCGUtilsDynMeshProcessInvocation Invocation;
	Invocation.MeshData = Data;
	Invocation.SelectionData = SelectionData;
	FPCGUtilsDynMeshProcessOutcome Outcome;
	TestTrue(TEXT("Selection-region stack executes"), StackOperation(3, FVector(0, 0, 150), FVector(0.5)).Execute(Invocation, Outcome));
	TestEqual(TEXT("Three copies of the selected box plus the untouched one"), MeshOf(Data).TriangleCount(), N * 4);

	FBox Selected(ForceInit), Unselected(ForceInit);
	for (const int32 VertexID : MeshOf(Data).VertexIndicesItr())
	{
		const FVector P(MeshOf(Data).GetVertex(VertexID));
		(P.X < 500.0 ? Selected : Unselected) += P;
	}
	TestTrue(FString::Printf(TEXT("The unselected box is unchanged (got %s)"), *Unselected.ToString()),
		Unselected.Min.Equals(FVector(950.0, -50.0, -50.0), 1.e-3) && Unselected.Max.Equals(FVector(1050.0, 50.0, 50.0), 1.e-3));
	TestTrue(FString::Printf(TEXT("The selected box stacks to Z 312.5 (got %s)"), *Selected.ToString()),
		Selected.Min.Equals(FVector(-50.0, -50.0, -50.0), 1.e-3) && FMath::IsNearlyEqual(Selected.Max.Z, 312.5, 1.e-3) &&
		FMath::IsNearlyEqual(Selected.Max.X, 50.0, 1.e-3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshArrayCopyTransformParityTest,
	"PCGUtils.DynMesh.Array.CopyTransform.BuilderParity", PCGDynMeshArrayTransformTests::Flags)
bool FPCGDynMeshArrayCopyTransformParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParity;
	// Unrotated seeds only: on a realised mesh there is no Builder frame, so frame-dependent settings differ for turned
	// seeds by design (as for Mirror). DynMesh Local Space and Actor Local Orientation mean the same thing in both runs.
	FOptions Options;
	Options.SeedTransforms = { FTransform::Identity, FTransform(FVector(300.0, -120.0, 40.0)) };

	struct FCase { const TCHAR* Name; TFunction<const UPCGUtilsDynMeshBuilderFactoryData*()> Leaf; };
	const FCase Leaves[] = {
		{ TEXT("Torus"), [] { return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGTorusBuilderSettings>()->CreateFactory(nullptr)); } },
		{ TEXT("Box"), [] { return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr)); } },
	};
	for (const FCase& Leaf : Leaves)
	for (const EPCGUtilsDynMeshTransformPivot Pivot : { EPCGUtilsDynMeshTransformPivot::SelectionBounds, EPCGUtilsDynMeshTransformPivot::SelectionMedian })
	{
		UPCGDynMeshArraySettings* Array = NewObject<UPCGDynMeshArraySettings>();
		Array->Count = 4;
		Array->RelativeOffset = FVector(0.0, 0.0, 1.0);
		Array->Space = EPCGUtilsDynMeshTransformSpace::DynMeshLocal;
		Array->CopyTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		Array->CopyTransform.Pivot = Pivot;
		Array->CopyTransform.Offset = FVector(0.0, 0.0, 5.0);
		Array->CopyTransform.Rotation = FRotator(0.0, 20.0, 0.0);
		Array->CopyTransform.Scale = FVector(0.8);
		FStep Step;
		Step.Settings = Array;
		const FReport Report = Run(Leaf.Leaf(), { Step }, Options);
		TestFalse(FString::Printf(TEXT("%s -> Array (turn + shrink), pivot %d: produced a mesh"), Leaf.Name, static_cast<int32>(Pivot)), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("%s -> Array (turn + shrink), pivot %d: as a Builder = realised first (%s)"), Leaf.Name,
			static_cast<int32>(Pivot), *Report.Summary()), Report.Matches());
	}
	return true;
}

#endif
