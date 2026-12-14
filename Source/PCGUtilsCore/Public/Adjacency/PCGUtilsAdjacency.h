// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"

/**
 * Which elements touch which: one domain's connectivity, exported once as flat arrays so the neighbourhood algorithms
 * below are written once for every domain (mesh vertices, voxel cells, Geometry Collection bones, clusters).
 *
 * Elements are 0 to Num() - 1. What an element is, and what "touch" means, is the exporter's business (a mesh vertex
 * and a shared edge; a voxel cell and 6, 18 or 26 neighbours). An element may have no neighbours. The graph is
 * expected to be symmetric: when A lists B, B lists A.
 *
 * Exporters: PCGUtilsDynMeshAdjacency (PCGUtilsDynMeshCore), PCGVoxel::BuildCellAdjacency (PCGUtilsVoxel).
 */
struct PCGUTILSCORE_API FPCGUtilsAdjacency
{
	/** Num() + 1 entries: element E's neighbours are Neighbours[Offsets[E]] up to Neighbours[Offsets[E + 1] - 1]. */
	TArray<int32> Offsets;
	TArray<int32> Neighbours;

	/**
	 * Optional, one bit per element: the element lies on the edge of its domain (a voxel cell with an empty cell next
	 * to it). Empty when the exporter does not say. Only read by Contract's From Boundary option.
	 */
	TBitArray<> Boundary;

	int32 Num() const { return FMath::Max(Offsets.Num() - 1, 0); }

	TConstArrayView<int32> NeighboursOf(int32 Element) const
	{
		return TConstArrayView<int32>(Neighbours.GetData() + Offsets[Element], Offsets[Element + 1] - Offsets[Element]);
	}

	void Reset();

	/**
	 * Builds the graph from undirected pairs. Each pair (A, B) makes A a neighbour of B and B of A, so list each pair
	 * once. Neighbours of an element keep the order their pairs came in. Pairs must name elements below NumElements.
	 */
	void BuildFromPairs(int32 NumElements, TConstArrayView<FIntPoint> Pairs);
};

namespace PCGUtilsAdjacencyOps
{
	/**
	 * Called once per step with the elements the step would change (added by Expand, removed by Contract), sorted. It
	 * may remove entries: only what is left changes. Step counts from 0.
	 */
	using FStepFilter = TFunction<void(int32 Step, TArray<int32>& InOutChanged)>;

	/**
	 * Grows a selection: each step selects every unselected element with a selected neighbour. Stops early when a step
	 * changes nothing. InOutSelected has one bit per element. Returns the number of steps that changed something.
	 */
	PCGUTILSCORE_API int32 Expand(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
		const FStepFilter& StepFilter = nullptr);

	/**
	 * Shrinks a selection: each step deselects every selected element with an unselected neighbour. With
	 * bFromBoundary, a selected element the graph marks as Boundary is deselected too, so a selection that covers a
	 * whole domain still shrinks from the domain's edge. Returns the number of steps that changed something.
	 */
	PCGUTILSCORE_API int32 Contract(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
		bool bFromBoundary = false, const FStepFilter& StepFilter = nullptr);

	/**
	 * Labels connected parts: OutComponent gets one entry per element. Parts are numbered from 0 by their lowest
	 * element, so the numbering does not depend on how the graph was walked. Returns the number of parts.
	 */
	PCGUTILSCORE_API int32 LabelComponents(const FPCGUtilsAdjacency& Adjacency, TArray<int32>& OutComponent);
}
