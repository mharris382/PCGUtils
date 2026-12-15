#include "Elements/Deform/PCGSplineDeform.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsSplineHelpers.h"
#include "GeometryScript/MeshNormalsFunctions.h"
#include "MeshTarget/PCGUtilsMeshTargetFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSplineDeformElement"

namespace
{
	const FName SplineDeformMeshPin = TEXT("Mesh");
	const FName SplineDeformSplinePin = TEXT("Spline");

	/** Resolves ForwardAxis into (Longitudinal, TransverseA, TransverseB) axis indices (0=X, 1=Y, 2=Z). */
	void ResolveAxisIndices(ESplineMeshAxis::Type ForwardAxis, int32& OutLongitudinal, int32& OutTransverseA, int32& OutTransverseB)
	{
		switch (ForwardAxis)
		{
		case ESplineMeshAxis::Y:
			OutLongitudinal = 1; OutTransverseA = 0; OutTransverseB = 2;
			break;
		case ESplineMeshAxis::Z:
			OutLongitudinal = 2; OutTransverseA = 0; OutTransverseB = 1;
			break;
		case ESplineMeshAxis::X:
		default:
			OutLongitudinal = 0; OutTransverseA = 1; OutTransverseB = 2;
			break;
		}
	}

	/** Where, in spline-distance units, the source mesh's leading edge (T=0) should map to. */
	double ResolveAnchorBaseDistance(EPCGUtilsSplineDeformAnchor Anchor, double RangeStart, double RangeEnd, double SourceExtent)
	{
		switch (Anchor)
		{
		case EPCGUtilsSplineDeformAnchor::Start:
			return RangeStart;
		case EPCGUtilsSplineDeformAnchor::End:
			return RangeEnd - SourceExtent;
		case EPCGUtilsSplineDeformAnchor::Center:
		default:
			return (RangeStart + RangeEnd) * 0.5 - SourceExtent * 0.5;
		}
	}

	/**
	 * Resolves the distance to actually evaluate the spline frame at, per OutOfRangeMode, plus a signed
	 * extrapolation offset (nonzero only for ExtendAlongTangent on an out-of-range distance) the caller should
	 * add along the evaluated endpoint's tangent.
	 */
	double ResolveEvalDistance(double RawDistance, double RangeStart, double RangeEnd, double SplineLength,
		EPCGUtilsSplineDeformOutOfRangeMode OutOfRangeMode, double& OutExtrapolationOffset)
	{
		OutExtrapolationOffset = 0.0;

		if (RawDistance >= RangeStart && RawDistance <= RangeEnd)
		{
			return RawDistance;
		}

		if (OutOfRangeMode == EPCGUtilsSplineDeformOutOfRangeMode::Wrap)
		{
			double Wrapped = FMath::Fmod(RawDistance, SplineLength);
			if (Wrapped < 0.0) { Wrapped += SplineLength; }
			return Wrapped;
		}

		if (OutOfRangeMode == EPCGUtilsSplineDeformOutOfRangeMode::ExtendAlongTangent)
		{
			if (RawDistance < RangeStart)
			{
				OutExtrapolationOffset = RawDistance - RangeStart;
				return RangeStart;
			}
			OutExtrapolationOffset = RawDistance - RangeEnd;
			return RangeEnd;
		}

		// Clamp
		return FMath::Clamp(RawDistance, RangeStart, RangeEnd);
	}

