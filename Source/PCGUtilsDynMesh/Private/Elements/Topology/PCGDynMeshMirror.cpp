// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshMirror.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "Misc/AutomationTest.h"
#endif

#define LOCTEXT_NAMESPACE "PCGDynMeshMirror"

namespace
{
	FTransform ResolveMirrorSpaceFrame(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		EPCGUtilsDynMeshTransformSpace Space)
	{
		switch (Space)
		{
		case EPCGUtilsDynMeshTransformSpace::World:
			return PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
				Invocation.Context, Invocation.MeshData, true).Inverse();

		case EPCGUtilsDynMeshTransformSpace::BuilderLocal:
			if (Invocation.bHasBuilderFrame)
			{
				return Invocation.BuilderFrame;
			}
			[[fallthrough]];

		case EPCGUtilsDynMeshTransformSpace::DynMeshLocal:
		{
			const UDynamicMesh* MeshObject = Invocation.MeshData ? Invocation.MeshData->GetDynamicMesh() : nullptr;
			const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
			return Mesh && Mesh->VertexCount() > 0
				? FTransform(FVector(Mesh->GetBounds().Center()))
				: FTransform::Identity;
		}

		case EPCGUtilsDynMeshTransformSpace::ActorLocal:
		default:
			return FTransform::Identity;
		}
	}

	/** Bounds of Mesh's vertices carried into Space coordinates (SpaceFrame maps Space to mesh coordinates). */
	FBox MirrorBoundsInSpace(const UDynamicMesh* MeshObject, const FTransform& SpaceFrame)
	{
		FBox Bounds(ForceInit);
		const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
		if (!Mesh)
		{
			return Bounds;
		}
		const bool bIdentity = SpaceFrame.Equals(FTransform::Identity, 0.0);
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			const FVector Position(Mesh->GetVertex(VertexID));
			Bounds += bIdentity ? Position : SpaceFrame.InverseTransformPosition(Position);
		}
		return Bounds;
	}

	/** Bounds of world-or-mesh positions carried into a frame's coordinates (Frame maps frame to mesh coordinates). */
	FBox MirrorBoundsOfPositions(const TArray<FVector>& Positions, const FTransform& Frame)
	{
		FBox Bounds(ForceInit);
		for (const FVector& Position : Positions)
		{
			Bounds += Frame.InverseTransformPosition(Position);
		}
		return Bounds;
	}

	TArray<FVector> MirrorMeshPositions(const UPCGDynamicMeshData* Data)
	{
		TArray<FVector> Positions;
		const UE::Geometry::FDynamicMesh3* Mesh = Data && Data->GetDynamicMesh() ? Data->GetDynamicMesh()->GetMeshPtr() : nullptr;
		if (Mesh)
		{
			Positions.Reserve(Mesh->VertexCount());
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				Positions.Add(FVector(Mesh->GetVertex(VertexID)));
			}
		}
		return Positions;
	}

	/**
	 * A Bounds plane (its normal is a frame axis, +-X/Y/Z) carried out of the frame. By inverse transpose an axis normal
	 * stays that axis, rotated, with its sign flipped by a negative scale on it; a zero scale (a flat frame) still
	 * leaves the axis as the plane's normal, which is the limit of the squashed box, so no case is degenerate.
	 */
	FTransform MirrorPlaneOutOfFrame(const FTransform& Frame, const FTransform& PlaneInFrame)
	{
		const FVector Origin = Frame.TransformPosition(PlaneInFrame.GetLocation());
		const FVector Scale = Frame.GetScale3D();
		const FVector Signs(Scale.X < 0.0 ? -1.0 : 1.0, Scale.Y < 0.0 ? -1.0 : 1.0, Scale.Z < 0.0 ? -1.0 : 1.0);
		const FVector Normal = Frame.GetRotation().RotateVector(PlaneInFrame.GetUnitAxis(EAxis::Z) * Signs).GetSafeNormal();
		return FTransform(FRotationMatrix::MakeFromZ(Normal).ToQuat(), Origin);
	}

	FText MirrorDataClassName(const UPCGData* Data)
	{
		return Data ? FText::FromString(Data->GetClass()->GetName()) : LOCTEXT("NullData", "null data");
	}
}

