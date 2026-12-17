// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Adjacency/PCGUtilsAdjacency.h"

namespace UE::Geometry { class FDynamicMesh3; }

/** A mesh's connectivity as the shared neighbour graph (FPCGUtilsAdjacency), for the algorithms in PCGUtilsAdjacencyOps. */
namespace PCGUtilsDynMeshAdjacency
{
	/**
	 * Vertices joined by an edge. Element E is vertex id E, so the graph has Mesh.MaxVertexID() elements; an id that
	 * is not a vertex has no neighbours. Boundary is not filled.
	 */
	PCGKITCHENDYNMESHCORE_API void BuildVertexAdjacency(const UE::Geometry::FDynamicMesh3& Mesh, FPCGUtilsAdjacency& OutAdjacency);
}
