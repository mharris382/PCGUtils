#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsFittingDetails.h"

namespace UE::Geometry { class FDynamicMesh3; }

class UPCGDynamicMeshData;
struct FPCGContext;

/**
 * Small shared helper for PCGUtilsDynMesh nodes that need to relate PCG-authored world-space geometry (points,
 * directions) to a Dynamic Mesh's own coordinate space. Mirrors PCGUtilsSplineHelpers::ResolveActorTransformForSpline
 * - not a general transform framework.
 */
namespace PCGUtilsDynMeshSpaceHelpers
{
	/**
	 * Resolves the PCG target actor's world transform, for converting between world space and the coordinate
	 * space Dynamic Mesh data is expected to be in - matching the established PCGDynMeshActorSpaceTransform /
	 * PCGUtilsSplineHelpers convention (Dynamic Mesh data defaults to target-actor-local space).
	 *
	 * If bConvertToLocalSpace is false, returns FTransform::Identity (callers should then treat world-space
	 * geometry as already being in the mesh's coordinate space). If true but no target actor can be resolved,
	 * logs a warning and also returns Identity, so callers degrade gracefully rather than producing garbage output.
	 *
	 * Callers apply the returned transform themselves, in whichever direction their computation needs:
	 *   - mesh-local position -> world:        ActorTransform.TransformPosition(LocalPos)
	 *   - world position -> mesh-local:         ActorTransform.InverseTransformPosition(WorldPos)
	 *   - world direction -> mesh-local:        ActorTransform.InverseTransformVectorNoScale(WorldDir)
	 */
	PCGKITCHENDYNMESHCORE_API FTransform ResolveMeshActorTransform(
		FPCGContext* Context, const UPCGDynamicMeshData* MeshData, bool bConvertToLocalSpace);
	/** Exact source-local -> world -> destination-local conversion, including shear between rotated nonuniform frames.
	 * Does not collapse the two frames into FTransform::GetRelativeTransform or FTransform::Inverse.
	 * Transforms normals by inverse transpose, tangents as vectors, and corrects reflected triangle winding. */
	PCGKITCHENDYNMESHCORE_API void TransformMeshBetweenSpaces(
		UE::Geometry::FDynamicMesh3& Mesh, const FTransform& SourceToWorld, const FTransform& DestinationToWorld);

	/** Transform a surface normal correctly under nonuniform scale (unlike TransformVectorNoScale). */
	PCGKITCHENDYNMESHCORE_API FVector TransformNormalToWorld(const FTransform& MeshToWorld, const FVector& Normal);

	/** Apply position and normal/tangent conversion, retaining a unit-scale orthonormal point frame. */
	PCGKITCHENDYNMESHCORE_API FTransform TransformSurfaceFrameToWorld(
		const FTransform& MeshToWorld, const FVector& Position, const FVector& Normal, const FVector& Tangent);

	/**
	 * A frame at the centre of Mesh's bounds with the mesh's own axes: what the DynMesh Local space of Array, Mirror
	 * and the modifiers means. Identity for a null or empty mesh.
	 */
	PCGKITCHENDYNMESHCORE_API FTransform BoundsCentreFrame(const UE::Geometry::FDynamicMesh3* Mesh);
	PCGKITCHENDYNMESHCORE_API FTransform BoundsCentreFrame(const UPCGDynamicMeshData* MeshData);

	/** The bounds of Mesh's vertices in Frame's coordinates (Frame maps its coordinates to the mesh's). Invalid for an empty mesh. */
	PCGKITCHENDYNMESHCORE_API FBox ComputeBoundsInFrame(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& Frame);

	/**
	 * The normal of an axis plane of Frame (AxisNormalInFrame is +-X, +-Y or +-Z in Frame's coordinates) in the
	 * coordinates Frame maps to. By inverse transpose an axis normal stays that axis, rotated, with its sign flipped by
	 * a negative scale on it; a zero scale still leaves the axis, so no case is degenerate. Unit length.
	 */
	PCGKITCHENDYNMESHCORE_API FVector AxisNormalOutOfFrame(const FTransform& Frame, const FVector& AxisNormalInFrame);

	/**
	 * Where a Bounds Relative plane crosses Bounds along Axis (0, 1 or 2): Min, Center and Max are those faces of the
	 * box, Pivot is 0 (the origin of the frame the box is measured in), Custom is CustomValue along the box (0 min, 1 max).
	 * An invalid (empty) box gives 0. The one anchor rule of DynMesh | Mirror and DynMesh | Plane Slice (2026-12-18).
	 */
	PCGKITCHENDYNMESHCORE_API double BoundsAnchorCoordinate(const FBox& Bounds, int32 Axis, EPCGUtilsJustifyFrom Anchor, double CustomValue);

}