FTransform FPCGUtilsDynMeshMirrorOperation::ComputeBoundsPlane(const FBox& SpaceBounds) const
{
	int32 Axis = 2;
	double Sign = 1.0;
	switch (PlaneAxis)
	{
	case EPCGUtilsDynMeshProjectAlignAxis::X: Axis = 0; break;
	case EPCGUtilsDynMeshProjectAlignAxis::Y: Axis = 1; break;
	case EPCGUtilsDynMeshProjectAlignAxis::NegativeX: Axis = 0; Sign = -1.0; break;
	case EPCGUtilsDynMeshProjectAlignAxis::NegativeY: Axis = 1; Sign = -1.0; break;
	case EPCGUtilsDynMeshProjectAlignAxis::NegativeZ: Axis = 2; Sign = -1.0; break;
	default: break;
	}
	FVector Normal = FVector::ZeroVector;
	Normal[Axis] = Sign;

	FVector Origin = FVector::ZeroVector;
	if (SpaceBounds.IsValid)
	{
		Origin = SpaceBounds.GetCenter();
		const double Min = SpaceBounds.Min[Axis];
		const double Max = SpaceBounds.Max[Axis];
		switch (PlaneAnchor)
		{
		case EPCGUtilsJustifyFrom::Min: Origin[Axis] = Min; break;
		case EPCGUtilsJustifyFrom::Max: Origin[Axis] = Max; break;
		case EPCGUtilsJustifyFrom::Pivot: Origin[Axis] = 0.0; break;
		case EPCGUtilsJustifyFrom::Custom: Origin[Axis] = FMath::Lerp(Min, Max, PlaneAnchorValue); break;
		default: Origin[Axis] = 0.5 * (Min + Max); break;
		}
	}
	Origin += Normal * PlaneOffset;
	return FTransform(FRotationMatrix::MakeFromZ(Normal).ToQuat(), Origin);
}

#if WITH_EDITOR
FText UPCGDynMeshMirrorSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Mirror");
}

FText UPCGDynMeshMirrorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Mirrors a DynMesh across a plane, with optional cutting and seam welding. The plane may use actor, world, "
		"DynMesh-local, or Builder-local coordinates, typed as a transform or placed from bounds (Bounds Relative: an "
		"axis, a Min/Center/Max/Pivot/Custom anchor and an offset), so it follows the geometry as it changes size. The "
		"bounds are the mesh's own, or, with Bounds Reference Mirror Object, those of the one DynMesh, point or Builder on "
		"the Mirror Object pin (Blender's Mirror Object: mirror this part about that part). Selection inputs mirror only "
		"the selected triangle region; Builder inputs defer the operation until realization.");
}
#endif

bool UPCGDynMeshMirrorSettings::UsesMirrorObject() const
{
	return PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative
		&& BoundsReference == EPCGUtilsDynMeshMirrorBoundsReference::MirrorObject;
}

TArray<FPCGPinProperties> UPCGDynMeshMirrorSettings::InputPinProperties() const
{
	// Main input and Selector stay where they were; the optional reference is appended (pins match by label).
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	FPCGDataTypeIdentifier ReferenceTypes(EPCGDataType::DynamicMesh);
	ReferenceTypes |= FPCGDataTypeIdentifier(EPCGDataType::Point);
	ReferenceTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	Pins.Emplace(PCGDynMeshMirrorConstants::MirrorObjectPin, ReferenceTypes, /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false,
		LOCTEXT("MirrorObjectTooltip",
			"Used when Plane Placement is Bounds Relative and Bounds Reference is Mirror Object: one DynMesh or one single-point "
			"point data for DynMesh inputs, one Builder for Builder inputs. The plane is placed on its bounds instead of the mesh's."));
	return Pins;
}

bool UPCGDynMeshMirrorSettings::IsPinUsedByNodeExecution(const UPCGPin* InPin) const
{
	if (InPin && InPin->Properties.Label == PCGDynMeshMirrorConstants::MirrorObjectPin)
	{
		return UsesMirrorObject();
	}
	return Super::IsPinUsedByNodeExecution(InPin);
}

