// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Sweeps geometry along a path: the geometry behind DynMesh | Extrude Along Path. No PCG or UObject dependency.
 *
 * Two sweeps share one path model:
 *   - BuildProfileSweep: a 2D profile (Y/Z) placed at every path point and bridged with quads, like Blender's
 *     Curve to Mesh.
 *   - BuildMeshSweep: one copy of a mesh per path segment, its bounds along the forward axis stretched from the
 *     segment's start to its end, its middle vertices bent by the segment's curve, interior faces removed and the
 *     copies welded together.
 *
 * Coordinates: the path frame is X forward, Y right, Z up, so a cross-section offset (0, Right, Up) is rotated by a
 * point's frame and added to its position.
 */
namespace PCGUtilsDynMeshPathSweep
{
	struct FPathPoint
	{
		FVector Position = FVector::ZeroVector;
		/** Spline-style tangents (derivative with respect to the segment parameter, 0 to 1). */
		FVector ArriveTangent = FVector::ZeroVector;
		FVector LeaveTangent = FVector::ZeroVector;
		/** The point's own rotation. Follow Path uses only its up axis, to roll the frame. */
		FQuat Rotation = FQuat::Identity;
		/** Cross-section multiplier: X scales the right axis (width), Y the up axis (height). */
		FVector2D Scale = FVector2D(1.0, 1.0);
	};

	struct FPath
	{
		TArray<FPathPoint> Points;
		bool bClosed = false;

		/** Segments between consecutive points, plus the closing one when closed. */
		int32 NumSegments() const { return Points.Num() < 2 ? 0 : (bClosed ? Points.Num() : Points.Num() - 1); }
	};

	enum class EOrientation : uint8
	{
		/** Forward follows the path's tangent; the point's up axis only rolls the frame. */
		FollowPath,
		/** The point's rotation is used as it is: its X axis is forward. */
		PointRotation
	};

	/** The source mesh's axis that runs along the path. Y maps (Y, -X, Z) to (forward, right, up); Z maps (Z, Y, -X). */
	enum class EForwardAxis : uint8 { X, Y, Z };

	struct FSweepOptions
	{
		EOrientation Orientation = EOrientation::FollowPath;
		/** On: positions follow the cubic Hermite curve of the tangents, rotation follows its direction. Off: linear. */
		bool bUseTangents = true;
		/** Multiply the cross-section by each point's Scale. */
		bool bUsePointScale = true;
		/**
		 * On: the cross-section's bounds are scaled to Width x Height about its origin (an axis with no extent keeps
		 * its size). Off: Width and Height multiply it.
		 */
		bool bFitToSize = true;
		double Width = 100.0;
		double Height = 100.0;
		/** Close the two ends of an open path. */
		bool bCapEnds = true;
		bool bFlipNormals = false;
		/** Edges sharper than this (degrees) keep split normals: profile edges, and welded seams in a mesh sweep. */
		double HardEdgeAngle = 60.0;
	};

	struct FProfileOptions : FSweepOptions
	{
		bool bProfileClosed = true;
		/** Extra rings evaluated inside each segment, so a curved segment is followed by more than its end points. */
		int32 RingsPerSegment = 0;
		/** UV units per world unit: U runs around the profile, V along the path, both by distance. */
		double UVScale = 0.01;
		int32 MaterialID = 0;
		int32 CapMaterialID = 0;
	};

	struct FMeshOptions : FSweepOptions
	{
		EForwardAxis ForwardAxis = EForwardAxis::X;
		/**
		 * How close to the bounds min / max plane of the forward axis a vertex must be to count as front / back. Also
		 * how close two seam vertices must be (in the fitted cross-section) to count as one point when seams are matched.
		 */
		double PlaneTolerance = 0.1;
	};

	struct FSweepResult
	{
		/** End cap triangles of the output mesh. */
		TArray<int32> CapTriangles;
		/**
		 * Mesh sweep: the vertices of the welded seams between segments. Profile sweep: the ring vertices at the path
		 * points where two segments meet.
		 */
		TArray<int32> SeamVertices;

		/** Mesh sweep: seams whose back and front rings did not match one to one, and were collapsed by nearest position. */
		int32 MismatchedSeams = 0;
		/** The first such seam: the segment whose back ring met the next segment's front ring. */
		int32 FirstMismatchSegment = INDEX_NONE;
		/** Distinct vertex positions on the back ring and on the front ring of the first mismatched seam. */
		int32 FirstMismatchBackCount = 0;
		int32 FirstMismatchFrontCount = 0;

		/** Seam vertices moved together but left separate, because welding them would make a non-manifold edge. */
		int32 UnweldedVertices = 0;
	};

	/** Fills ArriveTangent and LeaveTangent from the neighbours (Catmull-Rom, the spline's auto tangent). */
	PCGUTILSDYNMESH_API void DeriveTangents(FPath& Path);

	/** One frame per path point: the rotation every cross-section at that point uses. */
	PCGUTILSDYNMESH_API TArray<FQuat> ComputePointFrames(const FPath& Path, const FSweepOptions& Options);

	struct FSegmentSample
	{
		FVector Position = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		FVector2D Scale = FVector2D(1.0, 1.0);
	};

	/** Position, rotation and cross-section scale at T (0 to 1) along a segment. T 0 and 1 give the point frames exactly. */
	PCGUTILSDYNMESH_API FSegmentSample EvaluateSegment(const FPath& Path, TConstArrayView<FQuat> Frames, int32 Segment,
		double T, const FSweepOptions& Options);

	/** Sweeps Profile (Y, Z per point) along Path into OutMesh. False, with the reason, when the input cannot be swept. */
	PCGUTILSDYNMESH_API bool BuildProfileSweep(const FPath& Path, TConstArrayView<FVector2D> Profile, const FProfileOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError);

	/**
	 * Stretches one copy of a mesh over each segment of Path. GetSegmentSource returns the mesh for a segment (the same
	 * pointer for every segment when the mesh does not change; it is analysed once). False, with the reason, when a
	 * mesh cannot be used.
	 */
	PCGUTILSDYNMESH_API bool BuildMeshSweep(const FPath& Path,
		TFunctionRef<const UE::Geometry::FDynamicMesh3*(int32 Segment)> GetSegmentSource, const FMeshOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError);

	/** Maps a source-mesh position into the X-forward sweep space for ForwardAxis, and back. */
	PCGUTILSDYNMESH_API FVector ToForwardSpace(const FVector& Position, EForwardAxis ForwardAxis);
	PCGUTILSDYNMESH_API FVector FromForwardSpace(const FVector& Position, EForwardAxis ForwardAxis);
}
