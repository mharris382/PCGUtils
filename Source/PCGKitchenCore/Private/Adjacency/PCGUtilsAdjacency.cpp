// Copyright Max Harris

#include "Adjacency/PCGUtilsAdjacency.h"

void FPCGUtilsAdjacency::Reset()
{
	Offsets.Reset();
	Neighbours.Reset();
	Boundary.Reset();
	Lengths.Reset();
}

void FPCGUtilsAdjacency::BuildFromPairs(int32 NumElements, TConstArrayView<FIntPoint> Pairs, TConstArrayView<double> PairLengths)
{
	const bool bLengths = PairLengths.Num() == Pairs.Num() && !Pairs.IsEmpty();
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
	if (bLengths)
	{
		Lengths.SetNumUninitialized(Neighbours.Num());
	}
	for (int32 Index = 0; Index < Pairs.Num(); ++Index)
	{
		const FIntPoint& Pair = Pairs[Index];
		if (bLengths)
		{
			Lengths[Next[Pair.X]] = PairLengths[Index];
			Lengths[Next[Pair.Y]] = PairLengths[Index];
		}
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

void PCGUtilsAdjacencyOps::GroupByComponent(TConstArrayView<int32> Component, int32 NumComponents, TArray<TArray<int32>>& OutGroups)
{
	OutGroups.Reset();
	OutGroups.SetNum(FMath::Max(NumComponents, 0));
	for (int32 Element = 0; Element < Component.Num(); ++Element)
	{
		if (OutGroups.IsValidIndex(Component[Element]))
		{
			OutGroups[Component[Element]].Add(Element);
		}
	}
}

void PCGUtilsAdjacencyOps::SplitIntoChains(const FPCGUtilsAdjacency& Adjacency, TArray<FPCGUtilsAdjacencyChain>& OutChains)
{
	OutChains.Reset();
	const int32 Num = Adjacency.Num();
	// One bit per entry of Neighbours: that connection, seen from that side, has been walked.
	TBitArray<> Used(false, Adjacency.Neighbours.Num());

	// Marks the other side of the connection walked from From to To: the first unused slot of To that names From.
	auto UseReverse = [&Adjacency, &Used](int32 From, int32 To, int32 ForwardSlot)
	{
		for (int32 Slot = Adjacency.Offsets[To]; Slot < Adjacency.Offsets[To + 1]; ++Slot)
		{
			if (Adjacency.Neighbours[Slot] == From && !Used[Slot] && Slot != ForwardSlot)
			{
				Used[Slot] = true;
				return;
			}
		}
	};
	auto Degree = [&Adjacency](int32 Element) { return Adjacency.Offsets[Element + 1] - Adjacency.Offsets[Element]; };

	// Walks from Start through StartSlot until an end, a junction or Start again.
	auto Walk = [&](int32 Start, int32 StartSlot)
	{
		FPCGUtilsAdjacencyChain& Chain = OutChains.AddDefaulted_GetRef();
		Chain.Elements.Add(Start);
		int32 Current = Start;
		int32 Slot = StartSlot;
		while (true)
		{
			const int32 Next = Adjacency.Neighbours[Slot];
			Used[Slot] = true;
			UseReverse(Current, Next, Slot);
			if (Next == Start)
			{
				// Back where it began: a ring, or a loop hanging off a junction (which repeats its start).
				if (Degree(Start) == 2)
				{
					Chain.bClosed = true;
				}
				else
				{
					Chain.Elements.Add(Next);
				}
				return;
			}
			Chain.Elements.Add(Next);
			if (Degree(Next) != 2)
			{
				return;
			}
			// Exactly one other connection leaves Next.
			int32 Onward = INDEX_NONE;
			for (int32 Candidate = Adjacency.Offsets[Next]; Candidate < Adjacency.Offsets[Next + 1]; ++Candidate)
			{
				if (!Used[Candidate])
				{
					Onward = Candidate;
					break;
				}
			}
			if (Onward == INDEX_NONE)
			{
				return;
			}
			Current = Next;
			Slot = Onward;
		}
	};

	for (int32 Element = 0; Element < Num; ++Element)
	{
		if (Degree(Element) == 2)
		{
			continue;
		}
		for (int32 Slot = Adjacency.Offsets[Element]; Slot < Adjacency.Offsets[Element + 1]; ++Slot)
		{
			if (!Used[Slot])
			{
				Walk(Element, Slot);
			}
		}
	}
	// What is left has no end and no junction: rings.
	for (int32 Element = 0; Element < Num; ++Element)
	{
		for (int32 Slot = Adjacency.Offsets[Element]; Slot < Adjacency.Offsets[Element + 1]; ++Slot)
		{
			if (!Used[Slot])
			{
				Walk(Element, Slot);
			}
		}
	}
}

void PCGUtilsAdjacencyOps::DistanceFromSeeds(const FPCGUtilsAdjacency& Adjacency, TConstArrayView<int32> Seeds, double MaxDistance,
	TArray<double>& OutDistance, TArray<int32>* OutNearestSeed)
{
	const int32 Num = Adjacency.Num();
	OutDistance.Init(-1.0, Num);
	TArray<int32> LocalSeed;
	TArray<int32>& NearestSeed = OutNearestSeed ? *OutNearestSeed : LocalSeed;
	NearestSeed.Init(INDEX_NONE, Num);

	struct FEntry
	{
		double Distance;
		int32 Seed;
		int32 Element;
		bool operator<(const FEntry& Other) const
		{
			return Distance != Other.Distance ? Distance < Other.Distance : (Seed != Other.Seed ? Seed < Other.Seed : Element < Other.Element);
		}
	};
	TArray<FEntry> Heap;
	TArray<int32> SortedSeeds(Seeds.GetData(), Seeds.Num());
	SortedSeeds.Sort();
	for (const int32 Seed : SortedSeeds)
	{
		if (Seed >= 0 && Seed < Num)
		{
			Heap.HeapPush(FEntry{ 0.0, Seed, Seed });
		}
	}
	TBitArray<> Done(false, Num);
	while (!Heap.IsEmpty())
	{
		FEntry Entry;
		Heap.HeapPop(Entry, EAllowShrinking::No);
		if (Done[Entry.Element])
		{
			continue;
		}
		Done[Entry.Element] = true;
		OutDistance[Entry.Element] = Entry.Distance;
		NearestSeed[Entry.Element] = Entry.Seed;
		for (int32 Slot = Adjacency.Offsets[Entry.Element]; Slot < Adjacency.Offsets[Entry.Element + 1]; ++Slot)
		{
			const int32 Neighbour = Adjacency.Neighbours[Slot];
			if (Done[Neighbour])
			{
				continue;
			}
			const double Distance = Entry.Distance + FMath::Max(Adjacency.LengthAt(Slot), 0.0);
			if (MaxDistance < 0.0 || Distance <= MaxDistance)
			{
				Heap.HeapPush(FEntry{ Distance, Entry.Seed, Neighbour });
			}
		}
	}
}
