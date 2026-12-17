// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "FrameTypes.h"
#include "IndexTypes.h"

/**
 * Filling the flat area between a mesh rim and the closed paths offset from it, ring by ring.
 *
 * The rim is the boundary of a selected area (its outline plus the outline of every hole in it). The paths are what a
 * path offset made from that boundary, in levels: level 0 nearest the rim, level 1 offset again from level 0, and so
 * on. An offset does not keep a correspondence with what it was made from: it adds and drops corners, and one outline
 * can come back as two. So nothing here pairs points. Each ring (the area between one level and the next) is filled
 * with a constrained Delaunay triangulation of exactly the two levels' points, with both levels' edges kept as
 * edges. That gives what a careful hand would: every edge joins two points that can see each other across the ring,
 * no edge crosses a path or another edge, short edges are preferred, and no point is added.
 *
 * Which side of a loop is filled is decided by crossing parity (a point is in a ring when a ray from it crosses the
 * two levels' loops an odd number of times), so it does not matter which way any loop winds, how many loops a level
 * has, or whether the paths lie inside the rim (an inset) or around it (an outset).
 *
 * Like PCGUtilsDynMeshRimToPath, this layer knows nothing about PCG and only needs GeometryCore.
 */
namespace PCGUtilsDynMeshPathRings
{
	/** The closed loops of one level. Points in order round each loop, the first not repeated at the end. */
	struct FLevel
	{
		TArray<TArray<FVector3d>> Loops;
	};

	struct FInput
	{
		/** Level 0: the rim. */
		FLevel Rim;
		/** The path levels, nearest the rim first. May be empty (then only Fill Inside does anything). */
		TArray<FLevel> Levels;
		/** The plane everything is flattened onto to triangulate. Points keep their own 3D positions in the result. */
		UE::Geometry::FFrame3d Frame;
		/** Also fill the area inside the innermost level (for an outset, inside the rim). */
		bool bFillInside = true;
		/** Points of one level closer than this are one point. */
		double Tolerance = 1.e-4;
	};

	/** Where a result point came from. */
	struct FPointSource
	{
		/** 0 for the rim, 1 + index into FInput::Levels for a path level. */
		int32 Level = 0;
		int32 Loop = 0;
		int32 Index = 0;
	};

	struct FOutput
	{
		/** Every point used, rim first. */
		TArray<FVector3d> Points;
		TArray<FPointSource> Sources;
		/** Indices into Points. Winding is whatever the triangulation gave; orient against a normal before use. */
		TArray<UE::Geometry::FIndex3i> Triangles;
		/** Per triangle: the ring it belongs to (0 = between the rim and level 0), or the level count for the inside fill. */
		TArray<int32> TriangleRing;
		/** The levels grow away from the rim rather than into it: the inside fill covers the rim's area. */
		bool bOutward = false;
		/** Why Build returned false: which ring could not be triangulated. */
		FString Error;

		int32 NumRimPoints = 0;
	};

	/**
	 * Triangulates every ring and, with Fill Inside, the innermost area. Returns false with Error set, and no
	 * triangles, when a ring cannot be filled: its loops cross each other or themselves on the plane.
	 */
	PCGKITCHENDYNMESH_API bool Build(const FInput& Input, FOutput& Output);

	/** Flattens loops onto a frame's plane. */
	PCGKITCHENDYNMESH_API void ProjectLoops(const UE::Geometry::FFrame3d& Frame, TConstArrayView<TArray<FVector3d>> Loops,
		TArray<TArray<FVector2d>>& OutLoops);

	/** True when a ray from Point crosses Loops an odd number of times: inside an outline and not inside a hole. */
	PCGKITCHENDYNMESH_API bool IsInsideLoops(const FVector2d& Point, TConstArrayView<TArray<FVector2d>> Loops);

	/** The share of Points (0 to 1) that IsInsideLoops. 0 for no points. */
	PCGKITCHENDYNMESH_API double FractionInside(TConstArrayView<TArray<FVector2d>> Points, TConstArrayView<TArray<FVector2d>> Loops);
}
