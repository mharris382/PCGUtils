// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

/**
 * A spatial hash for "which of these points is nearest" and "which of these points are near this box". Header only.
 * Used wherever points are matched to elements by position (Selector | From Points, Painter | From Points).
 */
struct FPCGUtilsPointGrid
{
	double CellSize = 1.0;
	TMap<FIntVector, TArray<int32>> Cells;
	FIntVector MinCell = FIntVector::ZeroValue;
	FIntVector MaxCell = FIntVector::ZeroValue;
	TConstArrayView<FVector> Positions;

	FIntVector CellOf(const FVector& Position) const
	{
		return FIntVector(FMath::FloorToInt32(Position.X / CellSize), FMath::FloorToInt32(Position.Y / CellSize), FMath::FloorToInt32(Position.Z / CellSize));
	}

	/** InPositions must outlive the grid. InCellSize 0 or less: chosen for about one point per cell. */
	void Build(TConstArrayView<FVector> InPositions, double InCellSize = 0.0)
	{
		Positions = InPositions;
		Cells.Reset();
		if (Positions.IsEmpty())
		{
			return;
		}
		FBox Box(ForceInit);
		for (const FVector& Position : Positions)
		{
			Box += Position;
		}
		if (InCellSize > 0.0)
		{
			CellSize = InCellSize;
		}
		else
		{
			const FVector Size = Box.GetSize();
			CellSize = FMath::Max((Size.X + Size.Y + Size.Z) / (3.0 * FMath::Max(1.0, FMath::Pow(static_cast<double>(Positions.Num()), 1.0 / 3.0))), 1e-3);
		}
		// Keeps cell coordinates inside int32 whatever the extent.
		CellSize = FMath::Max(CellSize, Box.GetExtent().GetAbsMax() / 1.0e8);
		Cells.Reserve(Positions.Num());
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Cells.FindOrAdd(CellOf(Positions[Index])).Add(Index);
		}
		MinCell = CellOf(Box.Min);
		MaxCell = CellOf(Box.Max);
	}

	/** The index of the position nearest to Query, or INDEX_NONE (none at all, or none within MaxDistance when that is above 0). */
	int32 FindNearest(const FVector& Query, double MaxDistance, double& OutDistance) const
	{
		if (Positions.IsEmpty())
		{
			return INDEX_NONE;
		}
		const FIntVector Center = CellOf(Query);
		auto Outside = [](int32 Value, int32 Min, int32 Max) { return Value < Min ? Min - Value : (Value > Max ? Value - Max : 0); };
		auto Farthest = [](int32 Value, int32 Min, int32 Max) { return FMath::Max(FMath::Abs(Value - Min), FMath::Abs(Max - Value)); };
		// Rings before FirstRing do not reach the grid; rings after LastRing are past it.
		const int32 FirstRing = FMath::Max3(Outside(Center.X, MinCell.X, MaxCell.X), Outside(Center.Y, MinCell.Y, MaxCell.Y), Outside(Center.Z, MinCell.Z, MaxCell.Z));
		const int32 LastRing = FMath::Max3(Farthest(Center.X, MinCell.X, MaxCell.X), Farthest(Center.Y, MinCell.Y, MaxCell.Y), Farthest(Center.Z, MinCell.Z, MaxCell.Z));

		int32 Best = INDEX_NONE;
		double BestSq = TNumericLimits<double>::Max();
		auto Visit = [&](const FIntVector& Cell)
		{
			if (const TArray<int32>* Indices = Cells.Find(Cell))
			{
				for (const int32 Index : *Indices)
				{
					const double DistSq = FVector::DistSquared(Positions[Index], Query);
					if (DistSq < BestSq || (DistSq == BestSq && Index < Best))
					{
						BestSq = DistSq;
						Best = Index;
					}
				}
			}
		};
		for (int32 Ring = FirstRing; Ring <= LastRing; ++Ring)
		{
			// Everything in this ring or beyond is at least (Ring - 1) cells away.
			const double Reach = static_cast<double>(FMath::Max(Ring - 1, 0)) * CellSize;
			if ((Best != INDEX_NONE && BestSq <= Reach * Reach) || (MaxDistance > 0.0 && Reach > MaxDistance))
			{
				break;
			}
			const int32 X0 = FMath::Max(Center.X - Ring, MinCell.X), X1 = FMath::Min(Center.X + Ring, MaxCell.X);
			const int32 Y0 = FMath::Max(Center.Y - Ring, MinCell.Y), Y1 = FMath::Min(Center.Y + Ring, MaxCell.Y);
			const int32 Z0 = FMath::Max(Center.Z - Ring, MinCell.Z), Z1 = FMath::Min(Center.Z + Ring, MaxCell.Z);
			for (int32 X = X0; X <= X1; ++X)
			{
				for (int32 Y = Y0; Y <= Y1; ++Y)
				{
					if (FMath::Max(FMath::Abs(X - Center.X), FMath::Abs(Y - Center.Y)) == Ring)
					{
						for (int32 Z = Z0; Z <= Z1; ++Z)
						{
							Visit(FIntVector(X, Y, Z));
						}
					}
					else
					{
						if (Center.Z - Ring >= Z0)
						{
							Visit(FIntVector(X, Y, Center.Z - Ring));
						}
						if (Ring > 0 && Center.Z + Ring <= Z1)
						{
							Visit(FIntVector(X, Y, Center.Z + Ring));
						}
					}
				}
			}
		}
		if (Best == INDEX_NONE || (MaxDistance > 0.0 && BestSq > MaxDistance * MaxDistance))
		{
			return INDEX_NONE;
		}
		OutDistance = FMath::Sqrt(BestSq);
		return Best;
	}

	/** Calls Visit(index) for every position in a cell that Box touches (a superset of the positions inside Box). */
	template<typename VisitType>
	void ForEachNear(const FBox& Box, VisitType&& Visit) const
	{
		if (Positions.IsEmpty())
		{
			return;
		}
		const FIntVector First = CellOf(Box.Min).ComponentMax(MinCell);
		const FIntVector Last = CellOf(Box.Max).ComponentMin(MaxCell);
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			for (int32 Y = First.Y; Y <= Last.Y; ++Y)
			{
				for (int32 Z = First.Z; Z <= Last.Z; ++Z)
				{
					if (const TArray<int32>* Indices = Cells.Find(FIntVector(X, Y, Z)))
					{
						for (const int32 Index : *Indices)
						{
							Visit(Index);
						}
					}
				}
			}
		}
	}
};