bool UPCGDynMeshMirrorSettings::ValidateMirrorObject(FPCGContext* InContext, FText& OutError) const
{
	if (!UsesMirrorObject())
	{
		return true;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
	if (References.IsEmpty())
	{
		OutError = LOCTEXT("NoMirrorObject",
			"DynMesh | Mirror: Bounds Reference is Mirror Object, but nothing is connected to the Mirror Object pin. The input was left unchanged.");
		return false;
	}
	if (References.Num() != 1)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectCount",
			"DynMesh | Mirror: the Mirror Object pin has {0} data; it takes exactly 1. The input was left unchanged."),
			FText::AsNumber(References.Num()));
		return false;
	}
	const UPCGData* Reference = References[0].Data;
	const bool bBuilderReference = Reference && Reference->IsA<UPCGUtilsDynMeshBuilderFactoryData>();
	const UPCGBasePointData* PointReference = Cast<UPCGBasePointData>(Reference);
	const bool bMeshReference = Reference && Reference->IsA<UPCGDynamicMeshData>();
	if (!bBuilderReference && !PointReference && !bMeshReference)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectType",
			"DynMesh | Mirror: the Mirror Object pin has {0}; it takes a DynMesh, a point data or a Builder. The input was left unchanged."),
			MirrorDataClassName(Reference));
		return false;
	}
	if (PointReference && PointReference->GetNumPoints() != 1)
	{
		OutError = FText::Format(LOCTEXT("MirrorObjectPointCount",
			"DynMesh | Mirror: the Mirror Object pin's point data has {0} points; it takes exactly 1. The input was left unchanged."),
			FText::AsNumber(PointReference->GetNumPoints()));
		return false;
	}
	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(GetMainInputPinLabel());
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const bool bBuilderInput = Inputs[Index].Data && Inputs[Index].Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>();
		if (bBuilderInput && !bBuilderReference)
		{
			OutError = FText::Format(LOCTEXT("BuilderNeedsBuilderReference",
				"DynMesh | Mirror: input {0} is a Builder, so the Mirror Object pin must hold a Builder; it has {1}. The input was left unchanged."),
				FText::AsNumber(Index), MirrorDataClassName(Reference));
			return false;
		}
		if (!bBuilderInput && bBuilderReference)
		{
			OutError = FText::Format(LOCTEXT("ConcreteNeedsConcreteReference",
				"DynMesh | Mirror: input {0} is {1}, not a Builder, but the Mirror Object pin has a Builder ({2}), which has no geometry until DynMesh | Realize Builders. Use a DynMesh or a point. The input was left unchanged."),
				FText::AsNumber(Index), MirrorDataClassName(Inputs[Index].Data), MirrorDataClassName(Reference));
			return false;
		}
	}
	return true;
}

const UPCGUtilsDynMeshBuilderFactoryData* UPCGDynMeshMirrorSettings::GetDeferredReferenceBuilder(FPCGContext* InContext) const
{
	if (!InContext || !UsesMirrorObject())
	{
		return nullptr;
	}
	const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
	return References.Num() == 1 ? Cast<UPCGUtilsDynMeshBuilderFactoryData>(References[0].Data) : nullptr;
}

bool FPCGDynMeshMirrorElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGDynMeshMirrorSettings* Settings = Context->GetInputSettings<UPCGDynMeshMirrorSettings>();
	check(Settings);
	FText Error;
	if (!Settings->ValidateMirrorObject(Context, Error))
	{
		PCGLog::LogErrorOnGraph(Error, Context);
		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::InputPin))
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
			Output.Pin = PCGUtilsDynMeshProcessConstants::OutputPin;
		}
		return true;
	}
	return FPCGUtilsDynMeshProcessBaseElement::ExecuteInternal(Context);
}

