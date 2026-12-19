// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshArray.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Elements/PCGUtilsSplineHelpers.h"
#include "Geometry/PCGUtilsDynMeshArrayOp.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshArray"

namespace
{
	constexpr double ArrayTolerance = UE_DOUBLE_KINDA_SMALL_NUMBER;

	FTransform ResolveArrayActorTransform(const FPCGUtilsDynMeshProcessInvocation& Invocation)
	{
		return Invocation.Context
			? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
				Invocation.Context, Invocation.MeshData, true)
			: FTransform::Identity;
	}

	/** The Copy Transform Orientation that moves along the same axes as Space, so a Constant Offset in Space moves into it unchanged. */
	EPCGUtilsDynMeshTransformOrientation ArrayOrientationForSpace(EPCGUtilsDynMeshTransformSpace Space)
	{
		switch (Space)
		{
		case EPCGUtilsDynMeshTransformSpace::World: return EPCGUtilsDynMeshTransformOrientation::World;
		case EPCGUtilsDynMeshTransformSpace::BuilderLocal: return EPCGUtilsDynMeshTransformOrientation::BuilderLocal;
		case EPCGUtilsDynMeshTransformSpace::DynMeshLocal:
		case EPCGUtilsDynMeshTransformSpace::ActorLocal:
		default: return EPCGUtilsDynMeshTransformOrientation::ActorLocal;
		}
	}

	/**
	 * True when the Orientation's axes are Space's axes in every mode (Builder Local falls back to unturned axes in both),
	 * so an Offset along Orientation is the same vector as a Constant Offset in Space and can be added to it before the
	 * step is taken into the mesh, exactly as Constant Offset always was.
	 */
	bool ArrayOrientationMatchesSpace(EPCGUtilsDynMeshTransformOrientation Orientation, EPCGUtilsDynMeshTransformSpace Space)
	{
		return Orientation == ArrayOrientationForSpace(Space);
	}

	FVector ArrayMaskedOffset(const FPCGUtilsDynMeshInlineTransform& Transform)
	{
		return Transform.bEnabled ? Transform.GetMaskedOffset() : FVector::ZeroVector;
	}

	/** Disabled, or its masked Rotation is zero and masked Scale one: copies only move. */
	bool ArrayTransformOnlyMoves(const FPCGUtilsDynMeshInlineTransform& Transform)
	{
		return !Transform.bEnabled ||
			(Transform.GetMaskedRotation().IsZero() && Transform.GetMaskedScale().Equals(FVector::OneVector, 0.0));
	}

	FPCGUtilsDynMeshTransformFrames MakeArrayTransformFrames(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		const FPCGUtilsDynMeshInlineTransform& Transform)
	{
		FPCGUtilsDynMeshTransformFrames Frames;
		Frames.bHasBuilderFrame = Invocation.bHasBuilderFrame;
		Frames.BuilderFrame = Invocation.BuilderFrame;
		// Only resolved when used: it warns when the mesh has no target actor.
		if (!Transform.IsIdentity() && (Transform.Pivot == EPCGUtilsDynMeshTransformPivot::WorldOrigin ||
			Transform.Orientation == EPCGUtilsDynMeshTransformOrientation::World))
		{
			Frames.ActorTransform = ResolveArrayActorTransform(Invocation);
		}
		return Frames;
	}

	FPCGUtilsDynMeshTransformTarget ArrayWholeMeshTarget(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		FPCGUtilsDynMeshTransformTarget Target;
		Target.Vertices.Reserve(Mesh.VertexCount());
		for (const int32 VertexID : Mesh.VertexIndicesItr()) { Target.Vertices.Add(VertexID); }
		Target.Triangles.Reserve(Mesh.TriangleCount());
		for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Target.Triangles.Add(TriangleID); }
		return Target;
	}

	/**
	 * Copy Transform's Offset as a vector in mesh coordinates, through the shared inline transform resolver: a positions-only
	 * copy of the source is moved by the Offset alone (no turn or scale, so the pivot cancels) and the first vertex's
	 * displacement is read back. Individual Normals uses the whole source's normal here, as Normal does.
	 */
	FVector ArrayOffsetInMesh(
		const UE::Geometry::FDynamicMesh3& Source,
		const FPCGUtilsDynMeshInlineTransform& Transform,
		const FPCGUtilsDynMeshTransformFrames& Frames,
		FString& OutNote)
	{
		if (ArrayMaskedOffset(Transform).IsZero()) { return FVector::ZeroVector; }
		FPCGUtilsDynMeshInlineTransform MoveOnly = Transform;
		MoveOnly.Rotation = FRotator::ZeroRotator;
		MoveOnly.Scale = FVector::OneVector;
		if (MoveOnly.Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals)
		{
			MoveOnly.Orientation = EPCGUtilsDynMeshTransformOrientation::Normal;
		}
		if (MoveOnly.Pivot == EPCGUtilsDynMeshTransformPivot::IndividualOrigins)
		{
			MoveOnly.Pivot = EPCGUtilsDynMeshTransformPivot::SelectionBounds;
		}
		UE::Geometry::FDynamicMesh3 Probe;
		Probe.Copy(Source, false, false, false, false);
		const FPCGUtilsDynMeshTransformTarget Target = ArrayWholeMeshTarget(Probe);
		if (Target.Vertices.IsEmpty()) { return FVector::ZeroVector; }
		const FVector Before(Probe.GetVertex(Target.Vertices[0]));
		PCGUtilsDynMeshInlineTransforms::Apply(Probe, Target, MoveOnly, Frames, 1.0, &OutNote);
		return FVector(Probe.GetVertex(Target.Vertices[0])) - Before;
	}

	/**
	 * Count mode with a Copy Transform that turns, scales, or moves islands apart: each copy is made from the previous one
	 * by the shared inline transform (pivot and orientation resolved on that copy), then moved by the Relative Offset and
	 * the legacy Constant Offset, and appended. Vertex IDs never change, so one target serves every copy.
	 *
	 * Relative Offset follows the copies' size. A Copy Transform that does not scale steps by Relative Offset x the
	 * source's bounds size (SourceStep), the same for every copy. One that scales measures each step on the copy before
	 * it: on every axis with a Relative Offset, the new copy's bounds corner (Min for a positive offset, Max for a
	 * negative one, along ArrayFrame's axes) lands Relative Offset x the previous copy's size from the previous copy's
	 * corner, plus Copy Transform's Offset. So (0, 0, 1) keeps copies end to end on Z however much they shrink. An axis
	 * with no Relative Offset is left where the Copy Transform put it.
	 */
	void AppendCumulativeArrayCopies(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		const FPCGUtilsDynMeshArrayOperation& Operation,
		int32 CopyCount,
		const FTransform& ArrayFrame,
		const FVector& SourceStep,
		const FPCGUtilsDynMeshArrayOptions& Options,
		UE::Geometry::FDynamicMesh3& Mesh,
		FString& OutNote)
	{
		const FVector StepMesh = ArrayFrame.TransformVector(SourceStep);
		const bool bStepFollowsSize = Operation.CopyTransform.bEnabled && !Operation.RelativeOffset.IsZero() &&
			!Operation.CopyTransform.GetMaskedScale().Equals(FVector::OneVector, 0.0);
		// Read from the source before any copy is appended. Vertex IDs never change, so one target serves every copy.
		const FPCGUtilsDynMeshTransformTarget Target = ArrayWholeMeshTarget(Mesh);
		const FPCGUtilsDynMeshTransformFrames Frames = MakeArrayTransformFrames(Invocation, Operation.CopyTransform);
		const FVector Scale = Operation.CopyTransform.GetMaskedScale();
		const bool bMirrors = Operation.CopyTransform.bEnabled && Scale.X * Scale.Y * Scale.Z < 0.0;
		// Copy Transform's Offset along ArrayFrame's axes: the part of each copy's move that is not the Relative Offset's.
		const FVector OffsetInFrame = bStepFollowsSize
			? ArrayFrame.InverseTransformVector(ArrayOffsetInMesh(Mesh, Operation.CopyTransform, Frames, OutNote))
			: FVector::ZeroVector;
		PCGUtilsDynMeshArrayOp::AppendSteppedCopies(Mesh, CopyCount - 1, [&](int32, UE::Geometry::FDynamicMesh3& Current)
		{
			const FBox Previous = bStepFollowsSize ? PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(Current, ArrayFrame) : FBox(ForceInit);
			PCGUtilsDynMeshInlineTransforms::Apply(Current, Target, Operation.CopyTransform, Frames, 1.0, &OutNote);
			if (bMirrors)
			{
				// The normals Apply recomputed follow the mirrored winding (inward); flipping both points the copy outward.
				Current.ReverseOrientation(true);
			}
			FVector Move = StepMesh;
			if (bStepFollowsSize)
			{
				const FBox Placed = PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(Current, ArrayFrame);
				FVector MoveInFrame = Operation.ConstantOffset;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const double Relative = Operation.RelativeOffset[Axis];
					if (Relative == 0.0) { continue; }
					const double PreviousCorner = Relative > 0.0 ? Previous.Min[Axis] : Previous.Max[Axis];
					const double PlacedCorner = Relative > 0.0 ? Placed.Min[Axis] : Placed.Max[Axis];
					MoveInFrame[Axis] += PreviousCorner + Relative * Previous.GetSize()[Axis] + OffsetInFrame[Axis] - PlacedCorner;
				}
				Move = ArrayFrame.TransformVector(MoveInFrame);
			}
			if (!Move.IsZero())
			{
				for (const int32 VertexID : Target.Vertices)
				{
					Current.SetVertex(VertexID, Current.GetVertex(VertexID) + FVector3d(Move));
				}
			}
		}, Options);
	}

	bool AddBoundsTransforms(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		const FPCGUtilsDynMeshArrayOperation& Operation,
		const UE::Geometry::FDynamicMesh3& SourceMesh,
		const FVector& StepMesh,
		TArray<FTransform>& OutTransforms)
	{
		const FTransform ActorTransform = ResolveArrayActorTransform(Invocation);
		const FTransform BoundsFrame = Operation.Bounds.WorldTransform.GetRelativeTransform(ActorTransform);
		const FVector StepBounds = BoundsFrame.InverseTransformVector(StepMesh);
		const FPCGUtilsDynMeshArrayFitBounds Fit = PCGUtilsDynMeshArrayOp::ComputeFitBounds(
			PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(SourceMesh, BoundsFrame),
			Operation.Bounds.LocalMin, Operation.Bounds.LocalMax, StepBounds, Operation.bFitBoundsPerfectly);
		switch (Fit.Result)
		{
		case FPCGUtilsDynMeshArrayFitBounds::EResult::SourceTooLarge:
		{
			const TCHAR* AxisNames[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("SourceDoesNotFitAxis", "DynMesh Array Bounds mode cannot fit the source on {0}: source size is {1}, but bound size is {2}."),
				FText::FromString(AxisNames[FMath::Clamp(Fit.FailedAxis, 0, 2)]), FText::AsNumber(Fit.SourceSize), FText::AsNumber(Fit.TargetSize)),
				Invocation.Context);
			return false;
		}
		case FPCGUtilsDynMeshArrayFitBounds::EResult::ZeroStep:
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ZeroBoundsOffset", "DynMesh Array Bounds mode requires a non-zero step: Relative Offset plus Copy Transform Offset (plus the legacy Constant Offset) add up to zero."),
				Invocation.Context);
			return false;
		case FPCGUtilsDynMeshArrayFitBounds::EResult::NoMovingAxis:
			PCGLog::LogErrorOnGraph(
				LOCTEXT("NoMovingBoundsAxis", "DynMesh Array Bounds mode could not resolve a moving axis from the configured offset."),
				Invocation.Context);
			return false;
		case FPCGUtilsDynMeshArrayFitBounds::EResult::Ok:
		default:
			break;
		}

		if (Fit.CopyCount > Operation.MaxCopies)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("BoundsCopyLimit", "DynMesh Array Bounds mode resolved {0} copies, exceeding Max Copies ({1}). Increase the offset or Max Copies."),
				FText::AsNumber(Fit.CopyCount), FText::AsNumber(Operation.MaxCopies)), Invocation.Context);
			return false;
		}

		OutTransforms.Reserve(Fit.CopyCount);
		for (int32 CopyIndex = 0; CopyIndex < Fit.CopyCount; ++CopyIndex)
		{
			OutTransforms.Add(PCGUtilsDynMeshArrayOp::TranslationInFrame(Fit.Start + Fit.Step * CopyIndex, BoundsFrame));
		}
		return true;
	}
}