	/**
	 * Deforms every vertex of Handle's (FullMeshCopy) target mesh in place. The mapping frame - source min/max
	 * along Forward Axis, and the transverse bounds center - is always derived from the *complete* source mesh
	 * (Handle.GetSourceMeshData()), never from the working/selected subset, so narrowing a Mesh Selection never
	 * changes where the mesh maps onto the spline.
	 * @return false (with a warning already logged) if the source mesh is invalid or has degenerate extent along Forward Axis - the mesh is left unchanged in that case.
	 */
	bool DeformMesh(FPCGUtilsMeshTargetHandle& Handle, const FPCGUtilsDynMeshSplineDeformOperation* Settings,
		FPCGContext* Context)
	{
		using namespace UE::Geometry;

		const FPCGSplineStruct& Spline = Settings->Spline;
		const FTransform& ActorTransform = Settings->ActorTransform;
		const double SplineLength = Settings->SplineLength;
		const double EffectiveRangeStart = Settings->EffectiveRangeStart;
		const double EffectiveRangeEnd = Settings->EffectiveRangeEnd;
		const EPCGUtilsSplineDeformOutOfRangeMode EffectiveOutOfRangeMode = Settings->EffectiveOutOfRangeMode;

		// Bounds come from the working mesh itself, read before any vertex moves. The working mesh may *be*
		// the caller's mesh, so there is not necessarily a separate untouched source to measure instead.
		const UDynamicMesh* TargetObject = Handle.GetTargetMesh();
		const FDynamicMesh3* SourceMesh = TargetObject ? TargetObject->GetMeshPtr() : nullptr;
		if (!SourceMesh)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("InvalidSourceMesh", "Spline Deform skipped an input with no valid source mesh."), Context);
			return false;
		}

		int32 LongitudinalAxis, TransverseAAxis, TransverseBAxis;
		ResolveAxisIndices(Settings->ForwardAxis, LongitudinalAxis, TransverseAAxis, TransverseBAxis);

		const FAxisAlignedBox3d SourceBounds = SourceMesh->GetBounds();
		const double SourceMin = SourceBounds.Min[LongitudinalAxis];
		const double SourceMax = SourceBounds.Max[LongitudinalAxis];
		const double SourceExtent = SourceMax - SourceMin;
		if (SourceExtent < UE_DOUBLE_KINDA_SMALL_NUMBER)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("DegenerateSourceExtent",
				"Spline Deform skipped an input whose full source mesh has effectively zero extent along the chosen Forward Axis; the mesh was left unchanged."), Context);
			return false;
		}

		const double TransverseACenter = (SourceBounds.Min[TransverseAAxis] + SourceBounds.Max[TransverseAAxis]) * 0.5;
		const double TransverseBCenter = (SourceBounds.Min[TransverseBAxis] + SourceBounds.Max[TransverseBAxis]) * 0.5;

		const bool bUseScale = Settings->bUseSplineScale;
		const bool bFitToSpline = Settings->MappingMode == EPCGUtilsSplineDeformMappingMode::FitToSpline;
		const double AnchorBase = bFitToSpline
			? 0.0
			: ResolveAnchorBaseDistance(Settings->Anchor, EffectiveRangeStart, EffectiveRangeEnd, SourceExtent);

		Handle.GetTargetMesh()->EditMesh([&](FDynamicMesh3& M)
		{
			for (const int32 VertexID : M.VertexIndicesItr())
			{
				// Decompose the vertex's *original* position (the mesh starts as an exact copy of the source)
				// into a longitudinal coordinate and two transverse offsets from the source bounds centerline.
				const FVector3d OriginalPos = M.GetVertex(VertexID);
				const double Longitudinal = OriginalPos[LongitudinalAxis];
				const double TransverseA = OriginalPos[TransverseAAxis] - TransverseACenter;
				const double TransverseB = OriginalPos[TransverseBAxis] - TransverseBCenter;

				// Distance from the "leading" edge of the source mesh in the traversal direction - this is what
				// ties FitToSpline's Alpha and PreserveLength's distance calc into one shared quantity, and what
				// bReverseDirection flips (leading edge becomes SourceMax instead of SourceMin).
				const double LeadingDistance = Settings->bReverseDirection ? (SourceMax - Longitudinal) : (Longitudinal - SourceMin);

				double RawSplineDistance;
				if (bFitToSpline)
				{
					const double Alpha = LeadingDistance / SourceExtent;
					RawSplineDistance = FMath::Lerp(EffectiveRangeStart, EffectiveRangeEnd, Alpha);
				}
				else
				{
					RawSplineDistance = AnchorBase + LeadingDistance + (double)Settings->DistanceOffset;
				}

				double ExtrapolationOffset = 0.0;
				const double EvalDistance = ResolveEvalDistance(
					RawSplineDistance, EffectiveRangeStart, EffectiveRangeEnd, SplineLength, EffectiveOutOfRangeMode, ExtrapolationOffset);

				const float InputKey = Spline.GetInputKeyAtDistanceAlongSpline(EvalDistance);
				FTransform WorldFrame = Spline.GetTransformAtSplineInputKey(InputKey, ESplineCoordinateSpace::World, bUseScale);

				if (FMath::Abs(ExtrapolationOffset) > UE_DOUBLE_KINDA_SMALL_NUMBER)
				{
					const FVector Tangent = Spline.GetTangentAtSplineInputKey(InputKey, ESplineCoordinateSpace::World).GetSafeNormal();
					WorldFrame.AddToTranslation(Tangent * ExtrapolationOffset);
				}

				const FTransform LocalFrame = WorldFrame.GetRelativeTransform(ActorTransform);
				const FQuat Rotation = LocalFrame.GetRotation();
				const FVector Right = Rotation.RotateVector(FVector::RightVector);
				const FVector Up = Rotation.RotateVector(FVector::UpVector);

				double ScaledTransverseA = TransverseA;
				double ScaledTransverseB = TransverseB;
				if (bUseScale)
				{
					// Only the transverse (Y/Z) scale is ever applied - longitudinal (X) scale must never affect
					// distance along the spline, which is handled entirely via distance/range math above.
					const FVector Scale = LocalFrame.GetScale3D();
					ScaledTransverseA *= Scale.Y;
					ScaledTransverseB *= Scale.Z;
				}

				const FVector NewPos = LocalFrame.GetLocation() + Right * ScaledTransverseA + Up * ScaledTransverseB;
				M.SetVertex(VertexID, FVector3d(NewPos));
			}
		});

		return true;
	}
}

void UPCGSplineDeformSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bConvertSplineToLocalSpace, /*bOldDefault=*/true);
}