bool UPCGDynMeshMirrorSettings::GetRequiredSelectionDomain(
	UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshMirrorSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshMirrorOperation> Operation = MakeShared<FPCGUtilsDynMeshMirrorOperation>();
	Operation->PlanePlacement = PlanePlacement;
	Operation->MirrorPlane = MirrorPlane;
	Operation->Space = Space;
	Operation->PlaneAxis = PlaneAxis;
	Operation->PlaneAnchor = PlaneAnchor;
	Operation->PlaneAnchorValue = PlaneAnchorValue;
	Operation->PlaneOffset = PlaneOffset;
	Operation->BoundsSource = BoundsSource;
	Operation->Options = Options;
	Operation->BoundsReference = BoundsReference;
	if (UsesMirrorObject() && InContext)
	{
		// Captured by value while this node runs; ValidateMirrorObject has already checked count and type.
		const TArray<FPCGTaggedData> References = InContext->InputData.GetInputsByPin(PCGDynMeshMirrorConstants::MirrorObjectPin);
		const UPCGData* Reference = References.Num() == 1 ? References[0].Data.Get() : nullptr;
		if (const UPCGDynamicMeshData* MeshReference = Cast<UPCGDynamicMeshData>(Reference))
		{
			Operation->ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Mesh;
			Operation->ReferenceVertices = MakeShared<const TArray<FVector>>(MirrorMeshPositions(MeshReference));
		}
		else if (const UPCGBasePointData* PointReference = Cast<UPCGBasePointData>(Reference))
		{
			if (PointReference->GetNumPoints() == 1)
			{
				Operation->ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Point;
				Operation->ReferencePointTransform = PointReference->GetConstTransformValueRange()[0];
				Operation->ReferencePointBounds = FBox(PointReference->GetConstBoundsMinValueRange()[0], PointReference->GetConstBoundsMaxValueRange()[0]);
			}
		}
		else if (Reference && Reference->IsA<UPCGUtilsDynMeshBuilderFactoryData>())
		{
			Operation->ReferenceKind = FPCGUtilsDynMeshMirrorOperation::EReferenceKind::Builder;
		}
	}
	return Operation;
}

FPCGElementPtr UPCGDynMeshMirrorSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshMirrorElement>();
}

bool FPCGUtilsDynMeshMirrorOperation::ComputeMirrorObjectPlane(
	const FPCGUtilsDynMeshProcessInvocation& Invocation, const FTransform& SpaceFrame, FTransform& OutPlane) const
{
	switch (ReferenceKind)
	{
	case EReferenceKind::Mesh:
	{
		// The same rule as Self: the reference's vertices (already in DynMesh data coordinates) measured along Space.
		const FBox Box = ReferenceVertices ? MirrorBoundsOfPositions(*ReferenceVertices, SpaceFrame) : FBox(ForceInit);
		OutPlane = ComputeBoundsPlane(Box) * SpaceFrame;
		return true;
	}
	case EReferenceKind::Point:
	{
		// The point is its own frame: its local box, its axes. World to mesh space through the target actor, the way
		// the point selectors convert (PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform).
		const FTransform WorldPlane = MirrorPlaneOutOfFrame(ReferencePointTransform, ComputeBoundsPlane(ReferencePointBounds));
		const FTransform Actor = Invocation.Context
			? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, /*bConvertToLocalSpace=*/true)
			: FTransform::Identity;
		const FVector Origin = Actor.InverseTransformPosition(WorldPlane.GetLocation());
		const FVector Normal = (Actor.GetScale3D() * Actor.GetRotation().UnrotateVector(WorldPlane.GetUnitAxis(EAxis::Z))).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("PointPlaneDegenerate",
				"DynMesh | Mirror: the Mirror Object point gives no plane normal in the mesh's space (the target actor's transform has a zero scale across it). The input was left unchanged."),
				Invocation.Context);
			return false;
		}
		OutPlane = FTransform(FRotationMatrix::MakeFromZ(Normal).ToQuat(), Origin);
		return true;
	}
	case EReferenceKind::Builder:
	{
		if (!Invocation.ReferenceMeshData)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("BuilderReferenceNotRealised",
				"DynMesh | Mirror: the Mirror Object Builder was not realised for this seed (a Builder reference only works on Builder inputs). The input was left unchanged."),
				Invocation.Context);
			return false;
		}
		// Builder Local: the reference Builder's own placed frame, so its local axes define the plane. Otherwise the
		// realised reference is measured along Space like a DynMesh reference.
		const FTransform Frame = Space == EPCGUtilsDynMeshTransformSpace::BuilderLocal && Invocation.bHasReferenceBuilderFrame
			? Invocation.ReferenceBuilderFrame : SpaceFrame;
		const FBox Box = MirrorBoundsOfPositions(MirrorMeshPositions(Invocation.ReferenceMeshData), Frame);
		OutPlane = MirrorPlaneOutOfFrame(Frame, ComputeBoundsPlane(Box));
		return true;
	}
	default:
		PCGLog::LogErrorOnGraph(LOCTEXT("NoReferenceCaptured",
			"DynMesh | Mirror: Bounds Reference is Mirror Object, but no Mirror Object was captured. The input was left unchanged."),
			Invocation.Context);
		return false;
	}
}

bool FPCGUtilsDynMeshMirrorOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	const bool bBounds = PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative;
	if (!bBounds && MirrorPlane.ContainsNaN())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("InvalidMirrorPlane", "DynMesh Mirror requires a finite Mirror Plane transform; the input was left unchanged."),
			Invocation.Context);
		return true;
	}
	if (bBounds && !FMath::IsFinite(PlaneOffset))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("InvalidPlaneOffset", "DynMesh | Mirror: Plane Offset is {0}; it must be a finite number. The input was left unchanged."),
			FText::FromString(LexToString(PlaneOffset))), Invocation.Context);
		return true;
	}
	if (bBounds && PlaneAnchor == EPCGUtilsJustifyFrom::Custom && !FMath::IsFinite(PlaneAnchorValue))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("InvalidAnchorValue", "DynMesh | Mirror: Plane Anchor Value is {0} with Plane Anchor Custom; it must be a finite number. The input was left unchanged."),
			FText::FromString(LexToString(PlaneAnchorValue))), Invocation.Context);
		return true;
	}

	// Measured before the region is extracted, so Whole Mesh sees every triangle.
	const FTransform SpaceFrame = ResolveMirrorSpaceFrame(Invocation, Space);
	const bool bObject = bBounds && BoundsReference == EPCGUtilsDynMeshMirrorBoundsReference::MirrorObject;
	FTransform ObjectPlane = FTransform::Identity;
	if (bObject && !ComputeMirrorObjectPlane(Invocation, SpaceFrame, ObjectPlane))
	{
		return true;
	}
	FBox WholeBounds(ForceInit);
	if (bBounds && !bObject && BoundsSource == EPCGUtilsDynMeshMirrorBoundsSource::WholeMesh)
	{
		WholeBounds = MirrorBoundsInSpace(Invocation.MeshData ? Invocation.MeshData->GetDynamicMesh() : nullptr, SpaceFrame);
	}

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(
		Invocation, EPCGUtilsMeshTargetPreparation::Region);
	if (!Handle.IsValid())
	{
		return false;
	}

	if (!Handle.IsEmptySelectionNoOp())
	{
		FTransform PlaneInSpace = MirrorPlane;
		if (bBounds && !bObject)
		{
			PlaneInSpace = ComputeBoundsPlane(BoundsSource == EPCGUtilsDynMeshMirrorBoundsSource::WholeMesh
				? WholeBounds : MirrorBoundsInSpace(Handle.GetTargetMesh(), SpaceFrame));
		}
		const FTransform EffectivePlane = bObject ? ObjectPlane : PlaneInSpace * SpaceFrame;
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshMirror(
			Handle.GetTargetMesh(), EffectivePlane, Options);
	}

	if (!FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle))
	{
		return false;
	}

	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	return true;
}

#undef LOCTEXT_NAMESPACE

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshMirrorGeometryTest,
	"PCGUtils.DynMesh.Mirror.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshMirrorGeometryTest::RunTest(const FString&)
{
	UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
		Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(), FTransform(FVector(0.0, 0.0, 10.0)),
		20.0, 20.0, 20.0, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);

	FPCGUtilsDynMeshMirrorOperation Operation;
	Operation.Space = EPCGUtilsDynMeshTransformSpace::ActorLocal;
	Operation.MirrorPlane = FTransform::Identity;
	// This fixture lies on +Z; explicitly keep that side before mirroring.
	Operation.Options.bFlipCutSide = true;
	FPCGUtilsDynMeshProcessInvocation Invocation;
	Invocation.MeshData = Data;
	FPCGUtilsDynMeshProcessOutcome Outcome;
	TestTrue(TEXT("Mirror executes"), Operation.Execute(Invocation, Outcome));

	const UE::Geometry::FDynamicMesh3* Mesh = Data->GetDynamicMesh()->GetMeshPtr();
	TestNotNull(TEXT("Mirror retains a valid mesh"), Mesh);
	if (Mesh)
	{
		const UE::Geometry::FAxisAlignedBox3d Bounds = Mesh->GetBounds();
		TestTrue(TEXT("Mirror extends equally across the Z=0 plane"),
			FMath::IsNearlyEqual(Bounds.Min.Z, -20.0, 0.01)
			&& FMath::IsNearlyEqual(Bounds.Max.Z, 20.0, 0.01));
	}
	TestEqual(TEXT("Mirror invalidates the old topology selection"), Outcome.SelectionOutcome,
		EPCGUtilsDynMeshProcessSelectionOutcome::Clear);
	return true;
}

#endif
