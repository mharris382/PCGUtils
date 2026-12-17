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
 * point's frame and added to its position. Unreal is left-handed: for a path running along +X (Z up), right is +Y,
 * so a profile point with positive Y lands on the +Y side, the right of travel seen from above.
 *
 * Corners: ECornerMode::Mitre places the cross-section at a corner on the bisector plane of the two directions that
 * meet there and stretches it by 1 / cos(turn / 2) along the turn direction (the in-plane axis square to the
 * bisector), so the cross-section measured square to each leg keeps its size. The stretch is clamped to MitreLimit.
 * This is the same construction as the engine's FGeneralizedCylinderGenerator (GeometryCore SweepGenerator.cpp,
 * MiterLimit), which cannot be used directly here because it owns its own topology, frames and UVs.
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
		/**
		 * True when the tangents were derived from the points (DeriveTangents), not given by a spline or read from
		 * attributes. Only derived tangents are made sharp at corners (see FSweepOptions::SharpAngleThreshold).
		 */
		bool bTangentsDerived = false;

		/** Segments between consecutive points, plus the closing one when closed. */
		int32 NumSegments() const { return Points.Num() < 2 ? 0 : (bClosed ? Points.Num() : Points.Num() - 1); }
	};

	enum class EOrientation : uint8
	{
		/** Forward follows the path's tangent; the point's up axis only rolls the frame. */
		FollowPath,
		/** The point's rotation is used as it is: its X axis is forward. */
		PointRotation,
		/**
		 * Forward follows the path's tangent; each frame is the previous one turned by the smallest rotation that
		 * takes the previous forward to this one (parallel transport). Only the first point's up axis is read, to set
		 * the starting roll. On a closed path the roll left over at the seam is spread evenly along the path.
		 */
		MinimumTwist
	};

	/** True for the orientations whose forward follows the path's tangent: Follow Path and Minimum Twist. */
	PCGKITCHENDYNMESH_API bool FollowsTangent(EOrientation Orientation);

	/** The source mesh's axis that runs along the path. Y maps (Y, -X, Z) to (forward, right, up); Z maps (Z, Y, -X). */
	enum class EForwardAxis : uint8 { X, Y, Z };

	/** How the cross-section is placed where the path's direction turns. */
	enum class ECornerMode : uint8
	{
		/** The cross-section is square to the bisector and keeps its size, so thick shapes thin out at corners. */
		Legacy,
		/** The cross-section lies on the bisector plane, stretched by 1 / cos(turn / 2): constant width on both legs. */
		Mitre
	};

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
		/** Corner handling. Mitre applies to Follow Path and Minimum Twist; Point Rotation frames are used as given. */
		ECornerMode CornerMode = ECornerMode::Legacy;
		/** Largest stretch a mitred corner may get (1 / cos(turn / 2)); sharper corners are stretched by this and thin out. */
		double MitreLimit = 4.0;
		/**
		 * Degrees. With bUseTangents on and tangents derived from the points, a point where the path turns by at least
		 * this much (between the incoming and outgoing chords) is made a corner: the path runs straight into and out of
		 * it instead of curving round it, and it is mitred. Mitre mode only.
		 */
		double SharpAngleThreshold = 60.0;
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

		/**
		 * Indexed by output vertex ID: where along the path the vertex sits, as path point index plus the fraction
		 * to the next point (2.25 is a quarter of the way from point 2 to point 3; on a closed path the last segment
		 * runs up to the point count, which is point 0 again). Negative for an ID that is not a swept vertex.
		 */
		TArray<float> VertexPathKeys;

		/** Mitre mode: corners whose mitre ratio was more than MitreLimit, so their stretch was clamped. */
		int32 ClampedCorners = 0;
		/** The first such corner's path point index, and the ratio it would have needed. */
		int32 FirstClampedPoint = INDEX_NONE;
		double FirstClampedRatio = 1.0;
	};

	/** Fills ArriveTangent and LeaveTangent from the neighbours (Catmull-Rom, the spline's auto tangent). Sets bTangentsDerived. */
	PCGKITCHENDYNMESH_API void DeriveTangents(FPath& Path);

	/** One corner's mitre: the stretch axis (unit, square to the bisector, in the cross-section plane) and its scale. */
	struct FCornerMitre
	{
		FVector Axis = FVector::ZeroVector;
		/** Applied stretch: Ratio clamped to MitreLimit. 1 means no stretch. */
		double Scale = 1.0;
		/** The stretch an exact mitre needs, 1 / cos(turn / 2). */
		double Ratio = 1.0;
	};

	/** True when Options mitre corners: Mitre mode with Follow Path or Minimum Twist orientation. */
	PCGKITCHENDYNMESH_API bool UsesMitre(const FSweepOptions& Options);

	/**
	 * Mitre mode with tangents on: makes derived tangents sharp at points that turn by at least SharpAngleThreshold
	 * (arrive = incoming chord, leave = outgoing chord). Does nothing in other cases.
	 */
	PCGKITCHENDYNMESH_API void SharpenCorners(FPath& Path, const FSweepOptions& Options);

	/** One mitre per path point (Scale 1 at ends and straight points). Empty unless UsesMitre(Options). */
	PCGKITCHENDYNMESH_API TArray<FCornerMitre> ComputeCornerMitres(const FPath& Path, const FSweepOptions& Options);

	/** One frame per path point: the rotation every cross-section at that point uses. */
	PCGKITCHENDYNMESH_API TArray<FQuat> ComputePointFrames(const FPath& Path, const FSweepOptions& Options);

	struct FSegmentSample
	{
		FVector Position = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		FVector2D Scale = FVector2D(1.0, 1.0);
		/** Mitre stretch applied after rotation: offsets are scaled by MitreScale along MitreAxis. */
		FVector MitreAxis = FVector::ZeroVector;
		double MitreScale = 1.0;
	};

	/**
	 * Position, rotation and cross-section scale at T (0 to 1) along a segment. T 0 and 1 give the point frames exactly,
	 * with the point's mitre when Mitres is given.
	 */
	PCGKITCHENDYNMESH_API FSegmentSample EvaluateSegment(const FPath& Path, TConstArrayView<FQuat> Frames, int32 Segment,
		double T, const FSweepOptions& Options, TConstArrayView<FCornerMitre> Mitres = {});

	/** Where a cross-section offset (Right, Up) lands for a sample: rotated, scaled, then mitre-stretched. */
	PCGKITCHENDYNMESH_API FVector PlaceOffset(const FSegmentSample& Sample, const FVector2D& Offset);

	/** Sweeps Profile (Y, Z per point) along Path into OutMesh. False, with the reason, when the input cannot be swept. */
	PCGKITCHENDYNMESH_API bool BuildProfileSweep(const FPath& Path, TConstArrayView<FVector2D> Profile, const FProfileOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError);

	/**
	 * Stretches one copy of a mesh over each segment of Path. GetSegmentSource returns the mesh for a segment (the same
	 * pointer for every segment when the mesh does not change; it is analysed once). False, with the reason, when a
	 * mesh cannot be used.
	 */
	PCGKITCHENDYNMESH_API bool BuildMeshSweep(const FPath& Path,
		TFunctionRef<const UE::Geometry::FDynamicMesh3*(int32 Segment)> GetSegmentSource, const FMeshOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FSweepResult& OutResult, FText& OutError);

	/** Maps a source-mesh position into the X-forward sweep space for ForwardAxis, and back. */
	PCGKITCHENDYNMESH_API FVector ToForwardSpace(const FVector& Position, EForwardAxis ForwardAxis);
	PCGKITCHENDYNMESH_API FVector FromForwardSpace(const FVector& Position, EForwardAxis ForwardAxis);
}
