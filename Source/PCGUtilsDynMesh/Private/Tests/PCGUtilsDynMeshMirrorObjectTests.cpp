// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshMirrorObjectTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A box X/Y Size wide centred on Centre's X and Y, Z from Centre.Z to Centre.Z + Height. */
	UPCGDynamicMeshData* MakeBoxAt(const FVector& Centre, double Size = 20.0, double Height = 20.0)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform(Centre), Size, Size, Height, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Base);
		return Data;
	}

	UPCGPointArrayData* MakePoint(const FTransform& Transform, const FBox& LocalBounds, int32 Count = 1)
	{
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Count, /*bInitializeValues=*/false);
		Data->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPoint Point{};
		Point.Transform = Transform;
		Point.SetLocalBounds(LocalBounds);
		FPCGPointValueRanges Ranges(Data, false);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Ranges.SetFromPoint(Index, Point);
		}
		return Data;
	}

	FPCGUtilsDynMeshMirrorOperation MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis Axis, EPCGUtilsJustifyFrom Anchor, bool bKeepNormalSide)
	{
		FPCGUtilsDynMeshMirrorOperation Operation;
		Operation.PlanePlacement = EPCGUtilsPlaneTransformMode::BoundsRelative;
		Operation.BoundsReference = EPCGUtilsDynMeshMirrorBoundsReference::MirrorObject;
		Operation.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
		Operation.PlaneAxis = Axis;
		Operation.PlaneAnchor = Anchor;
		Operation.Options.bApplyPlaneCut = true;
		Operation.Options.bWeldAlongPlane = true;
		Operation.Options.bFlipCutSide = bKeepNormalSide;
		return Operation;
	}

	void SetMeshReference(FPCGUtilsDynMeshMirrorOperation& Operation, const UPCGDynamicMeshData* Reference)
	{
		TArray<FVector> Positions;
		for (const int32 VertexID : Reference->GetDynamicMesh()->GetMeshPtr()->VertexIndicesItr())
		{
			Positions.Add(FVector(Reference->GetDynamicMesh()->GetMeshPtr()->GetVertex(VertexID)));
		}
		Operation.ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Mesh;
		Operation.ReferenceVertices = MakeShared<const TArray<FVector>>(MoveTemp(Positions));
	}

	void SetPointReference(FPCGUtilsDynMeshMirrorOperation& Operation, const FTransform& Transform, const FBox& LocalBounds)
	{
		Operation.ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Point;
		Operation.ReferencePointTransform = Transform;
		Operation.ReferencePointBounds = LocalBounds;
	}

	const FDynamicMesh3* Run(const FPCGUtilsDynMeshMirrorOperation& Operation, UPCGDynamicMeshData* Data)
	{
		FPCGUtilsDynMeshProcessInvocation Invocation;
		Invocation.MeshData = Data;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		Operation.Execute(Invocation, Outcome);
		return Data->GetDynamicMesh()->GetMeshPtr();
	}

	FBox MeshBounds(const FDynamicMesh3& Mesh)
	{
		const FAxisAlignedBox3d B = Mesh.GetBounds();
		return FBox(FVector(B.Min), FVector(B.Max));
	}

	int32 OpenEdges(const FDynamicMesh3& Mesh)
	{
		int32 Open = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			Open += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
		}
		return Open;
	}

	int32 CoincidentPairs(const FDynamicMesh3& Mesh)
	{
		TArray<FVector3d> Positions;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			Positions.Add(Mesh.GetVertex(VertexID));
		}
		int32 Pairs = 0;
		for (int32 A = 0; A < Positions.Num(); ++A)
		{
			for (int32 B = A + 1; B < Positions.Num(); ++B)
			{
				Pairs += FVector3d::DistSquared(Positions[A], Positions[B]) < 1e-6 ? 1 : 0;
			}
		}
		return Pairs;
	}

	/** A box Builder leaf (Base origin) of edge Size, unscaled, aligned into the seed per axis (From = To). */
	UPCGPrimitiveBuilderFactoryData* MakeBoxBuilder(double Size, EPCGUtilsJustifyFrom AlignX, const FTransform& LocalTransform = FTransform::Identity)
	{
		UPCGCreatePrimitiveBoxSettings* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->DimensionX = Box->DimensionY = Box->DimensionZ = static_cast<float>(Size);
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Base;
		UPCGPrimitiveBuilderFactoryData* Leaf = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Leaf->Primitive = Box;
		Leaf->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		Leaf->Fitting.Justification.bDoJustifyX = Leaf->Fitting.Justification.bDoJustifyY = Leaf->Fitting.Justification.bDoJustifyZ = true;
		Leaf->Fitting.Justification.JustifyX.From = AlignX;
		Leaf->Fitting.Justification.JustifyX.To = EPCGUtilsJustifyTo::Same;
		Leaf->Fitting.Justification.JustifyY.From = EPCGUtilsJustifyFrom::Center;
		Leaf->Fitting.Justification.JustifyY.To = EPCGUtilsJustifyTo::Same;
		Leaf->Fitting.Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Center;
		Leaf->Fitting.Justification.JustifyZ.To = EPCGUtilsJustifyTo::Same;
		Leaf->Fitting.LocalTransform = LocalTransform;
		return Leaf;
	}

	FPCGUtilsDynMeshBuildContext MakeSeed()
	{
		FPCGUtilsDynMeshBuildContext Seed;
		Seed.Context = nullptr;
		Seed.SeedTransform = FTransform::Identity;
		Seed.SeedLocalBounds = FBox(FVector(-50.0), FVector(50.0));
		return Seed;
	}

	const UPCGDynamicMeshData* Realize(const UPCGUtilsDynMeshBuilderFactoryData* Builder, FPCGUtilsDynMeshBuildResult& Result)
	{
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder ? Builder->CreateOperation(nullptr) : nullptr;
		return Operation.IsValid() && Operation->Build(MakeSeed(), Result) ? Result.MeshData : nullptr;
	}

	UPCGUtilsDynMeshProcessBuilderFactoryData* MakeDecorator(const UPCGUtilsDynMeshBuilderFactoryData* Child,
		const UPCGUtilsDynMeshBuilderFactoryData* Reference, const FPCGUtilsDynMeshMirrorOperation& Operation)
	{
		UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator = NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>();
		Decorator->ChildBuilder = Child;
		Decorator->ReferenceBuilder = Reference;
		Decorator->Operation = MakeShared<FPCGUtilsDynMeshMirrorOperation>(Operation);
		Decorator->ProcessLabel = TEXT("DynMeshMirror");
		Decorator->AddDataDependency(Child);
		if (Reference)
		{
			Decorator->AddDataDependency(Reference);
		}
		return Decorator;
	}

	/** Worst distance between same-ID vertices; a negative value when the counts differ. */
	double WorstVertexDistance(const FDynamicMesh3& A, const FDynamicMesh3& B)
	{
		if (A.VertexCount() != B.VertexCount() || A.TriangleCount() != B.TriangleCount())
		{
			return -1.0;
		}
		double Worst = 0.0;
		for (const int32 VertexID : A.VertexIndicesItr())
		{
			Worst = FMath::Max(Worst, B.IsVertex(VertexID) ? FVector3d::Distance(A.GetVertex(VertexID), B.GetVertex(VertexID)) : 1e9);
		}
		return Worst;
	}

	TArray<FPCGTaggedData> RunNode(UPCGDynMeshMirrorSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Pins)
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
		for (int32 Attempt = 0; Attempt < 10; ++Attempt)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	const UPCGData* OutputOn(const TArray<FPCGTaggedData>& Outputs, FName Pin)
	{
		const FPCGTaggedData* Found = Outputs.FindByPredicate([Pin](const FPCGTaggedData& Data) { return Data.Pin == Pin; });
		return Found ? Found->Data.Get() : nullptr;
	}

	UPCGDynMeshMirrorSettings* MakeObjectNode(EPCGUtilsDynMeshProjectAlignAxis Axis, EPCGUtilsJustifyFrom Anchor, bool bKeepNormalSide)
	{
		UPCGDynMeshMirrorSettings* Settings = NewObject<UPCGDynMeshMirrorSettings>();
		Settings->PlanePlacement = EPCGUtilsPlaneTransformMode::BoundsRelative;
		Settings->BoundsReference = EPCGUtilsDynMeshMirrorBoundsReference::MirrorObject;
		Settings->Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
		Settings->PlaneAxis = Axis;
		Settings->PlaneAnchor = Anchor;
		Settings->Options.bApplyPlaneCut = true;
		Settings->Options.bWeldAlongPlane = true;
		Settings->Options.bFlipCutSide = bKeepNormalSide;
		return Settings;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectMeshTest, "PCGUtils.DynMesh.Mirror.ObjectMeshAnchorsAndMovingReference",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectMeshTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	// Target: X 30..50. Reference: X -10..10 (then moved +5). Axis X, keep the target's (+X) side.
	struct FCase { const TCHAR* Name; EPCGUtilsJustifyFrom Anchor; double ReferenceShift; double ExpectedMinX; };
	const FCase Cases[] = {
		{TEXT("Min (plane X -10)"), EPCGUtilsJustifyFrom::Min, 0.0, -70.0},
		{TEXT("Center (plane X 0)"), EPCGUtilsJustifyFrom::Center, 0.0, -50.0},
		{TEXT("Max (plane X 10)"), EPCGUtilsJustifyFrom::Max, 0.0, -30.0},
		{TEXT("Min, reference moved +5 (plane X -5): same settings, moved result"), EPCGUtilsJustifyFrom::Min, 5.0, -60.0},
	};
	for (const FCase& Case : Cases)
	{
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, Case.Anchor, true);
		SetMeshReference(Operation, MakeBoxAt(FVector(Case.ReferenceShift, 0, 0)));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector(40, 0, 0)));
		const FBox B = MeshBounds(*Mesh);
		TestEqual(*FString::Printf(TEXT("%s: min X"), Case.Name), B.Min.X, Case.ExpectedMinX, 1e-3);
		TestEqual(*FString::Printf(TEXT("%s: max X (the target kept)"), Case.Name), B.Max.X, 50.0, 1e-3);
		TestEqual(*FString::Printf(TEXT("%s: two boxes"), Case.Name), Mesh->TriangleCount(), 24);
	}

	// Through the node: the Mirror Object pin is read while the node runs.
	// The plane (X 100) is beyond the target, so keep the side away from its +X normal.
	UPCGDynMeshMirrorSettings* Settings = MakeObjectNode(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Center, false);
	UPCGDynamicMeshData* Target = MakeBoxAt(FVector(40, 0, 0));
	const TArray<FPCGTaggedData> Outputs = RunNode(Settings, {{PCGUtilsDynMeshProcessConstants::InputPin, Target},
		{PCGDynMeshMirrorConstants::MirrorObjectPin, MakeBoxAt(FVector(100, 0, 0))}});
	const UPCGDynamicMeshData* Out = Cast<UPCGDynamicMeshData>(OutputOn(Outputs, PCGUtilsDynMeshProcessConstants::OutputPin));
	if (TestNotNull(TEXT("Node output"), Out))
	{
		const FBox B = MeshBounds(*Out->GetDynamicMesh()->GetMeshPtr());
		TestEqual(TEXT("Node: target X 30..50 kept, reflected about the reference centre X 100 to 150..170 (max X)"), B.Max.X, 170.0, 1e-3);
		TestEqual(TEXT("Node: min X"), B.Min.X, 30.0, 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectPointTest, "PCGUtils.DynMesh.Mirror.ObjectPointRotatedAndZeroSize",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectPointTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	{
		// A point at (100, 0, 0) turned 90 degrees about Z: its X axis is world +Y. Bounds -10..10, so X Min is the plane
		// Y = -10 through it. Target: X 90..110, Y 20..40. Reflected to Y -60..-40.
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Min, true);
		SetPointReference(Operation, FTransform(FRotator(0.0, 90.0, 0.0), FVector(100, 0, 0)), FBox(FVector(-10.0), FVector(10.0)));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector(100, 30, 0)));
		const FBox B = MeshBounds(*Mesh);
		TestEqual(TEXT("Rotated point: reflected across Y -10 (min Y)"), B.Min.Y, -60.0, 1e-3);
		TestEqual(TEXT("Rotated point: max Y kept"), B.Max.Y, 40.0, 1e-3);
		TestEqual(TEXT("Rotated point: X untouched"), B.GetSize().X, 20.0, 1e-3);
	}
	{
		// A turned point with a box that is not centred: local X Max (30) lies along world Y, so the plane is Y 30 with
		// normal -Y (Plane Axis -X). Flip Cut Side on keeps the normal's side, where the target (Y -10..10) is.
		FPCGUtilsDynMeshMirrorOperation Keep = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::NegativeX, EPCGUtilsJustifyFrom::Max, true);
		SetPointReference(Keep, FTransform(FRotator(0.0, 90.0, 0.0), FVector::ZeroVector), FBox(FVector(-10, -10, -10), FVector(30, 10, 10)));
		const FDynamicMesh3* Kept = Run(Keep, MakeBoxAt(FVector(0, 0, 0)));
		const FBox K = MeshBounds(*Kept);
		TestEqual(TEXT("Turned point, box offset: reflected across Y 30 (max Y 70)"), K.Max.Y, 70.0, 1e-3);
		TestEqual(TEXT("Turned point, box offset: min Y kept"), K.Min.Y, -10.0, 1e-3);
	}
	{
		// A zero-size point is a plane through its position with its axes, like a Blender empty: every anchor agrees.
		for (const EPCGUtilsJustifyFrom Anchor : {EPCGUtilsJustifyFrom::Min, EPCGUtilsJustifyFrom::Center, EPCGUtilsJustifyFrom::Max, EPCGUtilsJustifyFrom::Pivot})
		{
			FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, Anchor, false);
			SetPointReference(Operation, FTransform(FVector(0, 0, 50)), FBox(FVector::ZeroVector, FVector::ZeroVector));
			const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector::ZeroVector));
			const FBox B = MeshBounds(*Mesh);
			TestEqual(*FString::Printf(TEXT("Zero-size point, anchor %d: reflected across Z 50 (max Z 100)"), static_cast<int32>(Anchor)), B.Max.Z, 100.0, 1e-3);
			TestEqual(*FString::Printf(TEXT("Zero-size point, anchor %d: min Z kept"), static_cast<int32>(Anchor)), B.Min.Z, 0.0, 1e-3);
		}
	}
	{
		// A point scaled flat on its plane axis (scale Z 0) is still a plane through its position along that axis.
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Center, false);
		SetPointReference(Operation, FTransform(FQuat::Identity, FVector(0, 0, 50), FVector(1, 1, 0)), FBox(FVector(-1.0), FVector(1.0)));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector::ZeroVector));
		TestEqual(TEXT("Flat (zero Z scale) point: reflected across Z 50 (max Z 100)"), MeshBounds(*Mesh).Max.Z, 100.0, 1e-3);
	}
	{
		// A negative scale on the plane axis flips the normal, so Flip Cut Side keeps the other side.
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Center, true);
		SetPointReference(Operation, FTransform(FQuat::Identity, FVector(0, 0, 50), FVector(1, 1, -1)), FBox(FVector(-1.0), FVector(1.0)));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector::ZeroVector));
		TestEqual(TEXT("Negative Z scale point: normal -Z, the box below is kept and reflected (max Z 100)"), MeshBounds(*Mesh).Max.Z, 100.0, 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectBuilderTest, "PCGUtils.DynMesh.Mirror.ObjectBuilderDeferredMatchesExplicit",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	// Head: a 40 cube centred in the seed. Ear: a 10 cube at the seed's +X face (X 40..50). Mirror the ear about the
	// head's centre on X: the ear lands at X -50..-40.
	UPCGPrimitiveBuilderFactoryData* Head = MakeBoxBuilder(40.0, EPCGUtilsJustifyFrom::Center);
	UPCGPrimitiveBuilderFactoryData* Ear = MakeBoxBuilder(10.0, EPCGUtilsJustifyFrom::Max);

	// The node stays deferred: it emits a decorator carrying the head as its reference, and no mesh.
	UPCGDynMeshMirrorSettings* Settings = MakeObjectNode(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Center, true);
	Settings->Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	const TArray<FPCGTaggedData> Outputs = RunNode(Settings, {{PCGUtilsDynMeshProcessConstants::InputPin, Ear},
		{PCGDynMeshMirrorConstants::MirrorObjectPin, Head}});
	const UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator =
		Cast<UPCGUtilsDynMeshProcessBuilderFactoryData>(OutputOn(Outputs, PCGUtilsDynMeshProcessConstants::OutputPin));
	if (!TestNotNull(TEXT("The node emits a Builder, not a mesh"), Decorator)) { return false; }
	TestTrue(TEXT("... whose reference is the head Builder"), Decorator->ReferenceBuilder == Head);
	TestTrue(TEXT("... and whose child is the ear Builder"), Decorator->ChildBuilder == Ear);

	FPCGUtilsDynMeshBuildResult Result;
	const UPCGDynamicMeshData* Mirrored = Realize(Decorator, Result);
	if (!TestNotNull(TEXT("Realised"), Mirrored)) { return false; }
	const FBox B = MeshBounds(*Mirrored->GetDynamicMesh()->GetMeshPtr());
	TestEqual(TEXT("Ear mirrored about the head's centre (min X)"), B.Min.X, -50.0, 1e-3);
	TestEqual(TEXT("Ear kept (max X)"), B.Max.X, 50.0, 1e-3);

	// The equivalent explicit plane (X 0, normal +X) gives the same mesh, vertex for vertex.
	FPCGUtilsDynMeshMirrorOperation Explicit;
	Explicit.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
	Explicit.MirrorPlane = FTransform(FRotationMatrix::MakeFromZ(FVector::XAxisVector).ToQuat(), FVector::ZeroVector);
	Explicit.Options = Settings->Options;
	FPCGUtilsDynMeshBuildResult ExplicitResult;
	const UPCGDynamicMeshData* ExplicitMesh = Realize(MakeDecorator(Ear, nullptr, Explicit), ExplicitResult);
	if (TestNotNull(TEXT("Explicit realised"), ExplicitMesh))
	{
		const double Worst = WorstVertexDistance(*Mirrored->GetDynamicMesh()->GetMeshPtr(), *ExplicitMesh->GetDynamicMesh()->GetMeshPtr());
		TestTrue(*FString::Printf(TEXT("Matches the explicit plane (worst vertex distance %g)"), Worst), Worst >= 0.0 && Worst < 1e-4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectRotatedBuilderTest, "PCGUtils.DynMesh.Mirror.ObjectRotatedBuilderUsesItsOwnAxes",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectRotatedBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	// Head: a 40 cube turned 45 degrees about Z by its Local Transform. In Builder Local the plane is the head's own
	// local X Max face: normal (1, 1, 0) / sqrt 2, 20 from its centre. A world-axis box would put it at X 28.28 instead.
	UPCGPrimitiveBuilderFactoryData* Head = MakeBoxBuilder(40.0, EPCGUtilsJustifyFrom::Center, FTransform(FRotator(0.0, 45.0, 0.0)));
	UPCGPrimitiveBuilderFactoryData* Ear = MakeBoxBuilder(10.0, EPCGUtilsJustifyFrom::Max);

	FPCGUtilsDynMeshBuildResult HeadResult;
	const UPCGDynamicMeshData* HeadMesh = Realize(Head, HeadResult);
	if (!TestNotNull(TEXT("Head realised"), HeadMesh)) { return false; }
	TestTrue(TEXT("The head's Builder frame carries its turn"), HeadResult.bHasBuilderFrame
		&& HeadResult.BuilderFrame.GetUnitAxis(EAxis::X).Equals(FVector(UE_INV_SQRT_2, UE_INV_SQRT_2, 0.0), 1e-4));
	const FVector HeadCentre(HeadMesh->GetDynamicMesh()->GetMeshPtr()->GetBounds().Center());

	FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Max, true);
	Operation.Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	Operation.ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Builder;
	FPCGUtilsDynMeshBuildResult Result;
	const UPCGDynamicMeshData* Mirrored = Realize(MakeDecorator(Ear, Head, Operation), Result);
	if (!TestNotNull(TEXT("Realised"), Mirrored)) { return false; }

	const FVector Normal(UE_INV_SQRT_2, UE_INV_SQRT_2, 0.0);
	FPCGUtilsDynMeshMirrorOperation Explicit;
	Explicit.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
	Explicit.MirrorPlane = FTransform(FRotationMatrix::MakeFromZ(Normal).ToQuat(), HeadCentre + Normal * 20.0);
	Explicit.Options = Operation.Options;
	FPCGUtilsDynMeshBuildResult ExplicitResult;
	const UPCGDynamicMeshData* ExplicitMesh = Realize(MakeDecorator(Ear, nullptr, Explicit), ExplicitResult);
	if (TestNotNull(TEXT("Explicit realised"), ExplicitMesh))
	{
		const double Worst = WorstVertexDistance(*Mirrored->GetDynamicMesh()->GetMeshPtr(), *ExplicitMesh->GetDynamicMesh()->GetMeshPtr());
		TestTrue(*FString::Printf(TEXT("Mirrored about the head's own turned X Max face (worst vertex distance %g)"), Worst), Worst >= 0.0 && Worst < 1e-3);
	}

	// Actor Local measures the realised head along the actor axes instead: the world box's X Max, 20 sqrt 2 out.
	Operation.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
	FPCGUtilsDynMeshBuildResult WorldResult;
	const UPCGDynamicMeshData* WorldMirrored = Realize(MakeDecorator(Ear, Head, Operation), WorldResult);
	if (TestNotNull(TEXT("Actor Local realised"), WorldMirrored))
	{
		// Ear X 40..50 reflected across X = 28.28 lands at X 6.57..16.57.
		TestEqual(TEXT("Actor Local: the head's world-axis X Max (min X of the result)"),
			MeshBounds(*WorldMirrored->GetDynamicMesh()->GetMeshPtr()).Min.X, 2.0 * 20.0 * UE_SQRT_2 - 50.0 + 2.0 * HeadCentre.X, 1e-3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectCrcTest, "PCGUtils.DynMesh.Mirror.ObjectBuilderReferenceInCrc",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectCrcTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	UPCGPrimitiveBuilderFactoryData* Ear = MakeBoxBuilder(10.0, EPCGUtilsJustifyFrom::Max);
	UPCGPrimitiveBuilderFactoryData* HeadA = MakeBoxBuilder(40.0, EPCGUtilsJustifyFrom::Center);
	UPCGPrimitiveBuilderFactoryData* HeadB = MakeBoxBuilder(30.0, EPCGUtilsJustifyFrom::Center);
	FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Min, true);
	Operation.ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Builder;

	const uint32 WithA = MakeDecorator(Ear, HeadA, Operation)->GetOrComputeCrc(true).GetValue();
	TestEqual(TEXT("Same child and reference: same CRC"), MakeDecorator(Ear, HeadA, Operation)->GetOrComputeCrc(true).GetValue(), WithA);
	TestNotEqual(TEXT("Another reference: another CRC"), MakeDecorator(Ear, HeadB, Operation)->GetOrComputeCrc(true).GetValue(), WithA);
	TestNotEqual(TEXT("No reference: another CRC"), MakeDecorator(Ear, nullptr, Operation)->GetOrComputeCrc(true).GetValue(), WithA);
	TestNotEqual(TEXT("Child and reference swapped: another CRC"), MakeDecorator(HeadA, Ear, Operation)->GetOrComputeCrc(true).GetValue(), WithA);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectClosedTest, "PCGUtils.DynMesh.Mirror.CutAndWeldIsClosedForSelfAndObject",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectClosedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	auto Check = [this](const TCHAR* Name, const FDynamicMesh3& Mesh, const FBox& Expected)
	{
		TestEqual(*FString::Printf(TEXT("%s: no open edges after cut and weld"), Name), OpenEdges(Mesh), 0);
		TestEqual(*FString::Printf(TEXT("%s: no duplicate seam vertices"), Name), CoincidentPairs(Mesh), 0);
		TestTrue(*FString::Printf(TEXT("%s: not empty"), Name), Mesh.TriangleCount() > 0);
		TestEqual(*FString::Printf(TEXT("%s: bounds min"), Name), MeshBounds(Mesh).Min, Expected.Min, 1e-3);
		TestEqual(*FString::Printf(TEXT("%s: bounds max"), Name), MeshBounds(Mesh).Max, Expected.Max, 1e-3);
	};
	{
		// Self: a coin-like half disc (a 24-sided cylinder, Z 0..5) mirrored across its own bottom.
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 50.0f, 5.0f, 24, 0, true, EGeometryScriptPrimitiveOriginMode::Base);
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::Z, EPCGUtilsJustifyFrom::Min, true);
		Operation.BoundsReference = EPCGUtilsDynMeshMirrorBoundsReference::Self;
		const FDynamicMesh3* Mesh = Run(Operation, Data);
		const FBox Bounds = MeshBounds(*Mesh);
		Check(TEXT("Self, cylinder across its bottom"), *Mesh, FBox(FVector(Bounds.Min.X, Bounds.Min.Y, -5.0), FVector(Bounds.Max.X, Bounds.Max.Y, 5.0)));
	}
	{
		// Object: a box X 0..20 whose -X face lies on the reference box's X Max (X 0).
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Max, true);
		SetMeshReference(Operation, MakeBoxAt(FVector(-10, 0, 0)));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector(10, 0, 0)));
		Check(TEXT("Object mesh, box touching the plane"), *Mesh, FBox(FVector(-20, -10, 0), FVector(20, 10, 20)));
		TestEqual(TEXT("Object mesh: one welded box (2 x 12 triangles minus the 2 faces on the plane)"), Mesh->TriangleCount(), 20);
	}
	{
		// Object point: the same through a zero-size point on X 0.
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Center, true);
		SetPointReference(Operation, FTransform::Identity, FBox(FVector::ZeroVector, FVector::ZeroVector));
		const FDynamicMesh3* Mesh = Run(Operation, MakeBoxAt(FVector(10, 0, 0)));
		Check(TEXT("Object point, box touching the plane"), *Mesh, FBox(FVector(-20, -10, 0), FVector(20, 10, 20)));
	}
	{
		// Object Builder: the head fills the seed (X -50..50); the ear (X 40..50) touches its X Max from inside and is
		// mirrored out across it, keeping the ear's side (Flip Cut Side off: the side away from the +X normal).
		UPCGPrimitiveBuilderFactoryData* Head = MakeBoxBuilder(100.0, EPCGUtilsJustifyFrom::Center);
		UPCGPrimitiveBuilderFactoryData* Ear = MakeBoxBuilder(10.0, EPCGUtilsJustifyFrom::Max);
		FPCGUtilsDynMeshMirrorOperation Operation = MakeObjectMirror(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Max, false);
		Operation.Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
		Operation.ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Builder;
		FPCGUtilsDynMeshBuildResult Result;
		const UPCGDynamicMeshData* Mirrored = Realize(MakeDecorator(Ear, Head, Operation), Result);
		if (TestNotNull(TEXT("Builder realised"), Mirrored))
		{
			Check(TEXT("Object Builder, ear on the head's face"), *Mirrored->GetDynamicMesh()->GetMeshPtr(), FBox(FVector(40, -5, -5), FVector(60, 5, 5)));
			TestEqual(TEXT("Object Builder: one welded box (2 x 12 triangles minus the 2 faces on the plane)"), Mirrored->GetDynamicMesh()->GetMeshPtr()->TriangleCount(), 20);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectValidationTest, "PCGUtils.DynMesh.Mirror.ObjectValidation",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectValidationTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	const FName In = PCGUtilsDynMeshProcessConstants::InputPin;
	const FName Ref = PCGDynMeshMirrorConstants::MirrorObjectPin;
	auto ExpectPassThrough = [this, In](const TCHAR* Name, const FString& Error, const TArray<TPair<FName, const UPCGData*>>& Pins)
	{
		AddExpectedError(Error, EAutomationExpectedErrorFlags::Contains, 1, false);
		UPCGDynMeshMirrorSettings* Settings = MakeObjectNode(EPCGUtilsDynMeshProjectAlignAxis::X, EPCGUtilsJustifyFrom::Center, true);
		const TArray<FPCGTaggedData> Outputs = RunNode(Settings, Pins);
		const UPCGData* Input = Pins[0].Value;
		TestTrue(*FString::Printf(TEXT("%s: the input is passed on unchanged (the same data)"), Name),
			OutputOn(Outputs, PCGUtilsDynMeshProcessConstants::OutputPin) == Input);
	};
	UPCGDynamicMeshData* Target = MakeBoxAt(FVector(40, 0, 0));
	ExpectPassThrough(TEXT("Nothing connected"),
		TEXT("DynMesh | Mirror: Bounds Reference is Mirror Object, but nothing is connected to the Mirror Object pin."), {{In, Target}});
	ExpectPassThrough(TEXT("Two data"),
		TEXT("DynMesh | Mirror: the Mirror Object pin has 2 data; it takes exactly 1."), {{In, Target}, {Ref, MakeBoxAt(FVector::ZeroVector)}, {Ref, MakeBoxAt(FVector::ZeroVector)}});
	ExpectPassThrough(TEXT("Three points"),
		TEXT("DynMesh | Mirror: the Mirror Object pin's point data has 3 points; it takes exactly 1."),
		{{In, Target}, {Ref, MakePoint(FTransform::Identity, FBox(FVector(-1.0), FVector(1.0)), 3)}});
	ExpectPassThrough(TEXT("Empty point data"),
		TEXT("DynMesh | Mirror: the Mirror Object pin's point data has 0 points; it takes exactly 1."),
		{{In, Target}, {Ref, MakePoint(FTransform::Identity, FBox(FVector(-1.0), FVector(1.0)), 0)}});
	{
		UPCGDynamicMeshSelectionData* Selection = NewObject<UPCGDynamicMeshSelectionData>();
		ExpectPassThrough(TEXT("Wrong type"),
			TEXT("DynMesh | Mirror: the Mirror Object pin has PCGDynamicMeshSelectionData; it takes a DynMesh, a point data or a Builder."),
			{{In, Target}, {Ref, Selection}});
	}
	UPCGPrimitiveBuilderFactoryData* Ear = MakeBoxBuilder(10.0, EPCGUtilsJustifyFrom::Max);
	ExpectPassThrough(TEXT("Builder input, DynMesh reference"),
		TEXT("DynMesh | Mirror: input 0 is a Builder, so the Mirror Object pin must hold a Builder; it has PCGDynamicMeshData."),
		{{In, Ear}, {Ref, MakeBoxAt(FVector::ZeroVector)}});
	// The graph hands point inputs to this element as PCGPointData (it does not opt into base point data).
	ExpectPassThrough(TEXT("Builder input, point reference"),
		TEXT("DynMesh | Mirror: input 0 is a Builder, so the Mirror Object pin must hold a Builder; it has PCGPointData."),
		{{In, Ear}, {Ref, MakePoint(FTransform::Identity, FBox(FVector(-1.0), FVector(1.0)))}});
	ExpectPassThrough(TEXT("DynMesh input, Builder reference"),
		TEXT("DynMesh | Mirror: input 0 is PCGDynamicMeshData, not a Builder, but the Mirror Object pin has a Builder (PCGPrimitiveBuilderFactoryData)"),
		{{In, Target}, {Ref, MakeBoxBuilder(40.0, EPCGUtilsJustifyFrom::Center)}});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorObjectDefaultsTest, "PCGUtils.DynMesh.Mirror.ObjectDefaultsLeaveBehaviourUnchanged",
	PCGUtilsDynMeshMirrorObjectTests::Flags)
bool FPCGDynMeshMirrorObjectDefaultsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshMirrorObjectTests;
	UPCGDynMeshMirrorSettings* Defaults = NewObject<UPCGDynMeshMirrorSettings>();
	TestEqual(TEXT("Default Bounds Reference is Self"), Defaults->BoundsReference, EPCGUtilsDynMeshMirrorBoundsReference::Self);
	TestFalse(TEXT("Default settings do not use the Mirror Object pin"), Defaults->UsesMirrorObject());
	TestEqual(TEXT("Default placement is still Explicit"), Defaults->PlanePlacement, EPCGUtilsPlaneTransformMode::Explicit);

	// Something wired to Mirror Object changes nothing unless Bounds Reference selects it: Explicit and Bounds / Self.
	for (const EPCGUtilsPlaneTransformMode Placement : {EPCGUtilsPlaneTransformMode::Explicit, EPCGUtilsPlaneTransformMode::BoundsRelative})
	{
		UPCGDynMeshMirrorSettings* Settings = NewObject<UPCGDynMeshMirrorSettings>();
		Settings->PlanePlacement = Placement;
		Settings->Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
		Settings->Options.bFlipCutSide = true;
		const UPCGDynamicMeshData* Without = Cast<UPCGDynamicMeshData>(OutputOn(RunNode(Settings,
			{{PCGUtilsDynMeshProcessConstants::InputPin, MakeBoxAt(FVector(40, 0, 5))}}), PCGUtilsDynMeshProcessConstants::OutputPin));
		const UPCGDynamicMeshData* With = Cast<UPCGDynamicMeshData>(OutputOn(RunNode(Settings,
			{{PCGUtilsDynMeshProcessConstants::InputPin, MakeBoxAt(FVector(40, 0, 5))},
			 {PCGDynMeshMirrorConstants::MirrorObjectPin, MakeBoxAt(FVector(-300, 0, 0))}}), PCGUtilsDynMeshProcessConstants::OutputPin));
		if (!TestNotNull(TEXT("Output without a Mirror Object"), Without) || !TestNotNull(TEXT("Output with one"), With)) { continue; }
		const double Worst = WorstVertexDistance(*Without->GetDynamicMesh()->GetMeshPtr(), *With->GetDynamicMesh()->GetMeshPtr());
		TestTrue(*FString::Printf(TEXT("Placement %d: identical with and without a stray Mirror Object (worst %g)"), static_cast<int32>(Placement), Worst), Worst == 0.0);
	}
	return true;
}

#endif
