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
struct PCGKITCHENCORE_API FPCGUtilsAdjacency
{
	/** Num() + 1 entries: element E's neighbours are Neighbours[Offsets[E]] up to Neighbours[Offsets[E + 1] - 1]. */
	TArray<int32> Offsets;
	TArray<int32> Neighbours;

	/**
	 * Optional, one bit per element: the element lies on the edge of its domain (a voxel cell with an empty cell next
	 * to it). Empty when the exporter does not say. Only read by Contract's From Boundary option.
	 */
	TBitArray<> Boundary;

	/**
	 * Optional, one entry per entry of Neighbours: the length of that connection (a seam edge's length, the distance
	 * between two cell centres). Empty when the exporter gives none; every connection then counts as 1.
	 */
	TArray<double> Lengths;

	int32 Num() const { return FMath::Max(Offsets.Num() - 1, 0); }

	bool HasLengths() const { return Lengths.Num() == Neighbours.Num() && !Neighbours.IsEmpty(); }

	/** The length of the connection at Slot (an index into Neighbours); 1 when the graph has no lengths. */
	double LengthAt(int32 Slot) const { return Lengths.Num() == Neighbours.Num() ? Lengths[Slot] : 1.0; }

	TConstArrayView<int32> NeighboursOf(int32 Element) const
	{
		return TConstArrayView<int32>(Neighbours.GetData() + Offsets[Element], Offsets[Element + 1] - Offsets[Element]);
	}

	void Reset();

	/**
	 * Builds the graph from undirected pairs. Each pair (A, B) makes A a neighbour of B and B of A, so list each pair
	 * once. Neighbours of an element keep the order their pairs came in. Pairs must name elements below NumElements.
	 * PairLengths, when given, has one length per pair and fills Lengths.
	 */
	void BuildFromPairs(int32 NumElements, TConstArrayView<FIntPoint> Pairs, TConstArrayView<double> PairLengths = TConstArrayView<double>());
};

/** A run of elements joined end to end, from SplitIntoChains. */
struct FPCGUtilsAdjacencyChain
{
	/** The elements in order. A closed chain does not repeat its first element at the end. */
	TArray<int32> Elements;
	/** The last element connects back to the first. */
	bool bClosed = false;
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
	PCGKITCHENCORE_API int32 Expand(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
		const FStepFilter& StepFilter = nullptr);

	/**
	 * Shrinks a selection: each step deselects every selected element with an unselected neighbour. With
	 * bFromBoundary, a selected element the graph marks as Boundary is deselected too, so a selection that covers a
	 * whole domain still shrinks from the domain's edge. Returns the number of steps that changed something.
	 */
	PCGKITCHENCORE_API int32 Contract(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
		bool bFromBoundary = false, const FStepFilter& StepFilter = nullptr);

	/**
	 * Labels connected parts: OutComponent gets one entry per element. Parts are numbered from 0 by their lowest
	 * element, so the numbering does not depend on how the graph was walked. Returns the number of parts.
	 */
	PCGKITCHENCORE_API int32 LabelComponents(const FPCGUtilsAdjacency& Adjacency, TArray<int32>& OutComponent);

	/** The elements of each part, in element order, from LabelComponents' output. */
	PCGKITCHENCORE_API void GroupByComponent(TConstArrayView<int32> Component, int32 NumComponents, TArray<TArray<int32>>& OutGroups);

	/**
	 * Splits the graph into chains: runs of connections that do not branch. A chain ends at an element with one
	 * connection or with three or more (a junction); a junction is the end of every chain that meets it. A ring with no
	 * junction becomes one closed chain. Every connection is in exactly one chain.
	 *
	 * The order is fixed: chains that start at an end or a junction come first, by starting element and then by the
	 * order of its neighbours; rings follow, each starting at its lowest element and leaving it towards its first
	 * neighbour. Elements with no connections are in no chain.
	 */
	PCGKITCHENCORE_API void SplitIntoChains(const FPCGUtilsAdjacency& Adjacency, TArray<FPCGUtilsAdjacencyChain>& OutChains);

	/**
	 * The shortest distance from any seed to every element, along connections, using the graph's Lengths (1 per
	 * connection without them). OutDistance gets one entry per element; an element further than MaxDistance, or not
	 * connected to a seed, gets -1. MaxDistance below 0 means no limit. OutNearestSeed, when given, gets the seed each
	 * element was reached from (INDEX_NONE where the distance is -1); equal distances keep the lower seed.
	 */
	PCGKITCHENCORE_API void DistanceFromSeeds(const FPCGUtilsAdjacency& Adjacency, TConstArrayView<int32> Seeds, double MaxDistance,
		TArray<double>& OutDistance, TArray<int32>* OutNearestSeed = nullptr);
}
