// Copyright Max Harris

#include "Adjacency/PCGUtilsAdjacency.h"

void FPCGUtilsAdjacency::Reset()
{
	Offsets.Reset();
	Neighbours.Reset();
	Boundary.Reset();
}

void FPCGUtilsAdjacency::BuildFromPairs(int32 NumElements, TConstArrayView<FIntPoint> Pairs)
{
	Reset();
	NumElements = FMath::Max(NumElements, 0);
	Offsets.Init(0, NumElements + 1);
	for (const FIntPoint& Pair : Pairs)
	{
		check(Pair.X >= 0 && Pair.X < NumElements && Pair.Y >= 0 && Pair.Y < NumElements);
		++Offsets[Pair.X + 1];
		++Offsets[Pair.Y + 1];
	}
	for (int32 Element = 0; Element < NumElements; ++Element)
	{
		Offsets[Element + 1] += Offsets[Element];
	}

	Neighbours.SetNumUninitialized(Offsets[NumElements]);
	TArray<int32> Next(Offsets.GetData(), NumElements);
	for (const FIntPoint& Pair : Pairs)
	{
		Neighbours[Next[Pair.X]++] = Pair.Y;
		Neighbours[Next[Pair.Y]++] = Pair.X;
	}
}

namespace PCGUtilsAdjacencyOpsPrivate
{
	/** Sizes a selection to the graph: missing bits are unselected, extra bits are dropped. */
	void FitToGraph(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected)
	{
		const int32 Num = Adjacency.Num();
		if (InOutSelected.Num() != Num)
		{
			InOutSelected.SetNum(Num, false);
		}
	}
}

int32 PCGUtilsAdjacencyOps::Expand(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
	const FStepFilter& StepFilter)
{
	PCGUtilsAdjacencyOpsPrivate::FitToGraph(Adjacency, InOutSelected);
	const int32 Num = Adjacency.Num();

	// The elements that may still have an unselected neighbour: everything selected at first, then only what a step added
	// (plus, when a filter held some back, the elements that reached them).
	TArray<int32> Frontier;
	for (TConstSetBitIterator<> It(InOutSelected); It; ++It)
	{
		Frontier.Add(It.GetIndex());
	}

	TBitArray<> Queued(false, Num);
	TArray<int32> Changed;
	int32 ChangedSteps = 0;
	for (int32 Step = 0; Step < Steps && !Frontier.IsEmpty(); ++Step)
	{
		Changed.Reset();
		for (const int32 Element : Frontier)
		{
			for (const int32 Neighbour : Adjacency.NeighboursOf(Element))
			{
				if (!InOutSelected[Neighbour] && !Queued[Neighbour])
				{
					Queued[Neighbour] = true;
					Changed.Add(Neighbour);
				}
			}
		}
		for (const int32 Element : Changed)
		{
			Queued[Element] = false;
		}
		if (Changed.IsEmpty())
		{
			break;
		}

		Changed.Sort();
		if (StepFilter)
		{
			const int32 NumReached = Changed.Num();
			StepFilter(Step, Changed);
			if (Changed.Num() != NumReached)
			{
				// Some reached elements were held back: whoever reached them must be asked again next step.
				for (const int32 Element : Changed)
				{
					InOutSelected[Element] = true;
				}
				TArray<int32> NextFrontier;
				for (const int32 Element : Frontier)
				{
					for (const int32 Neighbour : Adjacency.NeighboursOf(Element))
					{
						if (!InOutSelected[Neighbour])
						{
							NextFrontier.Add(Element);
							break;
						}
					}
				}
				NextFrontier.Append(Changed);
				Frontier = MoveTemp(NextFrontier);
				ChangedSteps += Changed.IsEmpty() ? 0 : 1;
				continue;
			}
		}

		for (const int32 Element : Changed)
		{
			InOutSelected[Element] = true;
		}
		Frontier = Changed;
		++ChangedSteps;
	}
	return ChangedSteps;
}

int32 PCGUtilsAdjacencyOps::Contract(const FPCGUtilsAdjacency& Adjacency, TBitArray<>& InOutSelected, int32 Steps,
	bool bFromBoundary, const FStepFilter& StepFilter)
{
	PCGUtilsAdjacencyOpsPrivate::FitToGraph(Adjacency, InOutSelected);
	const int32 Num = Adjacency.Num();
	const bool bUseBoundary = bFromBoundary && Adjacency.Boundary.Num() == Num;

	TArray<int32> Changed;
	int32 ChangedSteps = 0;
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		Changed.Reset();
		for (TConstSetBitIterator<> It(InOutSelected); It; ++It)
		{
			const int32 Element = It.GetIndex();
			bool bBorder = bUseBoundary && Adjacency.Boundary[Element];
			if (!bBorder)
			{
				for (const int32 Neighbour : Adjacency.NeighboursOf(Element))
				{
					if (!InOutSelected[Neighbour])
					{
						bBorder = true;
						break;
					}
				}
			}
			if (bBorder)
			{
				Changed.Add(Element);
			}
		}
		if (Changed.IsEmpty())
		{
			break;
		}
		if (StepFilter)
		{
			StepFilter(Step, Changed);
		}
		for (const int32 Element : Changed)
		{
			InOutSelected[Element] = false;
		}
		ChangedSteps += Changed.IsEmpty() ? 0 : 1;
	}
	return ChangedSteps;
}

int32 PCGUtilsAdjacencyOps::LabelComponents(const FPCGUtilsAdjacency& Adjacency, TArray<int32>& OutComponent)
{
	const int32 Num = Adjacency.Num();
	OutComponent.Init(INDEX_NONE, Num);
	TArray<int32> Stack;
	int32 NumComponents = 0;
	for (int32 Seed = 0; Seed < Num; ++Seed)
	{
		if (OutComponent[Seed] != INDEX_NONE)
		{
			continue;
		}
		const int32 Component = NumComponents++;
		OutComponent[Seed] = Component;
		Stack.Reset();
		Stack.Add(Seed);
		while (!Stack.IsEmpty())
		{
			const int32 Element = Stack.Pop(EAllowShrinking::No);
			for (const int32 Neighbour : Adjacency.NeighboursOf(Element))
			{
				if (OutComponent[Neighbour] == INDEX_NONE)
				{
					OutComponent[Neighbour] = Component;
					Stack.Add(Neighbour);
				}
			}
		}
	}
	return NumComponents;
}