#if WITH_EDITOR
FText UPCGDynMeshArraySettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Array");
}

FText UPCGDynMeshArraySettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Duplicates a DynMesh: a count of copies, each moved, turned and scaled from the one before (Relative Offset and "
		"Copy Transform), as many of those as fit in a length (Fit Length), copies round a circle, copies at point "
		"transforms or spline frames, or as many copies as fit in an oriented point bound. Merge welds copies that touch, "
		"and the copy number can be written to a PolyGroup layer. Supports immediate DynMesh and deferred Builder "
		"pipelines. This is the Array for meshes in a graph, with an override pin on every setting; Modifier | Array is "
		"the same operation as a stackable modifier, which also takes points and splines.");
}

FString UPCGDynMeshArraySettings::GetAdditionalTitleInformation() const
{
	return UEnum::GetDisplayValueAsText(Mode).ToString();
}
#endif

UPCGDynMeshArraySettings::UPCGDynMeshArraySettings()
{
	// On, and identity, so Offset, Rotation and Scale are editable straight away; an identity transform changes nothing.
	CopyTransform.bEnabled = true;
	// Each copy's own bounding-box centre: shrinking copies stay concentric (see the CopyTransform tooltip).
	CopyTransform.Pivot = EPCGUtilsDynMeshTransformPivot::SelectionBounds;
	CopyTransform.PivotAnchor = FVector(0.5);
	// The same default frame as Space, so Offset turns with the seed as Relative Offset does.
	CopyTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::BuilderLocal;
}