#if WITH_EDITOR
FText UPCGSplineDeformSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Deform Along Spline");
}

FText UPCGSplineDeformSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Maps Dynamic Mesh vertex positions onto a PCG spline. The mapping frame is derived automatically from "
		"the full source mesh bounds, so the mesh does not need to be pre-positioned or aligned with the spline. "
		"Changes vertex positions only - topology, UVs, material IDs, PolyGroups, and vertex colors are always "
		"preserved exactly; add subdivisions upstream (eg via Remesh) for a smoother bend.");
}
#endif

FName UPCGSplineDeformSettings::GetMainInputPinLabel() const
{
	return SplineDeformMeshPin;
}

FPCGElementPtr UPCGSplineDeformSettings::CreateElement() const
{
	return MakeShared<FPCGSplineDeformElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGSplineDeformSettings::CreateProcessOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshSplineDeformOperation> Operation =
		MakeShared<FPCGUtilsDynMeshSplineDeformOperation>();

	Operation->ForwardAxis = ForwardAxis;
	Operation->bReverseDirection = bReverseDirection;
	Operation->MappingMode = MappingMode;
	Operation->Anchor = Anchor;
	Operation->DistanceOffset = DistanceOffset;
	Operation->bUseSplineScale = bUseSplineScale;
	Operation->bRecomputeNormals = bRecomputeNormals;
	Operation->SelectionBlend = SelectionBlend;

	// The spline comes off this node's own pin and is snapshotted by value - see the class comment.
	const UPCGSplineData* SplineData = PCGUtilsSplineHelpers::ResolveSingleSpline(InContext, SplineDeformSplinePin);
	if (!SplineData)
	{
		return Operation;
	}

	const FPCGSplineStruct& Spline = SplineData->SplineStruct;
	const double SplineLength = Spline.GetSplineLength();
	if (SplineLength < UE_DOUBLE_KINDA_SMALL_NUMBER)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("ZeroLengthSpline", "Spline Deform: the supplied spline has effectively zero length."), InContext);
		return Operation;
	}

	double EffectiveRangeStart = 0.0;
	double EffectiveRangeEnd = SplineLength;
	if (RangeMode == EPCGUtilsSplineDeformRangeMode::DistanceRange)
	{
		EffectiveRangeStart = FMath::Clamp((double)StartDistance, 0.0, SplineLength);
		EffectiveRangeEnd = FMath::Clamp((double)EndDistance, 0.0, SplineLength);
		if (EffectiveRangeEnd <= EffectiveRangeStart)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("InvalidRange",
				"Spline Deform: Start Distance must be less than End Distance once clamped to the spline length."),
				InContext);
			return Operation;
		}
	}

	EPCGUtilsSplineDeformOutOfRangeMode EffectiveOutOfRangeMode = OutOfRangeMode;
	if (EffectiveOutOfRangeMode == EPCGUtilsSplineDeformOutOfRangeMode::Wrap)
	{
		const bool bWrapSupported =
			RangeMode == EPCGUtilsSplineDeformRangeMode::EntireSpline && Spline.IsClosedLoop();
		if (!bWrapSupported)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("WrapUnsupported",
				"Spline Deform: Wrap requires Range Mode = Entire Spline on a closed spline; falling back to Clamp."),
				InContext);
			EffectiveOutOfRangeMode = EPCGUtilsSplineDeformOutOfRangeMode::Clamp;
		}
	}

	Operation->Spline = Spline;
	Operation->SplineLength = SplineLength;
	Operation->EffectiveRangeStart = EffectiveRangeStart;
	Operation->EffectiveRangeEnd = EffectiveRangeEnd;
	Operation->EffectiveOutOfRangeMode = EffectiveOutOfRangeMode;
	Operation->ActorTransform = PCGUtilsSplineHelpers::ResolveActorTransformForSpline(
		InContext, SplineData, bConvertWorldToLocal);
	Operation->bIsValid = true;
	return Operation;
}

bool FPCGUtilsDynMeshSplineDeformOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	// Deformation moves vertices without changing connectivity.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	if (!bIsValid)
	{
		// Spline resolution already failed and logged at capture time; pass the mesh through untouched.
		return true;
	}

	FPCGUtilsMeshTargetHandle Handle = FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(
		Invocation, EPCGUtilsMeshTargetPreparation::FullMeshCopy);
	if (!Handle.IsValid())
	{
		return false;
	}

	if (!Handle.IsEmptySelectionNoOp())
	{
		DeformMesh(Handle, this, Invocation.Context);
	}

	// Composites straight back into Invocation.MeshData - CreateTargetInPlace adopted it as the base mesh.
	FPCGUtilsMeshTargetFunctions::RestoreVertexPositions(Handle, SelectionBlend);

	if (bRecomputeNormals)
	{
		if (Handle.IsSelection())
		{
			FPCGUtilsMeshTargetFunctions::RecomputeSelectionAffectedNormals(Handle);
		}
		else
		{
			UGeometryScriptLibrary_MeshNormalsFunctions::SetPerVertexNormals(Handle.GetTargetMesh());
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
