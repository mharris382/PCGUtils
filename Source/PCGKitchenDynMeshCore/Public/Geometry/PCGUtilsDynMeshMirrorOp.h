// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "MathUtil.h"

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * The one Mirror implementation for meshes (2026-12-18). DynMesh | Mirror and the Mirror modifier both work out their
 * plane or planes and hand them here; nothing else in the plugin cuts and mirrors a mesh.
 *
 * Everything in this file works on plain values and an FDynamicMesh3: no UObject, no PCG context, no game thread. It
 * may run on a worker thread for several meshes at once.
 */

/** One mirror plane in the mesh's coordinates. */
struct FPCGUtilsDynMeshMirrorPlane
{
	FVector Origin = FVector::ZeroVector;
	/** Unit length. A plane cut removes the side this points to, unless the options choose otherwise. */
	FVector Normal = FVector::ZAxisVector;
};

/** Which side of a plane a plane cut keeps. */
enum class EPCGUtilsDynMeshMirrorCutSide : uint8
{
	/** The side the plane normal points away from (Geometry Script's ApplyMeshMirror default). */
	AwayFromNormal,
	/** The side the plane normal points to (Geometry Script's Flip Cut Side). */
	TowardNormal,
	/** The side the centre of the mesh's bounds is on, measured for each plane as it is reached (Blender's Clip). */
	BoundsCentre
};

struct FPCGUtilsDynMeshMirrorOptions
{
	/** Cut the mesh at each plane before mirroring across it, so a mesh that straddles the plane does not overlap its mirror. */
	bool bApplyPlaneCut = true;

	/** Plane cut only: the side kept. */
	EPCGUtilsDynMeshMirrorCutSide CutSide = EPCGUtilsDynMeshMirrorCutSide::AwayFromNormal;

	/** Weld the two halves along the plane. */
	bool bWeldAlongPlane = true;

	/**
	 * How far from the plane a vertex may be and still count as on it, for the cut and for the weld. The default is the
	 * one Geometry Script's ApplyMeshMirror uses.
	 */
	double PlaneTolerance = FMathf::ZeroTolerance * 10.0;
};

namespace PCGUtilsDynMeshMirrorOp
{
	//~ Plane maths, shared by meshes, points and paths. Plane is a frame; Axis 0, 1 or 2 picks the plane whose normal is
	//~ that local axis of it. The frame's scale is ignored: a scaled plane is still a plane.

	/** The unit normal of one axis plane of Plane, in the coordinates Plane is in. */
	PCGKITCHENDYNMESHCORE_API FVector AxisPlaneNormal(const FTransform& Plane, int32 Axis);

	/** Signed distance of Point from one axis plane of Plane; positive on the side the normal points to. */
	PCGKITCHENDYNMESHCORE_API double AxisPlaneDistance(const FTransform& Plane, int32 Axis, const FVector& Point);

	/** The reflection across one axis plane of Plane (row-vector convention: a point times the matrix). */
	PCGKITCHENDYNMESHCORE_API FMatrix AxisPlaneReflection(const FTransform& Plane, int32 Axis);

	//~ The mesh.

	/**
	 * Mirrors Mesh across each plane in order, every plane reflecting everything made so far. For each plane: an
	 * optional plane cut, then the mirrored copy is appended and optionally welded along the plane. With one plane,
	 * Cut Side Away From Normal or Toward Normal and the default tolerance this is Geometry Script's ApplyMeshMirror,
	 * vertex for vertex. A plane with a zero normal is skipped.
	 */
	PCGKITCHENDYNMESHCORE_API void Apply(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<FPCGUtilsDynMeshMirrorPlane> Planes,
		const FPCGUtilsDynMeshMirrorOptions& Options);
}