void UPCGDynMeshArraySettings::PostLoad()
{
	Super::PostLoad();
	if (HasAnyFlags(RF_ClassDefaultObject) ||
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) >= FPCGUtilsCustomVersion::ArrayInlineTransform)
	{
		return;
	}
	// The node is the settings' outer; its pins are serialized before any object in the package is post-loaded.
	const UPCGNode* Node = Cast<UPCGNode>(GetOuter());
	const bool bOffsetWired = Node && Node->IsInputPinConnected(GET_MEMBER_NAME_CHECKED(UPCGDynMeshArraySettings, ConstantOffset));
	const bool bSpaceWired = Node && Node->IsInputPinConnected(GET_MEMBER_NAME_CHECKED(UPCGDynMeshArraySettings, Space));
	ApplyLegacyConstantOffsetLoad(bOffsetWired, bSpaceWired);
}

bool UPCGDynMeshArraySettings::ApplyLegacyConstantOffsetLoad(bool bConstantOffsetOverrideWired, bool bSpaceOverrideWired)
{
	// Nothing to move; and an Offset that is already set was authored after this version (an older package can still
	// post-load a node pasted into it), so it is left alone with its own Orientation.
	if (bConstantOffsetOverrideWired || bSpaceOverrideWired || ConstantOffset.IsZero() || !CopyTransform.Offset.IsZero())
	{
		return false;
	}
	// Copy Transform did not exist before this version, so it holds its defaults: enabled, Offset zero, all axes on. The
	// Orientation that moves along Space's axes makes the Offset the same vector the Constant Offset was.
	CopyTransform.bEnabled = true;
	CopyTransform.OffsetAxes = static_cast<int32>(
		EPCGUtilsElementAxisFlags::X | EPCGUtilsElementAxisFlags::Y | EPCGUtilsElementAxisFlags::Z);
	CopyTransform.Orientation = ArrayOrientationForSpace(Space);
	CopyTransform.Offset = ConstantOffset;
	ConstantOffset = FVector::ZeroVector;
	return true;
}

