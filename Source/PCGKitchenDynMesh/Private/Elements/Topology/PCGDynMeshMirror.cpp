// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshMirror.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "FrameTypes.h"
#include "Geometry/PCGUtilsDynMeshMirrorOp.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshMirror"

namespace
{
	/** Bounds of Mesh's vertices carried into Space coordinates (SpaceFrame maps Space to mesh coordinates). */
	FBox MirrorBoundsInSpace(const UDynamicMesh* MeshObject, const FTransform& SpaceFrame)
	{
		const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
		return Mesh ? PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(*Mesh, SpaceFrame) : FBox(ForceInit);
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

	/**
	 * A Bounds plane (its normal is a frame axis, +-X/Y/Z) carried out of the frame. By inverse transpose an axis normal
	 * stays that axis, rotated, with its sign flipped by a negative scale on it; a zero scale (a flat frame) still
	 * leaves the axis as the plane's normal, which is the limit of the squashed box, so no case is degenerate. The
	 * plane's X follows the frame too, so Mirror Across X and Y stay on the frame's other two axes.
	 */
	FTransform MirrorPlaneOutOfFrame(const FTransform& Frame, const FTransform& PlaneInFrame)
	{
		const FVector Origin = Frame.TransformPosition(PlaneInFrame.GetLocation());
		const FVector Normal = PCGUtilsDynMeshSpaceHelpers::AxisNormalOutOfFrame(Frame, PlaneInFrame.GetUnitAxis(EAxis::Z));
		const FVector AlongX = Frame.GetRotation().RotateVector(PlaneInFrame.GetUnitAxis(EAxis::X));
		return FTransform(FRotationMatrix::MakeFromZX(Normal, AlongX).ToQuat(), Origin);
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
		// The anchor rule is shared with DynMesh | Plane Slice.
		Origin = SpaceBounds.GetCenter();
		Origin[Axis] = PCGUtilsDynMeshSpaceHelpers::BoundsAnchorCoordinate(SpaceBounds, Axis, PlaneAnchor, PlaneAnchorValue);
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
		"axis, a Min/Center/Max/Pivot/Custom anchor and an offset), so it follows the geometry as it changes size. Connect "
		"one DynMesh, point or Builder to Mirror Object to mirror about that object instead: its frame becomes the space "
		"and its bounds place the plane (Blender's Mirror Object: mirror this part about that part). Selection inputs "
		"mirror only the selected triangle region; Builder inputs defer the operation until realization. Mirror Across X "
		"and Y add planes on the mirror plane's other two axes, and Auto Cut Side keeps whichever side holds the mesh. "
		"This is the Mirror for meshes in a graph, with an override pin on every setting; Modifier | Mirror is the same "
		"operation as a stackable modifier, which also mirrors points and paths.");
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshMirrorSettings::InputPinProperties() const
{
	// Main input and Selector stay where they were; the optional reference is appended (pins match by label).
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	Pins.Add(FPCGUtilsDynMeshMirrorObject::MakePin(LOCTEXT("MirrorObjectTooltip",
		"Optional. When connected, the mesh is mirrored about this object: its frame is the space the plane is in and its "
		"bounds place a Bounds Relative plane. One DynMesh, one single-point point data or one Builder for DynMesh inputs; "
		"one Builder for Builder inputs.")));
	return Pins;
}

bool UPCGDynMeshMirrorSettings::ValidateMirrorObject(FPCGContext* InContext, FText& OutError) const
{
	FText Reason;
	if (FPCGUtilsDynMeshMirrorObject::Validate(InContext, GetMainInputPinLabel(), LOCTEXT("NodeTitleForMessages", "DynMesh | Mirror"),
		/*bBuilderInputsNeedBuilder=*/true, Reason))
	{
		return true;
	}
	OutError = FText::Format(LOCTEXT("MirrorObjectInvalid", "{0} The input was left unchanged."), Reason);
	return false;
}

const UPCGUtilsDynMeshBuilderFactoryData* UPCGDynMeshMirrorSettings::GetDeferredReferenceBuilder(FPCGContext* InContext) const
{
	return FPCGUtilsDynMeshMirrorObject::GetDeferredBuilder(InContext);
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
	Operation->bMirrorAcrossX = bMirrorAcrossX;
	Operation->bMirrorAcrossY = bMirrorAcrossY;
	Operation->bMirrorAcrossZ = bMirrorAcrossZ;
	Operation->bAutoCutSide = bAutoCutSide;
	// Captured by value while this node runs; ValidateMirrorObject has already checked count and type.
	Operation->Capture(InContext, GetMainInputPinLabel(), LOCTEXT("MirrorObjectNodeName", "DynMesh | Mirror (Mirror Object)"));
	return Operation;
}

FPCGElementPtr UPCGDynMeshMirrorSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshMirrorElement>();
}

bool FPCGUtilsDynMeshMirrorOperation::ComputeMirrorObjectPlane(
	const FPCGUtilsDynMeshProcessInvocation& Invocation, const FTransform& SpaceFrame, FTransform& OutPlane) const
{
	const bool bBounds = PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative;
	// A typed plane sits in a rigid frame: the object's rotation and origin. Its scale only sizes its bounds.
	auto TypedPlaneIn = [this](const FQuat& Rotation, const FVector& Origin)
	{
		return MirrorPlane * FTransform(Rotation, Origin);
	};
	switch (ReferenceKind)
	{
	case EReferenceKind::Mesh:
	{
		// A DynMesh has no frame of its own: Space gives the axes. Bounds: its vertices (already in DynMesh data
		// coordinates) measured along Space, the same rule as the mesh itself. Typed: Space's axes at its bounds centre.
		if (bBounds)
		{
			const FBox Box = ReferenceVertices ? MirrorBoundsOfPositions(*ReferenceVertices, SpaceFrame) : FBox(ForceInit);
			OutPlane = ComputeBoundsPlane(Box) * SpaceFrame;
			return true;
		}
		const FBox Box = ReferenceVertices ? MirrorBoundsOfPositions(*ReferenceVertices, FTransform::Identity) : FBox(ForceInit);
		OutPlane = TypedPlaneIn(SpaceFrame.GetRotation(), Box.IsValid ? Box.GetCenter() : SpaceFrame.GetLocation());
		return true;
	}
	case EReferenceKind::Point:
	{
		// The point is its own frame: its local box, its axes. World to mesh space through the target actor, the way
		// the point selectors convert (PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform).
		const FTransform Actor = Invocation.Context
			? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Invocation.Context, Invocation.MeshData, /*bConvertToLocalSpace=*/true)
			: FTransform::Identity;
		const FTransform WorldPlane = bBounds
			? MirrorPlaneOutOfFrame(ReferencePointTransform, ComputeBoundsPlane(ReferencePointBounds))
			: TypedPlaneIn(ReferencePointTransform.GetRotation(), ReferencePointTransform.GetLocation());
		const FVector Origin = Actor.InverseTransformPosition(WorldPlane.GetLocation());
		const FVector Normal = (Actor.GetScale3D() * Actor.GetRotation().UnrotateVector(WorldPlane.GetUnitAxis(EAxis::Z))).GetSafeNormal();
		if (Normal.IsNearlyZero())
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("PointPlaneDegenerate",
				"DynMesh | Mirror: the Mirror Object point gives no plane normal in the mesh's space (the target actor's transform has a zero scale across it). The input was left unchanged."),
				Invocation.Context);
			return false;
		}
		// X is carried too, so Mirror Across X and Y stay on the point's own axes.
		OutPlane = FTransform(FRotationMatrix::MakeFromZX(Normal, Actor.GetRotation().UnrotateVector(WorldPlane.GetUnitAxis(EAxis::X))).ToQuat(), Origin);
		return true;
	}
	case EReferenceKind::Builder:
	{
		// A Builder input realised the reference for its own seed; a DynMesh input uses the one realised as authored.
		TArray<FVector> SeedPositions;
		const TArray<FVector>* Positions = nullptr;
		bool bHasFrame = false;
		FTransform ObjectFrame = FTransform::Identity;
		if (Invocation.ReferenceMeshData)
		{
			SeedPositions = MeshPositions(Invocation.ReferenceMeshData);
			Positions = &SeedPositions;
			bHasFrame = Invocation.bHasReferenceBuilderFrame;
			ObjectFrame = Invocation.ReferenceBuilderFrame;
		}
		else if (ReferenceVertices)
		{
			Positions = ReferenceVertices.Get();
			bHasFrame = bHasReferenceFrame;
			ObjectFrame = ReferenceFrame;
		}
		else
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("BuilderReferenceNotRealised",
				"DynMesh | Mirror: the Builder on the Mirror Object pin could not be realised, so it gives no plane. The input was left unchanged."),
				Invocation.Context);
			return false;
		}
		// The reference Builder's own placed frame is the space, so its local axes define the plane, as Blender's Mirror
		// Object does. A Builder that reports no frame is measured along Space, like a DynMesh.
		if (bBounds)
		{
			const FTransform Frame = bHasFrame ? ObjectFrame : SpaceFrame;
			OutPlane = MirrorPlaneOutOfFrame(Frame, ComputeBoundsPlane(MirrorBoundsOfPositions(*Positions, Frame)));
			return true;
		}
		if (bHasFrame)
		{
			OutPlane = TypedPlaneIn(ObjectFrame.GetRotation(), ObjectFrame.GetLocation());
			return true;
		}
		const FBox Box = MirrorBoundsOfPositions(*Positions, FTransform::Identity);
		OutPlane = TypedPlaneIn(SpaceFrame.GetRotation(), Box.IsValid ? Box.GetCenter() : SpaceFrame.GetLocation());
		return true;
	}
	default:
		PCGLog::LogErrorOnGraph(LOCTEXT("NoReferenceCaptured",
			"DynMesh | Mirror: no Mirror Object was captured. The input was left unchanged."),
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
	const FTransform SpaceFrame = Invocation.ResolveSpaceFrame(Space);
	// Something on the Mirror Object pin: that object is the space, for a typed plane and for a bounds plane.
	const bool bObject = ReferenceKind != EReferenceKind::None;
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
		// The planes are the frame's axes exactly as the engine's ApplyMeshMirror reads its Z, and the shared Mirror op
		// (PCGUtilsDynMeshMirrorOp) cuts and mirrors with the engine's steps and tolerance, so Z alone gives its result.
		const UE::Geometry::FFrame3d PlaneFrame(EffectivePlane);
		TArray<FPCGUtilsDynMeshMirrorPlane, TInlineAllocator<3>> Planes;
		if (bMirrorAcrossX) { Planes.Add(FPCGUtilsDynMeshMirrorPlane{FVector(PlaneFrame.Origin), FVector(PlaneFrame.X())}); }
		if (bMirrorAcrossY) { Planes.Add(FPCGUtilsDynMeshMirrorPlane{FVector(PlaneFrame.Origin), FVector(PlaneFrame.Y())}); }
		if (bMirrorAcrossZ) { Planes.Add(FPCGUtilsDynMeshMirrorPlane{FVector(PlaneFrame.Origin), FVector(PlaneFrame.Z())}); }
		FPCGUtilsDynMeshMirrorOptions MirrorOptions;
		MirrorOptions.bApplyPlaneCut = Options.bApplyPlaneCut;
		MirrorOptions.bWeldAlongPlane = Options.bWeldAlongPlane;
		MirrorOptions.CutSide = bAutoCutSide ? EPCGUtilsDynMeshMirrorCutSide::BoundsCentre
			: (Options.bFlipCutSide ? EPCGUtilsDynMeshMirrorCutSide::TowardNormal : EPCGUtilsDynMeshMirrorCutSide::AwayFromNormal);
		if (UDynamicMesh* TargetMesh = Handle.GetTargetMesh(); TargetMesh && !Planes.IsEmpty())
		{
			TargetMesh->EditMesh([&Planes, &MirrorOptions](UE::Geometry::FDynamicMesh3& Mesh)
			{
				PCGUtilsDynMeshMirrorOp::Apply(Mesh, Planes, MirrorOptions);
			}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
		}
	}

	if (!FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle))
	{
		return false;
	}

	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	return true;
}

#undef LOCTEXT_NAMESPACE
