// Copyright Max Harris

#include "Voxel/PCGVoxelAdjacency.h"

#include "Voxel/PCGVoxelIslands.h"

void PCGVoxel::BuildCellAdjacency(const FPCGVoxelGrid& Grid, EPCGVoxelConnectivity Connectivity, FPCGUtilsAdjacency& OutAdjacency)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGVoxel::BuildCellAdjacency);
	const int32 NumCells = Grid.NumCells();
	const TArray<FIntVector> Steps = HalfNeighbourSteps(Connectivity);
	const int32 FullDegree = Steps.Num() * 2;

	TArray<FIntPoint> Pairs;
	Pairs.Reserve(static_cast<int64>(NumCells) * Steps.Num() < MAX_int32 ? NumCells * Steps.Num() : 0);
	for (int32 Cell = 0; Cell < NumCells; ++Cell)
	{
		const FIntVector& C = Grid.Cells[Cell];
		for (const FIntVector& Step : Steps)
		{
			const int32 Other = Grid.FindCellIndex(C + Step);
			if (Other != INDEX_NONE)
			{
				Pairs.Emplace(Cell, Other);
			}
		}
	}
	OutAdjacency.BuildFromPairs(NumCells, Pairs);

	OutAdjacency.Boundary.Init(false, NumCells);
	for (int32 Cell = 0; Cell < NumCells; ++Cell)
	{
		if (OutAdjacency.NeighboursOf(Cell).Num() < FullDegree)
		{
			OutAdjacency.Boundary[Cell] = true;
		}
	}
}