bool UPCGDynMeshArraySettings::GetRequiredSelectionDomain(
	UE::Geometry::EGeometryElementType& OutElementType) const
{
	OutElementType = UE::Geometry::EGeometryElementType::Face;
	return true;
}

TArray<FPCGPinProperties> UPCGDynMeshArraySettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	const int32 SelectorIndex = Pins.IndexOfByPredicate([](const FPCGPinProperties& Pin)
	{
		return Pin.Label == PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
	});
	const int32 DependencyIndex = SelectorIndex == INDEX_NONE ? Pins.Num() : SelectorIndex;

	switch (Mode)
	{
	case EPCGUtilsDynMeshArrayMode::Points:
		Pins.Insert(FPCGPinProperties(PCGDynMeshArrayConstants::PointsInputPin, EPCGDataType::Point, false, false), DependencyIndex);
		Pins[DependencyIndex].SetRequiredPin();
		break;
	case EPCGUtilsDynMeshArrayMode::Spline:
		Pins.Insert(FPCGPinProperties(PCGDynMeshArrayConstants::SplineInputPin, EPCGDataType::Spline, false, false), DependencyIndex);
		Pins[DependencyIndex].SetRequiredPin();
		break;
	case EPCGUtilsDynMeshArrayMode::FitBounds:
		Pins.Insert(FPCGPinProperties(PCGDynMeshArrayConstants::BoundsInputPin, EPCGDataType::Point, false, false), DependencyIndex);
		Pins[DependencyIndex].SetRequiredPin();
		break;
	case EPCGUtilsDynMeshArrayMode::Count:
	default:
		break;
	}
	return Pins;
}

