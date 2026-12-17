// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class FGeometryCollection;

/**
 * Fracture seams of a Geometry Collection as a graph: the edges where a piece's original (exterior) surface meets a
 * surface a cut made (interior). Shared by GC | Seams To Paths and GC | Seams To Cluster, which only differ in how
 * they write the graph out.
 *
 * A seam edge is found per piece, on the collection's own faces:
 *   - the piece's corners are welded by position first (WeldTolerance), because the collection stores a corner on a
 *     hard normal or UV seam as several vertices, and the two surfaces never share one;
 *   - an edge with an exterior face and an interior face is a seam;
 *   - so is an edge with exactly one exterior face whose two ends both touch an interior face. That covers a cut
 *     whose faces are triangulated differently along the rim, where no single edge is shared.
 * An unfractured piece has no interior faces, so it has no seams: this never returns a mesh's own outline.
 *
 * By default every piece keeps its own seams, so the seam between two touching pieces appears twice, once per piece.
 * With bMergeCoincident the pieces' seams are welded together in collection space (MergeTolerance) and an edge both
 * pieces have becomes one edge owned by both. Merging joins seams that coincide; it does not find the centre line of
 * a gap between pieces that have moved apart.
 */
namespace PCGUtilsGeometryCollectionSeams
{
	struct FOptions
	{
		/** Corners of one piece closer than this (cm, bone space) are one seam vertex. */
		double WeldTolerance = 0.001;
		/** Ignore faces the collection marks hidden. */
		bool bVisibleFacesOnly = true;
		/** Weld the seams of different pieces together where they coincide. */
		bool bMergeCoincident = false;
		/** Seam vertices of different pieces closer than this (cm, collection space) are one vertex when merging. */
		double MergeTolerance = 0.1;
	};

	struct FGraph
	{
		/** Seam vertices, in collection space. */
		TArray<FVector> Positions;
		/** Unit normal of the exterior surface at each vertex (the mean over its seam edges). Zero if it cancelled out. */
		TArray<FVector> Normals;
		/** The lowest bone that owns each vertex, and how many bones own it (1 unless merged). */
		TArray<int32> VertexBone;
		TArray<int32> VertexBoneCount;

		/** Seam edges as vertex pairs, each once. */
		TArray<FIntPoint> Edges;
		/** Unit normal of the exterior surface along each edge. */
		TArray<FVector> EdgeNormals;
		/** The lowest bone that owns each edge, the next lowest (INDEX_NONE if one owner) and the number of owners. */
		TArray<int32> EdgeBone;
		TArray<int32> EdgeOtherBone;
		TArray<int32> EdgeBoneCount;

		bool IsEmpty() const { return Edges.IsEmpty(); }
	};

	/**
	 * Builds the seam graph of Pieces (bone indices of pieces; others are skipped). GlobalTransforms is
	 * ComputeGlobalTransforms of the collection. The result is in a fixed order for the same input.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void Build(const FGeometryCollection& Collection, TConstArrayView<int32> Pieces,
		TConstArrayView<FTransform> GlobalTransforms, const FOptions& Options, FGraph& OutGraph);

	/** A run of seam edges that does not branch and has the same owners all along. */
	struct FPath
	{
		/** Graph vertices in order. A closed path does not repeat its first vertex. */
		TArray<int32> Vertices;
		bool bClosed = false;
		int32 Bone = INDEX_NONE;
		int32 OtherBone = INDEX_NONE;
		int32 BoneCount = 0;
	};

	/**
	 * Splits the graph into paths: chains between vertices where the seam branches or ends, and closed loops. A chain
	 * is also cut where its owners change, so every path has one set of owners. Every edge is in exactly one path; a
	 * junction vertex is in every path that meets it.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void SplitIntoPaths(const FGraph& Graph, TArray<FPath>& OutPaths);
}
