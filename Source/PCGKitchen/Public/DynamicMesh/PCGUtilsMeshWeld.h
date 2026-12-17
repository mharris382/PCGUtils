// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "VectorTypes.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

/**
 * Welding vertices of an FDynamicMesh3 without losing triangles or attributes. No PCG or UObject dependency.
 *
 * A weld is given as clusters: each is a set of vertices that become one vertex at one position. Merge by Distance
 * builds its clusters from proximity (BuildDistanceClusters); Merge at First / Last / Center build theirs from groups
 * the caller supplies. Both go through MergeClusters.
 *
 * How MergeClusters works, and why it cannot leave a hole: every vertex of a cluster is first moved to the cluster's
 * position, then each is welded to the kept vertex with FDynamicMesh3::MergeVertices, which resolves as an edge
 * collapse, a boundary edge weld or a bowtie and carries UVs, normals, colors, material and PolyGroup IDs along. A
 * weld FDynamicMesh3 cannot represent (it would put three triangles on one edge, or two triangles on the same three
 * vertices) is refused by the mesh and leaves it unchanged, so those vertices stay separate but coincident: the surface
 * is closed to the eye, and is reported in FResult::UnmergedVertices. No triangle is ever removed and re-added.
 */
namespace PCGUtilsMeshWeld
{
	/** Vertices that become one vertex. */
	struct FCluster
	{
		/** Every vertex of the cluster, the kept one included. Order has no meaning here. */
		TArray<int32> Vertices;

		/** The vertex ID that survives. Must be one of Vertices. */
		int32 KeepVertex = INDEX_NONE;

		/** Where the surviving vertex ends up. */
		FVector3d Position = FVector3d::Zero();
	};

	struct FOptions
	{
		/** Set the primary vertex color of each welded vertex to the average over its cluster. Off: the kept vertex's colors stay. */
		bool bAverageColors = false;
	};

	struct FResult
	{
		/** Clusters with at least two valid vertices. */
		int32 Clusters = 0;

		/** Vertices removed from the mesh (welded into their cluster's kept vertex). */
		int32 MergedVertices = 0;

		/**
		 * Vertices moved onto their cluster's position but left as separate vertices, because welding them would make
		 * an edge with three triangles or a duplicate triangle.
		 */
		int32 UnmergedVertices = 0;

		/** Vertices listed in more than one cluster; each was welded with the first cluster that listed it. */
		int32 SharedVertices = 0;

		/** Vertex IDs listed in a cluster that are not vertices of the mesh. They were skipped. */
		int32 InvalidVertices = 0;
	};

	/**
	 * Groups vertices closer than Distance (chained: A near B and B near C puts all three together), among Candidates
	 * when given. Each cluster keeps its lowest vertex ID, at the cluster centroid (bAveragePosition) or at that
	 * vertex's own position. Only clusters of two or more vertices are returned.
	 */
	PCGKITCHEN_API void BuildDistanceClusters(const UE::Geometry::FDynamicMesh3& Mesh, double Distance,
		const TSet<int32>* Candidates, bool bAveragePosition, TArray<FCluster>& OutClusters);

	/** Welds every cluster. See the namespace comment for what happens to welds the mesh cannot represent. */
	PCGKITCHEN_API FResult MergeClusters(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<FCluster> Clusters,
		const FOptions& Options = FOptions());
}