FPCGElementPtr UPCGDynMeshArraySettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshArrayElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshArraySettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshArrayOperation> Operation = MakeShared<FPCGUtilsDynMeshArrayOperation>();
	Operation->Mode = Mode;
	Operation->Count = Count;
	Operation->ConstantOffset = ConstantOffset;
	Operation->RelativeOffset = RelativeOffset;
	Operation->CopyTransform = CopyTransform;
	Operation->Space = Space;
	Operation->bKeepOriginal = bKeepOriginal;
	Operation->SplineSpacing = SplineSpacing;
	Operation->bFitSplineSpacing = bFitSplineSpacing;
	Operation->bUseSplineScale = bUseSplineScale;
	Operation->bFitBoundsPerfectly = bFitBoundsPerfectly;
	Operation->MaxCopies = MaxCopies;
	Operation->bFitLength = bFitLength;
	Operation->FitLength = FitLength;
	Operation->CircleCenter = CircleCenter;
	Operation->CircleAxis = CircleAxis;
	Operation->CircleTotalAngle = CircleTotalAngle;
	Operation->bMerge = bMerge;
	Operation->MergeDistance = MergeDistance;
	Operation->CopyIndexLayerName = bWriteCopyIndex ? CopyIndexLayerName : FName(NAME_None);

	if (MaxCopies < 1)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("InvalidMaxCopies", "DynMesh Array requires Max Copies to be at least 1."), InContext);
		Operation->bIsValid = false;
		return Operation;
	}

	if (bMerge && (!FMath::IsFinite(MergeDistance) || MergeDistance < 0.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("InvalidMergeDistance", "DynMesh | Array: Merge Distance is {0} with Merge on; it must be a finite number, zero or more."),
			FText::FromString(LexToString(MergeDistance))), InContext);
		Operation->bIsValid = false;
		return Operation;
	}

	if (bWriteCopyIndex && CopyIndexLayerName.IsNone())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("NoCopyIndexLayerName", "DynMesh | Array: Copy Index Layer Name is None with Write Copy Index on; it must name the PolyGroup layer to write."),
			InContext);
		Operation->bIsValid = false;
		return Operation;
	}

	if ((Mode == EPCGUtilsDynMeshArrayMode::Count || Mode == EPCGUtilsDynMeshArrayMode::FitBounds) && CopyTransform.bEnabled)
	{
		struct FNamedVector { const TCHAR* Name; FVector Value; };
		const FNamedVector Checked[] = {
			{ TEXT("Offset"), CopyTransform.Offset },
			{ TEXT("Rotation"), CopyTransform.Rotation.Euler() },
			{ TEXT("Scale"), CopyTransform.Scale },
			{ TEXT("Pivot Anchor"), CopyTransform.PivotAnchor } };
		for (const FNamedVector& Entry : Checked)
		{
			if (Entry.Value.ContainsNaN())
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("NonFiniteCopyTransform", "DynMesh Array Copy Transform {0} must be finite; received {1}."),
					FText::FromString(Entry.Name), FText::FromString(Entry.Value.ToString())), InContext);
				Operation->bIsValid = false;
				return Operation;
			}
		}
		if (Mode == EPCGUtilsDynMeshArrayMode::FitBounds && !ArrayTransformOnlyMoves(CopyTransform))
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("FitBoundsIgnoresTurnScale", "DynMesh Array Fit Bounds mode steps by Copy Transform Offset only; its Rotation and Scale are ignored. Use Count mode to turn or scale copies."),
				InContext);
		}
	}

	if (Mode == EPCGUtilsDynMeshArrayMode::Count && bFitLength)
	{
		// The count comes from the mesh's size when the operation runs; only the length can be checked here.
		if (!FMath::IsFinite(FitLength) || FitLength < 0.0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidFitLength", "DynMesh | Array: Fit Length is {0} with Fit Length on; it must be a finite number, zero or more."),
				FText::FromString(LexToString(FitLength))), InContext);
			Operation->bIsValid = false;
		}
		return Operation;
	}

	if (Mode == EPCGUtilsDynMeshArrayMode::Circle)
	{
		if (Count < 1)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidCircleCount", "DynMesh | Array: Count is {0} in Circle mode; it must be at least 1."),
				FText::AsNumber(Count)), InContext);
			Operation->bIsValid = false;
		}
		else if (Count > MaxCopies)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("CircleCountExceedsLimit", "DynMesh | Array: Count is {0} in Circle mode, more than Max Copies ({1})."),
				FText::AsNumber(Count), FText::AsNumber(MaxCopies)), InContext);
			Operation->bIsValid = false;
		}
		else if (CircleCenter.ContainsNaN())
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidCircleCenter", "DynMesh | Array: Circle Center is {0}; every component must be a finite number."),
				FText::FromString(CircleCenter.ToString())), InContext);
			Operation->bIsValid = false;
		}
		else if (!FMath::IsFinite(CircleTotalAngle))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidCircleAngle", "DynMesh | Array: Circle Total Angle is {0}; it must be a finite number."),
				FText::FromString(LexToString(CircleTotalAngle))), InContext);
			Operation->bIsValid = false;
		}
		return Operation;
	}

	if (Mode == EPCGUtilsDynMeshArrayMode::Count)
	{
		if (Count < 1)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidCount", "DynMesh Array Count mode requires Count to be at least 1; received {0}."),
				FText::AsNumber(Count)), InContext);
			Operation->bIsValid = false;
		}
		else if (Count > MaxCopies)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("CountExceedsLimit", "DynMesh Array Count ({0}) exceeds Max Copies ({1})."),
				FText::AsNumber(Count), FText::AsNumber(MaxCopies)), InContext);
			Operation->bIsValid = false;
		}
		return Operation;
	}

	if (Mode == EPCGUtilsDynMeshArrayMode::Points)
	{
		const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGDynMeshArrayConstants::PointsInputPin);
		if (Inputs.Num() != 1)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("PointDataCount", "DynMesh Array Points mode requires exactly one Point Data object; received {0}."),
				FText::AsNumber(Inputs.Num())), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Inputs[0].Data);
		if (!PointData)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("InvalidPointData", "DynMesh Array Points mode received data that is not Point Data."), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		if (PointData->GetNumPoints() + (bKeepOriginal ? 1 : 0) > MaxCopies)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("PointCopyLimit", "DynMesh Array Points mode resolved {0} copies, exceeding Max Copies ({1})."),
				FText::AsNumber(PointData->GetNumPoints() + (bKeepOriginal ? 1 : 0)), FText::AsNumber(MaxCopies)), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		for (const FTransform& Transform : PointData->GetConstTransformValueRange())
		{
			if (Transform.ContainsNaN())
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("InvalidPointTransform", "DynMesh Array Points mode received a non-finite transform at point index {0}."),
					FText::AsNumber(Operation->PointWorldTransforms.Num())), InContext);
				Operation->bIsValid = false;
				return Operation;
			}
			Operation->PointWorldTransforms.Add(Transform);
		}
		return Operation;
	}

	if (Mode == EPCGUtilsDynMeshArrayMode::Spline)
	{
		if (!FMath::IsFinite(SplineSpacing) || SplineSpacing <= ArrayTolerance)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvalidSplineSpacing", "DynMesh Array Spline mode requires Spline Spacing greater than zero; received {0}."),
				FText::AsNumber(SplineSpacing)), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		const UPCGSplineData* SplineData = PCGUtilsSplineHelpers::ResolveSingleSpline(
			InContext, PCGDynMeshArrayConstants::SplineInputPin);
		if (!SplineData)
		{
			Operation->bIsValid = false;
			return Operation;
		}
		Operation->Spline = SplineData->SplineStruct;
		const double SplineLength = Operation->Spline.GetSplineLength();
		if (SplineLength <= ArrayTolerance)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ZeroSplineLength", "DynMesh Array Spline mode requires a spline with non-zero length."), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
		const int32 SplineCopies = PCGUtilsDynMeshArrayOp::SplineCopyCount(SplineLength, SplineSpacing) + (bKeepOriginal ? 1 : 0);
		if (SplineCopies > MaxCopies)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("SplineCopyLimit", "DynMesh Array Spline mode resolved {0} copies, exceeding Max Copies ({1})."),
				FText::AsNumber(SplineCopies), FText::AsNumber(MaxCopies)), InContext);
			Operation->bIsValid = false;
		}
		return Operation;
	}

	const TArray<FPCGTaggedData>& Inputs = InContext->InputData.GetInputsByPin(PCGDynMeshArrayConstants::BoundsInputPin);
	if (Inputs.Num() != 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("BoundsDataCount", "DynMesh Array Bounds mode requires exactly one Point Data object; received {0}."),
			FText::AsNumber(Inputs.Num())), InContext);
		Operation->bIsValid = false;
		return Operation;
	}
	const UPCGBasePointData* BoundsData = Cast<const UPCGBasePointData>(Inputs[0].Data);
	if (!BoundsData)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("InvalidBoundsData", "DynMesh Array Bounds mode received data that is not Point Data."), InContext);
		Operation->bIsValid = false;
		return Operation;
	}
	if (BoundsData->GetNumPoints() != 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("BoundsPointCount", "DynMesh Array Bounds mode requires exactly one bounding point; received {0}."),
			FText::AsNumber(BoundsData->GetNumPoints())), InContext);
		Operation->bIsValid = false;
		return Operation;
	}
	Operation->Bounds.WorldTransform = BoundsData->GetConstTransformValueRange()[0];
	Operation->Bounds.LocalMin = BoundsData->GetConstBoundsMinValueRange()[0];
	Operation->Bounds.LocalMax = BoundsData->GetConstBoundsMaxValueRange()[0];
	if (Operation->Bounds.WorldTransform.ContainsNaN())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("InvalidBoundsTransform", "DynMesh Array Bounds mode requires a finite transform on bounding point index 0."), InContext);
		Operation->bIsValid = false;
		return Operation;
	}
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (Operation->Bounds.LocalMax[Axis] < Operation->Bounds.LocalMin[Axis])
		{
			const TCHAR* AxisNames[] = {TEXT("X"), TEXT("Y"), TEXT("Z")};
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("InvertedBounds", "DynMesh Array Bounds mode requires Bounds Min <= Bounds Max on {0}; received min {1} and max {2} at point index 0."),
				FText::FromString(AxisNames[Axis]), FText::AsNumber(Operation->Bounds.LocalMin[Axis]),
				FText::AsNumber(Operation->Bounds.LocalMax[Axis])), InContext);
			Operation->bIsValid = false;
			return Operation;
		}
	}
	Operation->Bounds.bIsSet = true;
	return Operation;
}

bool FPCGUtilsDynMeshArrayOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	if (!bIsValid)
	{
		return true;
	}

	// A region only brings back the PolyGroup layers the whole mesh already has, so the copy index layer is added to the
	// whole mesh first. Adding a layer changes no element ID, so the selection still holds.
	if (!CopyIndexLayerName.IsNone() && Invocation.SelectionData && Invocation.MeshData)
	{
		if (UDynamicMesh* WholeMesh = Invocation.MeshData->GetMutableDynamicMesh())
		{
			WholeMesh->EditMesh([this](UE::Geometry::FDynamicMesh3& Mesh)
			{
				PCGUtilsDynMeshArrayOp::EnsureCopyIndexLayer(Mesh, CopyIndexLayerName);
			}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
		}
	}

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(
		Invocation, EPCGUtilsMeshTargetPreparation::Region);
	if (!Handle.IsValid())
	{
		return false;
	}
	if (Handle.IsEmptySelectionNoOp())
	{
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
		return FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle);
	}

	UDynamicMesh* TargetMesh = Handle.GetTargetMesh();
	const UE::Geometry::FDynamicMesh3* SourceMesh = TargetMesh ? TargetMesh->GetMeshPtr() : nullptr;
	if (!SourceMesh || SourceMesh->VertexCount() == 0)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("InvalidSourceMesh", "DynMesh Array requires an input mesh containing at least one vertex."),
			Invocation.Context);
		FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle);
		return false;
	}

	const FTransform ArrayFrame = Invocation.ResolveSpaceFrame(Space, SourceMesh);
	const FBox ArrayBounds = PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(*SourceMesh, ArrayFrame);
	// The legacy step: Relative Offset and Constant Offset, both in Space.
	const FVector Step = ConstantOffset + RelativeOffset * ArrayBounds.GetSize();
	const FVector Offset = ArrayMaskedOffset(CopyTransform);
	// An Offset along Space's own axes (or none) joins the Space step and goes through the same closed form as before, so
	// nodes whose Constant Offset moved into Copy Transform on load give the same mesh. Otherwise it is resolved into mesh
	// coordinates by the shared inline transform and added there.
	const bool bOffsetInSpace = Offset.IsZero() || ArrayOrientationMatchesSpace(CopyTransform.Orientation, Space);
	FString TransformNote;
	auto StepInMesh = [&]() -> FVector
	{
		return bOffsetInSpace
			? ArrayFrame.TransformVector(Step + Offset)
			: ArrayFrame.TransformVector(Step) + ArrayOffsetInMesh(
				*SourceMesh, CopyTransform, MakeArrayTransformFrames(Invocation, CopyTransform), TransformNote);
	};
	// The node has nothing more to do: the region goes back as it is and the selection no longer applies.
	auto Abandon = [&]() -> bool
	{
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
		return FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle);
	};

	// Every mode reduces to a list of copy placements handed to the shared Array op (PCGUtilsDynMeshArrayOp), except
	// Count with a Copy Transform that turns or scales, which hands it a step that makes each copy from the one before.
	FPCGUtilsDynMeshArrayOptions Options;
	Options.bMerge = bMerge;
	Options.MergeDistance = MergeDistance;
	Options.CopyIndexLayerName = CopyIndexLayerName;
	TArray<FTransform> CopyTransforms;
	TArray<FMatrix> CopyMatrices;
	bool bCumulative = false;
	int32 CopyCount = Count;

	switch (Mode)
	{
	case EPCGUtilsDynMeshArrayMode::Count:
		if (bFitLength)
		{
			// The step is measured in Space, where Relative Offset and Fit Length are typed.
			const FVector StepInSpace = bOffsetInSpace ? Step + Offset : ArrayFrame.InverseTransformVector(StepInMesh());
			bool bStepTooShort = false;
			CopyCount = PCGUtilsDynMeshArrayOp::FitLengthCount(FitLength, StepInSpace, bStepTooShort);
			if (bStepTooShort)
			{
				PCGLog::LogWarningOnGraph(FText::Format(
					LOCTEXT("FitLengthZeroStep", "DynMesh | Array: Fit Length needs a step longer than zero; the step is {0}, so only the source is kept."),
					FText::FromString(StepInSpace.ToString())), Invocation.Context);
			}
			if (CopyCount > MaxCopies)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("FitLengthCopyLimit", "DynMesh | Array: Fit Length resolved {0} copies, more than Max Copies ({1}). Shorten Fit Length, lengthen the step or raise Max Copies."),
					FText::AsNumber(CopyCount), FText::AsNumber(MaxCopies)), Invocation.Context);
				return Abandon();
			}
		}
		if (!ArrayTransformOnlyMoves(CopyTransform) ||
			(CopyTransform.Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals && !Offset.IsZero()))
		{
			// Turns, scales, or moves islands apart: built copy by copy from the previous one.
			bCumulative = true;
		}
		else if (bOffsetInSpace)
		{
			PCGUtilsDynMeshArrayOp::MakeSteppedTransforms(CopyCount, Step + Offset, ArrayFrame, CopyTransforms);
		}
		else
		{
			const FVector StepMesh = StepInMesh();
			CopyTransforms.Reserve(FMath::Max(0, CopyCount - 1));
			for (int32 CopyIndex = 1; CopyIndex < CopyCount; ++CopyIndex)
			{
				CopyTransforms.Add(FTransform(StepMesh * CopyIndex));
			}
		}
		break;

	case EPCGUtilsDynMeshArrayMode::Circle:
	{
		TArray<FMatrix> InSpace;
		PCGUtilsDynMeshArrayOp::MakeCircleMatrices(CopyCount, CircleCenter,
			PCGUtilsDynMeshArrayOp::AxisVector(static_cast<int32>(CircleAxis)), CircleTotalAngle, InSpace);
		CopyMatrices.Reserve(FMath::Max(0, InSpace.Num() - 1));
		for (int32 CopyIndex = 1; CopyIndex < InSpace.Num(); ++CopyIndex)
		{
			CopyMatrices.Add(PCGUtilsDynMeshArrayOp::MatrixInFrame(InSpace[CopyIndex], ArrayFrame));
		}
		break;
	}

	case EPCGUtilsDynMeshArrayMode::Points:
	{
		Options.bKeepOriginal = bKeepOriginal;
		const FTransform ActorTransform = ResolveArrayActorTransform(Invocation);
		CopyTransforms.Reserve(PointWorldTransforms.Num());
		for (const FTransform& WorldTransform : PointWorldTransforms)
		{
			CopyTransforms.Add(PCGUtilsDynMeshArrayOp::PlacementInMesh(WorldTransform, ActorTransform, ArrayFrame));
		}
		break;
	}

	case EPCGUtilsDynMeshArrayMode::Spline:
	{
		Options.bKeepOriginal = bKeepOriginal;
		TArray<FTransform> WorldTransforms;
		PCGUtilsDynMeshArrayOp::MakeSplineWorldTransforms(Spline, SplineSpacing, bFitSplineSpacing, bUseSplineScale, WorldTransforms);
		const FTransform ActorTransform = ResolveArrayActorTransform(Invocation);
		CopyTransforms.Reserve(WorldTransforms.Num());
		for (const FTransform& WorldTransform : WorldTransforms)
		{
			CopyTransforms.Add(PCGUtilsDynMeshArrayOp::PlacementInMesh(WorldTransform, ActorTransform, ArrayFrame));
		}
		break;
	}

	case EPCGUtilsDynMeshArrayMode::FitBounds:
		Options.bKeepOriginal = false;
		if (!Bounds.bIsSet || !AddBoundsTransforms(
			Invocation, *this, *SourceMesh, StepInMesh(), CopyTransforms))
		{
			return Abandon();
		}
		break;
	}

	CopyMatrices.Reserve(CopyMatrices.Num() + CopyTransforms.Num());
	for (const FTransform& Transform : CopyTransforms)
	{
		CopyMatrices.Add(Transform.ToMatrixWithScale());
	}
	// Nothing to add to a kept original: the mesh is left alone (no weld of its own open edges), though a requested
	// copy index layer is still written, as 0 everywhere.
	const bool bAddsNothing = Options.bKeepOriginal && (bCumulative ? CopyCount <= 1 : CopyMatrices.IsEmpty());
	if (bAddsNothing)
	{
		Options.bMerge = false;
	}
	if (!bAddsNothing || !Options.CopyIndexLayerName.IsNone())
	{
		// SourceMesh is the mesh edited here: everything read from it above is already a value.
		TargetMesh->EditMesh([&](UE::Geometry::FDynamicMesh3& Mesh)
		{
			if (bCumulative && !bAddsNothing)
			{
				AppendCumulativeArrayCopies(Invocation, *this, CopyCount, ArrayFrame, Step, Options, Mesh, TransformNote);
			}
			else
			{
				PCGUtilsDynMeshArrayOp::AppendCopies(Mesh, CopyMatrices, Options);
			}
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, true);
	}
	if (!TransformNote.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("CopyTransformNote", "DynMesh Array Copy Transform: {0}."), FText::FromString(TransformNote)),
			Invocation.Context);
	}

	if (!FPCGUtilsMeshTargetFunctions::RestoreRegion(Handle))
	{
		return false;
	}
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	return true;
}

#undef LOCTEXT_NAMESPACE
