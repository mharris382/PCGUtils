// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Adjacency/PCGUtilsAdjacency.h"
#include "Voxel/PCGVoxelGrid.h"

namespace PCGVoxel
{
	/**
	 * A voxel set's connectivity as the shared neighbour graph (FPCGUtilsAdjacency), for the algorithms in
	 * PCGUtilsAdjacencyOps. Element E is Grid.Cells[E]; two filled cells are neighbours when they touch under
	 * Connectivity. Empty cells are not in the graph. Boundary is filled: a cell with an empty cell among the
	 * neighbours Connectivity gives it.
	 */
	PCGKITCHENVOXEL_API void BuildCellAdjacency(const FPCGVoxelGrid& Grid, EPCGVoxelConnectivity Connectivity, FPCGUtilsAdjacency& OutAdjacency);
}
