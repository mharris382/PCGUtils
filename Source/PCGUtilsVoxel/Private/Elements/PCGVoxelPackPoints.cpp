// Copyright Max Harris

#include "Elements/PCGVoxelPackPoints.h"

#include "Algo/Reverse.h"
#include "Async/ParallelFor.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSpatialData.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Math/RandomStream.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Serialization/CustomVersion.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelGrid.h"
#include "Voxel/PCGVoxelPointIO.h"

#define LOCTEXT_NAMESPACE "PCGVoxelPackPoints"

namespace PCGVoxelPackPointsPrivate
{
	/** This node's own save version. 1 = Grid Cells and Output Unfilled Cells exist (2026-12-01). */
	const FGuid PackPointsVersionGuid(0x73A3B575, 0xB6EA4FBA, 0x8BB926A9, 0xF71C555B);
	constexpr int32 PackPointsVersionGridCells = 1;
	FCustomVersionRegistration RegisterPackPointsVersion(PackPointsVersionGuid, PackPointsVersionGridCells, TEXT("PCGUtilsVoxelPackPoints"));

	/** The Distance settle: 1 within MinRadius, falling in a straight line to 0 at MaxRadius. */
	double DistanceSettle(double Distance, double MinRadius, double MaxRadius)
	{
		if (Distance <= MinRadius || MaxRadius <= MinRadius)
		{
			return 1.0;
		}
		return FMath::Clamp(1.0 - (Distance - MinRadius) / (MaxRadius - MinRadius), 0.0, 1.0);
	}

	struct FBoxRotation
	{
		int32 Perm[3];
		FQuat Quat;
	};

	/** The 24 rotations of a cube: local axis i goes to grid axis Perm[i], flipped or not, with determinant +1. */
	const TArray<FBoxRotation>& AllBoxRotations()
	{
		static const TArray<FBoxRotation> Rotations = []
		{
			TArray<FBoxRotation> Out;
			const int32 Perms[6][3] = { {0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0} };
			const int32 Parity[6] = { 1, -1, -1, 1, 1, -1 };
			for (int32 P = 0; P < 6; ++P)
			{
				for (int32 Signs = 0; Signs < 8; ++Signs)
				{
					const int32 S[3] = { (Signs & 1) ? -1 : 1, (Signs & 2) ? -1 : 1, (Signs & 4) ? -1 : 1 };
					if (Parity[P] * S[0] * S[1] * S[2] != 1)
					{
						continue;
					}
					FVector Rows[3];
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						Rows[Axis] = FVector::ZeroVector;
						Rows[Axis][Perms[P][Axis]] = S[Axis];
					}
					const FMatrix Matrix(FPlane(Rows[0], 0.0), FPlane(Rows[1], 0.0), FPlane(Rows[2], 0.0), FPlane(0.0, 0.0, 0.0, 1.0));
					FBoxRotation& Rotation = Out.AddDefaulted_GetRef();
					Rotation.Perm[0] = Perms[P][0];
					Rotation.Perm[1] = Perms[P][1];
					Rotation.Perm[2] = Perms[P][2];
					Rotation.Quat = FQuat(Matrix).GetNormalized();
				}
			}
			return Out;
		}();
		return Rotations;
	}

	/** One In point on its way to the output. */
	struct FPiece
	{
		int32 Input = 0;
		int32 Point = 0;
		/** Position in input order over every valid input: the tie-break of Nearest First and the order of Input Order. */
		int32 Global = 0;
		FTransform Original;
		FIntVector Span = FIntVector(1);
		double MaxRadius = 0.0;
		double MinRadius = 0.0;
		/** As asked for. A Distance settle is filled in once the point knows its cell. */
		double PositionSettle = 1.0;
		double RotationSettle = 1.0;

		// Grid choice (before anything is packed).
		int32 GridIndex = INDEX_NONE;
		bool bFoundBeforePacking = false;
		double DistanceBeforePacking = 0.0;
		/** The position settle it would get from that cell (Most Settled First sorts on it). */
		double SettleBeforePacking = 0.0;

		// Result.
		bool bPacked = false;
		bool bRemoved = false;
		bool bOverlapping = false;
		FIntVector First = FIntVector::ZeroValue;
		int32 TargetIndex = INDEX_NONE;
		int32 Order = INDEX_NONE;
		int32 Parent = INDEX_NONE;
		FVector Half = FVector(50.0);
		double UsedSettle = 0.0;
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		/** World positions travelled, start to end (only kept for the Paths output). */
		TArray<FVector> Travelled;
	};

	/** A box that later points must not cut into. */
	struct FPlacedBox
	{
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		FVector Half = FVector::ZeroVector;
		/** The Order of the point it belongs to, or INDEX_NONE for a Grid cell. */
		int32 Owner = INDEX_NONE;
		/** It does not sit squarely in a cell of its own (stopped short, or not fully turned), so it can block a path. */
		bool bPartWay = false;
	};

	/** Placed boxes, bucketed by centre for overlap queries. */
	struct FPlacedBoxes
	{
		double BucketSize = 100.0;
		double Shrink = 0.0;
		int32 NumPartWay = 0;
		TMap<FIntVector, TArray<int32>> Buckets;
		TArray<FPlacedBox> Boxes;

		FIntVector Bucket(const FVector& Location) const
		{
			return FIntVector(FMath::FloorToInt(Location.X / BucketSize), FMath::FloorToInt(Location.Y / BucketSize), FMath::FloorToInt(Location.Z / BucketSize));
		}

		bool Overlaps(int32 Box, const FVector& Location, const FQuat& Rotation, const FVector& Half) const
		{
			const FPlacedBox& Other = Boxes[Box];
			return PCGVoxelPackPoints::BoxesOverlap(Location, Rotation, (Half - FVector(Shrink)).ComponentMax(FVector(0.0)),
				Other.Location, Other.Rotation, (Other.Half - FVector(Shrink)).ComponentMax(FVector(0.0)));
		}

		/**
		 * The first placed box the given box cuts into, or INDEX_NONE. bPartWayOnly looks at part-way boxes only; boxes
		 * listed in Ignore are skipped. When OutAll is given every hit is collected instead of stopping at the first.
		 */
		int32 FindHit(const FVector& Location, const FQuat& Rotation, const FVector& Half, bool bPartWayOnly,
			const TArray<int32>* Ignore = nullptr, TArray<int32>* OutAll = nullptr) const
		{
			if (Boxes.IsEmpty() || (bPartWayOnly && NumPartWay == 0))
			{
				return INDEX_NONE;
			}
			const FIntVector Center = Bucket(Location);
			int32 FirstHit = INDEX_NONE;
			for (int32 Z = -1; Z <= 1; ++Z)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 X = -1; X <= 1; ++X)
					{
						const TArray<int32>* InBucket = Buckets.Find(Center + FIntVector(X, Y, Z));
						if (!InBucket)
						{
							continue;
						}
						for (const int32 Box : *InBucket)
						{
							if ((bPartWayOnly && !Boxes[Box].bPartWay) || (Ignore && Ignore->Contains(Box)))
							{
								continue;
							}
							if (Overlaps(Box, Location, Rotation, Half))
							{
								if (!OutAll)
								{
									return Box;
								}
								OutAll->Add(Box);
								FirstHit = FirstHit == INDEX_NONE ? Box : FirstHit;
							}
						}
					}
				}
			}
			return FirstHit;
		}

		void Add(const FPlacedBox& Box)
		{
			NumPartWay += Box.bPartWay ? 1 : 0;
			Buckets.FindOrAdd(Bucket(Box.Location)).Add(Boxes.Add(Box));
		}
	};

	bool ReadSettle(FPCGContext* Context, const UPCGBasePointData* Points, const FPCGVoxelSettleAmount& Amount, int32 NodeSeed, int32 Salt,
		TArray<double>& OutValues, const FText& Title, int32 InputIndex, const FText& SettingName)
	{
		const int32 Num = Points->GetNumPoints();
		switch (Amount.Source)
		{
		case EPCGVoxelSettleSource::Constant:
			OutValues.Init(FMath::Clamp(Amount.Value, 0.0, 1.0), Num);
			return true;
		case EPCGVoxelSettleSource::Distance:
			// Filled in once each point knows its cell.
			OutValues.Init(0.0, Num);
			return true;
		case EPCGVoxelSettleSource::Random:
		{
			if (Amount.Min > Amount.Max)
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
					LOCTEXT("RandomRange", "{0}: Min is {1} and Max is {2}; Min must not be above Max."),
					SettingName, FText::AsNumber(Amount.Min), FText::AsNumber(Amount.Max))), Context);
				return false;
			}
			const TConstPCGValueRange<int32> Seeds = Points->GetConstSeedValueRange();
			OutValues.SetNumUninitialized(Num);
			for (int32 Point = 0; Point < Num; ++Point)
			{
				FRandomStream Stream(PCGHelpers::ComputeSeed(Seeds[Point], NodeSeed, Salt));
				OutValues[Point] = FMath::Clamp(Amount.Min + (Amount.Max - Amount.Min) * Stream.FRand(), 0.0, 1.0);
			}
			return true;
		}
		default:
		{
			if (!PCGVoxelPointIO::ReadPointValues<double>(Context, Points, Amount.Attribute, OutValues, Title, InputIndex,
				SettingName, LOCTEXT("SettleType", "a number from 0 to 1")))
			{
				return false;
			}
			for (int32 Point = 0; Point < OutValues.Num(); ++Point)
			{
				if (OutValues[Point] < 0.0 || OutValues[Point] > 1.0)
				{
					PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, InputIndex, FText::Format(
						LOCTEXT("SettleRange", "point {0}: {1} is {2}; a settle amount must be from 0 to 1 (it is not clamped)."),
						FText::AsNumber(Point), SettingName, FText::AsNumber(OutValues[Point]))), Context);
					return false;
				}
			}
			return true;
		}
		}
	}

	/** Everything packed against one Grid input so far. Grids are solved one per thread; nothing here is shared. */
	struct FGridState
	{
		const FPCGVoxelGrid* Grid = nullptr;
		bool bSolid = true;
		bool AxisOn[3] = { true, true, true };
		/** World units of distance one score point is worth (Cell Score Weight times the smallest voxel side). 0 in Targets. */
		double ScoreWorth = 0.0;

		/** Cells reserved by a packed point, whether it reached them or not. */
		TSet<FIntVector> Claimed;
		/** Cells a point reached, and that point's Order. In Solid they are part of the body for later points. */
		TMap<FIntVector, int32> Arrived;
		/** Cells a point left part way rests in, and that point's Order. Nothing paths through or takes them. */
		TMap<FIntVector, int32> Blocked;
		/** Lowest and highest cell of the Grid and of every arrived point. */
		FIntVector SupportMin = FIntVector::ZeroValue;
		FIntVector SupportMax = FIntVector::ZeroValue;

		/** The points packed against this grid, in the order they move. */
		TArray<FPiece*> Pieces;
		/** A search gave up because it had looked at MaxSearchCells cells. */
		bool bSearchCapped = false;

		bool IsSupport(const FIntVector& Cell) const { return Grid->IsOccupied(Cell) || Arrived.Contains(Cell); }

		/** 1 for each face of Cell that touches the body or an arrived point, 0.8 for each edge that does. At most 15.6. */
		double CellScore(const FIntVector& Cell) const
		{
			double Score = 0.0;
			for (int32 Z = -1; Z <= 1; ++Z)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 X = -1; X <= 1; ++X)
					{
						const int32 Offsets = FMath::Abs(X) + FMath::Abs(Y) + FMath::Abs(Z);
						if ((Offsets == 1 || Offsets == 2) && IsSupport(Cell + FIntVector(X, Y, Z)))
						{
							Score += Offsets == 1 ? 1.0 : 0.8;
						}
					}
				}
			}
			return Score;
		}

		bool IsPassable(const FIntVector& Cell) const
		{
			return bSolid ? (!Grid->IsOccupied(Cell) && !Arrived.Contains(Cell) && !Blocked.Contains(Cell)) : !Blocked.Contains(Cell);
		}

		bool IsBoxPassable(const FIntVector& First, const FIntVector& Span) const
		{
			for (int32 Z = 0; Z < Span.Z; ++Z)
			{
				for (int32 Y = 0; Y < Span.Y; ++Y)
				{
					for (int32 X = 0; X < Span.X; ++X)
					{
						if (!IsPassable(First + FIntVector(X, Y, Z)))
						{
							return false;
						}
					}
				}
			}
			return true;
		}

		/**
		 * Whether a point may take the box of Span cells at First. Targets: every cell is a Grid cell nobody reserved.
		 * Solid: every cell is empty and unreserved, and a face of the box across an allowed axis touches the body.
		 * OutSupport (Solid) is INDEX_NONE when it touches a Grid cell, else the lowest Order of the arrived points it touches.
		 */
		bool IsBoxTarget(const FIntVector& First, const FIntVector& Span, int32* OutSupport = nullptr) const
		{
			for (int32 Z = 0; Z < Span.Z; ++Z)
			{
				for (int32 Y = 0; Y < Span.Y; ++Y)
				{
					for (int32 X = 0; X < Span.X; ++X)
					{
						const FIntVector Cell = First + FIntVector(X, Y, Z);
						const bool bUsable = bSolid ? (IsPassable(Cell) && !Claimed.Contains(Cell))
							: (Grid->IsOccupied(Cell) && !Claimed.Contains(Cell) && !Blocked.Contains(Cell));
						if (!bUsable)
						{
							return false;
						}
					}
				}
			}
			if (!bSolid)
			{
				return true;
			}
			bool bTouches = false;
			bool bTouchesGrid = false;
			int32 LowestOrder = MAX_int32;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (!AxisOn[Axis])
				{
					continue;
				}
				const int32 U = (Axis + 1) % 3;
				const int32 V = (Axis + 2) % 3;
				for (int32 B = 0; B < Span[V]; ++B)
				{
					for (int32 A = 0; A < Span[U]; ++A)
					{
						FIntVector Sides[2] = { First, First };
						Sides[0][U] += A;
						Sides[0][V] += B;
						Sides[1] = Sides[0];
						Sides[0][Axis] -= 1;
						Sides[1][Axis] += Span[Axis];
						for (const FIntVector& Side : Sides)
						{
							if (Grid->IsOccupied(Side))
							{
								bTouches = true;
								bTouchesGrid = true;
							}
							else if (const int32* Owner = Arrived.Find(Side))
							{
								bTouches = true;
								LowestOrder = FMath::Min(LowestOrder, *Owner);
							}
						}
						if (bTouches && !OutSupport)
						{
							return true;
						}
					}
				}
			}
			if (bTouches && OutSupport)
			{
				*OutSupport = bTouchesGrid ? INDEX_NONE : LowestOrder;
			}
			return bTouches;
		}
	};

	/** A search stops after looking at this many cells, so a point sealed in a huge empty space cannot stall the node. */
	constexpr int32 MaxSearchCells = 400000;

	/**
	 * The best free box of Span cells within MaxRadius of WorldLocation (straight line to its centre) that can be
	 * reached from the point's own cell by stepping cell to cell through passable space along the allowed axes. Best is
	 * the least distance, less ScoreWorth for each point of the cell's score (single cells only).
	 * OutPath gets the cells stepped through, ending at OutFirst (the point's own cell is left out unless it is the
	 * box taken). OutDistance is the straight-line distance in world units.
	 */
	bool FindPath(const FGridState& State, const FVector& WorldLocation, const FIntVector& Span, double MaxRadius,
		FIntVector& OutFirst, double& OutDistance, TArray<FIntVector>* OutPath, bool& bOutCapped)
	{
		const FPCGVoxelGrid& Grid = *State.Grid;
		bOutCapped = false;
		if (Grid.NumCells() == 0)
		{
			return false;
		}
		const FVector Exact = Grid.GridToWorld.InverseTransformPositionNoScale(WorldLocation) / Grid.VoxelSize
			- (FVector(Span) - FVector(1.0)) * 0.5;
		auto StraightDistance = [&](const FIntVector& First)
		{
			return ((FVector(First) - Exact) * Grid.VoxelSize).Size();
		};

		// No box further than one cell outside the body can be a target: skip points with nothing in range.
		const FVector Lo = FVector(State.SupportMin - Span);
		const FVector Hi = FVector(State.SupportMax + FIntVector(1));
		const FVector Clamped(FMath::Clamp(Exact.X, Lo.X, Hi.X), FMath::Clamp(Exact.Y, Lo.Y, Hi.Y), FMath::Clamp(Exact.Z, Lo.Z, Hi.Z));
		if (((Clamped - Exact) * Grid.VoxelSize).Size() > MaxRadius)
		{
			return false;
		}

		struct FOpen
		{
			double Cost;
			FIntVector Cell;
		};
		struct FVisit
		{
			double Cost;
			FIntVector Parent;
			bool bClosed;
		};
		auto OpenLess = [](const FOpen& A, const FOpen& B)
		{
			return A.Cost != B.Cost ? A.Cost < B.Cost : FPCGVoxelGrid::CellLess(A.Cell, B.Cell);
		};

		const FIntVector Center(FMath::RoundToInt(Exact.X), FMath::RoundToInt(Exact.Y), FMath::RoundToInt(Exact.Z));
		const double MaxVoxel = Grid.VoxelSize.GetMax();
		TMap<FIntVector, FVisit> Visited;
		TArray<FOpen> Open;
		Visited.Add(Center, { 0.0, Center, false });
		Open.HeapPush({ 0.0, Center }, OpenLess);

		// A single cell can score up to 15.6, so a cell that much "further" can still win.
		const bool bScored = State.ScoreWorth > 0.0 && Span == FIntVector(1);
		const double MaxBonus = bScored ? State.ScoreWorth * 15.6 : 0.0;
		bool bFound = false;
		double Best = 0.0;
		double BestRank = 0.0;
		int32 NumClosed = 0;
		while (!Open.IsEmpty())
		{
			FOpen Top;
			Open.HeapPop(Top, OpenLess, EAllowShrinking::No);
			{
				FVisit& Visit = Visited.FindChecked(Top.Cell);
				if (Visit.bClosed || Top.Cost > Visit.Cost)
				{
					continue;
				}
				Visit.bClosed = true;
			}
			// A path of this length cannot end at a box nearer (in a straight line) than the best one found.
			if (bFound && Top.Cost > (BestRank + MaxBonus) * UE_DOUBLE_SQRT_3 + 2.0 * MaxVoxel)
			{
				break;
			}
			const double Distance = StraightDistance(Top.Cell);
			if (Distance <= MaxRadius && (!bFound || Distance - MaxBonus <= BestRank) && State.IsBoxTarget(Top.Cell, Span))
			{
				const double Rank = Distance - (bScored ? State.ScoreWorth * State.CellScore(Top.Cell) : 0.0);
				if (!bFound || Rank < BestRank || (Rank == BestRank && FPCGVoxelGrid::CellLess(Top.Cell, OutFirst)))
				{
					bFound = true;
					Best = Distance;
					BestRank = Rank;
					OutFirst = Top.Cell;
				}
			}
			if (++NumClosed > MaxSearchCells)
			{
				bOutCapped = true;
				break;
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (!State.AxisOn[Axis])
				{
					continue;
				}
				for (int32 Direction = -1; Direction <= 1; Direction += 2)
				{
					FIntVector Next = Top.Cell;
					Next[Axis] += Direction;
					const double NextCost = Top.Cost + Grid.VoxelSize[Axis];
					if (FVisit* Existing = Visited.Find(Next))
					{
						if (!Existing->bClosed && NextCost < Existing->Cost)
						{
							Existing->Cost = NextCost;
							Existing->Parent = Top.Cell;
							Open.HeapPush({ NextCost, Next }, OpenLess);
						}
						continue;
					}
					if (StraightDistance(Next) > MaxRadius || !State.IsBoxPassable(Next, Span))
					{
						continue;
					}
					Visited.Add(Next, { NextCost, Top.Cell, false });
					Open.HeapPush({ NextCost, Next }, OpenLess);
				}
			}
		}
		if (!bFound)
		{
			return false;
		}
		OutDistance = Best;
		if (OutPath)
		{
			OutPath->Reset();
			for (FIntVector Cell = OutFirst; Cell != Center; Cell = Visited.FindChecked(Cell).Parent)
			{
				OutPath->Add(Cell);
			}
			if (OutPath->IsEmpty())
			{
				OutPath->Add(Center);
			}
			Algo::Reverse(*OutPath);
		}
		return true;
	}

	struct FSolveOptions
	{
		bool bPreventOverlaps = true;
		EPCGVoxelUnresolvedOverlap UnresolvedOverlap = EPCGVoxelUnresolvedOverlap::Return;
		bool bRemoveUnpacked = false;
		bool bPositionFromDistance = false;
		bool bRotationFromDistance = false;
		bool bKeepPaths = false;
	};

	/** Moves State.Pieces one after another. Logs nothing: it runs off the game thread. */
	void SolveGrid(FGridState& State, const FSolveOptions& Options)
	{
		const FPCGVoxelGrid& Grid = *State.Grid;
		const FQuat GridRotation = Grid.GridToWorld.GetRotation();
		const double MinVoxel = Grid.VoxelSize.GetMin();
		const double StepLength = 0.25 * MinVoxel;

		FPlacedBoxes Placed;
		if (Options.bPreventOverlaps)
		{
			FIntVector MaxSpan(1);
			for (const FPiece* Piece : State.Pieces)
			{
				MaxSpan = MaxSpan.ComponentMax(Piece->Span);
			}
			if (State.bSolid)
			{
				for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
				{
					if (Grid.PointUsed[Point])
					{
						MaxSpan = MaxSpan.ComponentMax(Grid.PointSpan[Point]);
					}
				}
			}
			Placed.BucketSize = FMath::Max(1.0, 2.0 * Grid.BoxHalfSize(MaxSpan).Size());
			Placed.Shrink = 1e-3 * MinVoxel;
			if (State.bSolid)
			{
				// The Grid's cells (and chunks) are boxes too.
				for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
				{
					if (Grid.PointUsed[Point])
					{
						Placed.Add({ Grid.GridToWorld.TransformPositionNoScale(Grid.BoxCenterGrid(Grid.PointFirst[Point], Grid.PointSpan[Point])),
							GridRotation, Grid.BoxHalfSize(Grid.PointSpan[Point]), INDEX_NONE, false });
					}
				}
			}
		}

		int32 NextOrder = 0;
		TArray<FIntVector> PathCells;
		TArray<FVector> Line;
		TArray<double> Along;
		TArray<double> Samples;
		TArray<int32> Ignore;
		for (FPiece* PiecePtr : State.Pieces)
		{
			FPiece& Piece = *PiecePtr;
			double Distance = 0.0;
			bool bCapped = false;
			if (!FindPath(State, Piece.Original.GetLocation(), Piece.Span, Piece.MaxRadius, Piece.First, Distance, &PathCells, bCapped))
			{
				State.bSearchCapped |= bCapped;
				Piece.bRemoved = Options.bRemoveUnpacked;
				continue;
			}
			Piece.Half = Grid.BoxHalfSize(Piece.Span);
			const double PositionSettle = Options.bPositionFromDistance ? DistanceSettle(Distance, Piece.MinRadius, Piece.MaxRadius) : Piece.PositionSettle;
			const double RotationSettle = Options.bRotationFromDistance ? DistanceSettle(Distance, Piece.MinRadius, Piece.MaxRadius) : Piece.RotationSettle;
			const FQuat StartRotation = Piece.Original.GetRotation();
			const FQuat TargetRotation = (GridRotation * PCGVoxelPackPoints::ClosestBoxRotation(GridRotation.Inverse() * StartRotation, Piece.Half)).GetNormalized();

			// The path: from where the point is, through the centre of each cell stepped through, to its cell.
			Line.Reset();
			Along.Reset();
			Line.Add(Piece.Original.GetLocation());
			Along.Add(0.0);
			for (const FIntVector& Cell : PathCells)
			{
				const FVector Next = Grid.GridToWorld.TransformPositionNoScale(Grid.BoxCenterGrid(Cell, Piece.Span));
				Along.Add(Along.Last() + FVector::Dist(Line.Last(), Next));
				Line.Add(Next);
			}
			const double Length = Along.Last();
			const double Wanted = PositionSettle * Length;
			const double Tolerance = 1e-6 * FMath::Max(1.0, Length);

			auto LocationAt = [&](double Travelled)
			{
				if (Travelled <= 0.0)
				{
					return Line[0];
				}
				for (int32 Vertex = 1; Vertex < Line.Num(); ++Vertex)
				{
					if (Travelled <= Along[Vertex])
					{
						const double Segment = Along[Vertex] - Along[Vertex - 1];
						return Segment > 0.0 ? FMath::Lerp(Line[Vertex - 1], Line[Vertex], (Travelled - Along[Vertex - 1]) / Segment) : Line[Vertex];
					}
				}
				return Line.Last();
			};
			// Q from 0 to 1 is the approach: from the start to where the settle amounts put the point. Q from 1 to 2 is
			// the push: on from there to sitting squarely in its cell.
			auto PoseAt = [&](double Q, FVector& OutLocation, FQuat& OutRotation, double& OutTravelled, double& OutTurn)
			{
				OutTravelled = Q <= 1.0 ? Q * Wanted : Wanted + (Q - 1.0) * (Length - Wanted);
				OutTurn = Q <= 1.0 ? Q * RotationSettle : RotationSettle + (Q - 1.0) * (1.0 - RotationSettle);
				OutLocation = LocationAt(OutTravelled);
				OutRotation = FQuat::Slerp(StartRotation, TargetRotation, OutTurn).GetNormalized();
			};

			double FinalQ = 1.0;
			int32 Blocker = INDEX_NONE;
			bool bUnresolved = false;
			if (Options.bPreventOverlaps)
			{
				const bool bHasPush = (Length - Wanted) > Tolerance || RotationSettle < 1.0 - 1e-6;
				const int32 ApproachSteps = FMath::Max(RotationSettle > 0.0 ? 4 : 1, FMath::CeilToInt(Wanted / StepLength));
				const int32 PushSteps = bHasPush ? FMath::Max(4, FMath::CeilToInt((Length - Wanted) / StepLength)) : 0;
				Samples.Reset();
				for (int32 Step = 0; Step <= ApproachSteps; ++Step)
				{
					Samples.Add(static_cast<double>(Step) / ApproachSteps);
				}
				for (int32 Step = 1; Step <= PushSteps; ++Step)
				{
					Samples.Add(1.0 + static_cast<double>(Step) / PushSteps);
				}

				FVector Location;
				FQuat Rotation;
				double Travelled = 0.0;
				double Turn = 0.0;

				// How far the point can travel before a box left part way stops it. Boxes it starts inside are let go
				// until it is clear of them.
				double LimitQ = Samples.Last();
				if (Placed.NumPartWay > 0)
				{
					Ignore.Reset();
					PoseAt(0.0, Location, Rotation, Travelled, Turn);
					Placed.FindHit(Location, Rotation, Piece.Half, /*bPartWayOnly=*/true, nullptr, &Ignore);
					for (int32 Sample = 1; Sample < Samples.Num(); ++Sample)
					{
						PoseAt(Samples[Sample], Location, Rotation, Travelled, Turn);
						Ignore.RemoveAll([&](int32 Box) { return !Placed.Overlaps(Box, Location, Rotation, Piece.Half); });
						const int32 Hit = Placed.FindHit(Location, Rotation, Piece.Half, /*bPartWayOnly=*/true, &Ignore);
						if (Hit == INDEX_NONE)
						{
							continue;
						}
						double Free = Samples[Sample - 1];
						double Stuck = Samples[Sample];
						for (int32 Halving = 0; Halving < 6; ++Halving)
						{
							const double Middle = 0.5 * (Free + Stuck);
							PoseAt(Middle, Location, Rotation, Travelled, Turn);
							(Placed.FindHit(Location, Rotation, Piece.Half, /*bPartWayOnly=*/true, &Ignore) == INDEX_NONE ? Free : Stuck) = Middle;
						}
						LimitQ = Free;
						Blocker = Placed.Boxes[Hit].Owner;
						break;
					}
				}

				auto IsFree = [&](double Q)
				{
					PoseAt(Q, Location, Rotation, Travelled, Turn);
					// Squarely in its own cell: the cell is empty by construction, so only a part-way box can be in it.
					if (Placed.NumPartWay == 0 && Travelled >= Length - Tolerance && Turn >= 1.0 - 1e-6)
					{
						return true;
					}
					return Placed.FindHit(Location, Rotation, Piece.Half, /*bPartWayOnly=*/false) == INDEX_NONE;
				};

				// Where the settle amounts put it, then further along the path, then back toward the start.
				const double StartQ = FMath::Min(1.0, LimitQ);
				bool bPlaced = IsFree(StartQ);
				FinalQ = StartQ;
				for (int32 Sample = 0; Sample < Samples.Num() && !bPlaced; ++Sample)
				{
					if (Samples[Sample] > StartQ && Samples[Sample] < LimitQ && IsFree(Samples[Sample]))
					{
						FinalQ = Samples[Sample];
						bPlaced = true;
					}
				}
				if (!bPlaced && LimitQ > StartQ && IsFree(LimitQ))
				{
					FinalQ = LimitQ;
					bPlaced = true;
				}
				for (int32 Sample = Samples.Num() - 1; Sample >= 0 && !bPlaced; --Sample)
				{
					if (Samples[Sample] < StartQ && IsFree(Samples[Sample]))
					{
						FinalQ = Samples[Sample];
						bPlaced = true;
					}
				}
				// Last resort: squarely in the cell it reserved, even though something stood in the way of getting there.
				if (!bPlaced && LimitQ < Samples.Last() && IsFree(Samples.Last()))
				{
					FinalQ = Samples.Last();
					bPlaced = true;
				}
				if (!bPlaced)
				{
					if (Options.UnresolvedOverlap == EPCGVoxelUnresolvedOverlap::Keep)
					{
						FinalQ = StartQ;
						bUnresolved = true;
					}
					else
					{
						// Remove drops it; Return leaves it as it came in, not packed.
						Piece.bRemoved = Options.UnresolvedOverlap == EPCGVoxelUnresolvedOverlap::Remove;
						continue;
					}
				}
			}

			double Travelled = 0.0;
			double Turn = 0.0;
			PoseAt(FinalQ, Piece.Location, Piece.Rotation, Travelled, Turn);
			Piece.bPacked = true;
			Piece.bOverlapping = bUnresolved;
			Piece.Order = NextOrder++;
			Piece.UsedSettle = Length > 0.0 ? FMath::Clamp(Travelled / Length, 0.0, 1.0) : 1.0;
			Piece.TargetIndex = Grid.FindPoint(Piece.First);
			const bool bArrived = Travelled >= Length - Tolerance;
			const bool bSquare = bArrived && Turn >= 1.0 - 1e-6;

			int32 Support = INDEX_NONE;
			if (State.bSolid)
			{
				State.IsBoxTarget(Piece.First, Piece.Span, &Support);
			}
			for (int32 Z = 0; Z < Piece.Span.Z; ++Z)
			{
				for (int32 Y = 0; Y < Piece.Span.Y; ++Y)
				{
					for (int32 X = 0; X < Piece.Span.X; ++X)
					{
						const FIntVector Cell = Piece.First + FIntVector(X, Y, Z);
						State.Claimed.Add(Cell);
						if (bArrived)
						{
							State.Arrived.Add(Cell, Piece.Order);
						}
					}
				}
			}
			if (bArrived)
			{
				Piece.Parent = Support;
				State.SupportMin = State.SupportMin.ComponentMin(Piece.First);
				State.SupportMax = State.SupportMax.ComponentMax(Piece.First + Piece.Span - FIntVector(1));
			}
			else
			{
				Piece.Parent = Blocker;
				if (Options.bPreventOverlaps)
				{
					// The cells its box rests in: those whose inner half (a box half the cell's size, at its centre) the box
					// reaches. A box that only pokes into the rim of a cell does not block it.
					const FVector Center = Grid.GridToWorld.InverseTransformPositionNoScale(Piece.Location);
					const FQuat Local = GridRotation.Inverse() * Piece.Rotation;
					const FVector Axes[3] = { Local.GetAxisX(), Local.GetAxisY(), Local.GetAxisZ() };
					const FVector Half = (Piece.Half - FVector(0.05 * MinVoxel)).ComponentMax(FVector(0.0));
					FIntVector First, Last;
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						const double Extent = FMath::Abs(Axes[0][Axis]) * Half.X + FMath::Abs(Axes[1][Axis]) * Half.Y + FMath::Abs(Axes[2][Axis]) * Half.Z;
						First[Axis] = FMath::FloorToInt((Center[Axis] - Extent) / Grid.VoxelSize[Axis] - 0.5) + 1;
						Last[Axis] = FMath::CeilToInt((Center[Axis] + Extent) / Grid.VoxelSize[Axis] + 0.5) - 1;
					}
					for (int32 Z = First.Z; Z <= Last.Z; ++Z)
					{
						for (int32 Y = First.Y; Y <= Last.Y; ++Y)
						{
							for (int32 X = First.X; X <= Last.X; ++X)
							{
								const FIntVector Cell(X, Y, Z);
								if (PCGVoxelPackPoints::BoxesOverlap(Piece.Location, Piece.Rotation, Piece.Half,
									Grid.CellCenterWorld(Cell), GridRotation, Grid.VoxelSize * 0.25))
								{
									State.Blocked.FindOrAdd(Cell, Piece.Order);
								}
							}
						}
					}
				}
			}
			if (Options.bPreventOverlaps)
			{
				Placed.Add({ Piece.Location, Piece.Rotation, Piece.Half, Piece.Order, !bSquare });
			}
			if (Options.bKeepPaths)
			{
				Piece.Travelled.Reset();
				for (int32 Vertex = 0; Vertex < Line.Num() && (Vertex == 0 || Along[Vertex] < Travelled - Tolerance); ++Vertex)
				{
					Piece.Travelled.Add(Line[Vertex]);
				}
				Piece.Travelled.Add(Piece.Location);
			}
		}
	}
}

namespace PCGVoxelPackPoints
{
	bool BoxesOverlap(const FVector& CenterA, const FQuat& RotationA, const FVector& HalfA,
		const FVector& CenterB, const FQuat& RotationB, const FVector& HalfB)
	{
		// Separating axis test for two oriented boxes (Ericson, Real-Time Collision Detection 4.4.1).
		const FVector A[3] = { RotationA.GetAxisX(), RotationA.GetAxisY(), RotationA.GetAxisZ() };
		const FVector B[3] = { RotationB.GetAxisX(), RotationB.GetAxisY(), RotationB.GetAxisZ() };
		double R[3][3];
		double AbsR[3][3];
		for (int32 I = 0; I < 3; ++I)
		{
			for (int32 J = 0; J < 3; ++J)
			{
				R[I][J] = A[I] | B[J];
				AbsR[I][J] = FMath::Abs(R[I][J]) + 1e-9;
			}
		}
		const FVector D = CenterB - CenterA;
		const double T[3] = { D | A[0], D | A[1], D | A[2] };
		const double a0 = HalfA.X, a1 = HalfA.Y, a2 = HalfA.Z;
		const double b0 = HalfB.X, b1 = HalfB.Y, b2 = HalfB.Z;

		for (int32 I = 0; I < 3; ++I)
		{
			if (FMath::Abs(T[I]) >= HalfA[I] + (b0 * AbsR[I][0] + b1 * AbsR[I][1] + b2 * AbsR[I][2])) return false;
		}
		for (int32 J = 0; J < 3; ++J)
		{
			if (FMath::Abs(T[0] * R[0][J] + T[1] * R[1][J] + T[2] * R[2][J]) >= (a0 * AbsR[0][J] + a1 * AbsR[1][J] + a2 * AbsR[2][J]) + HalfB[J]) return false;
		}
		if (FMath::Abs(T[2] * R[1][0] - T[1] * R[2][0]) >= a1 * AbsR[2][0] + a2 * AbsR[1][0] + b1 * AbsR[0][2] + b2 * AbsR[0][1]) return false;
		if (FMath::Abs(T[2] * R[1][1] - T[1] * R[2][1]) >= a1 * AbsR[2][1] + a2 * AbsR[1][1] + b0 * AbsR[0][2] + b2 * AbsR[0][0]) return false;
		if (FMath::Abs(T[2] * R[1][2] - T[1] * R[2][2]) >= a1 * AbsR[2][2] + a2 * AbsR[1][2] + b0 * AbsR[0][1] + b1 * AbsR[0][0]) return false;
		if (FMath::Abs(T[0] * R[2][0] - T[2] * R[0][0]) >= a0 * AbsR[2][0] + a2 * AbsR[0][0] + b1 * AbsR[1][2] + b2 * AbsR[1][1]) return false;
		if (FMath::Abs(T[0] * R[2][1] - T[2] * R[0][1]) >= a0 * AbsR[2][1] + a2 * AbsR[0][1] + b0 * AbsR[1][2] + b2 * AbsR[1][0]) return false;
		if (FMath::Abs(T[0] * R[2][2] - T[2] * R[0][2]) >= a0 * AbsR[2][2] + a2 * AbsR[0][2] + b0 * AbsR[1][1] + b1 * AbsR[1][0]) return false;
		if (FMath::Abs(T[1] * R[0][0] - T[0] * R[1][0]) >= a0 * AbsR[1][0] + a1 * AbsR[0][0] + b1 * AbsR[2][2] + b2 * AbsR[2][1]) return false;
		if (FMath::Abs(T[1] * R[0][1] - T[0] * R[1][1]) >= a0 * AbsR[1][1] + a1 * AbsR[0][1] + b0 * AbsR[2][2] + b2 * AbsR[2][0]) return false;
		if (FMath::Abs(T[1] * R[0][2] - T[0] * R[1][2]) >= a0 * AbsR[1][2] + a1 * AbsR[0][2] + b0 * AbsR[2][1] + b1 * AbsR[2][0]) return false;
		return true;
	}

	FQuat ClosestBoxRotation(const FQuat& Rotation, const FVector& Half)
	{
		const double Tolerance = 1e-6 * FMath::Max(1.0, Half.GetMax());
		FQuat Best = FQuat::Identity;
		double BestScore = -1.0;
		for (const PCGVoxelPackPointsPrivate::FBoxRotation& Candidate : PCGVoxelPackPointsPrivate::AllBoxRotations())
		{
			bool bKeepsShape = true;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				bKeepsShape &= FMath::Abs(Half[Axis] - Half[Candidate.Perm[Axis]]) <= Tolerance;
			}
			if (!bKeepsShape)
			{
				continue;
			}
			const double Score = FMath::Abs(Rotation | Candidate.Quat);
			if (Score > BestScore)
			{
				BestScore = Score;
				Best = Candidate.Quat;
			}
		}
		return Best;
	}
}

UPCGVoxelPackPointsSettings::UPCGVoxelPackPointsSettings()
{
	PositionSettle.Attribute.SetAttributeName(TEXT("Settle"));
	RotationSettle.Attribute.SetAttributeName(TEXT("Settle"));
}

void UPCGVoxelPackPointsSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(PCGVoxelPackPointsPrivate::PackPointsVersionGuid);
	Super::Serialize(Ar);
}

void UPCGVoxelPackPointsSettings::PostLoad()
{
	Super::PostLoad();
	// Max Radius was a plain double; the saved number loads into MaxRadius.Constant by itself (SerializeFromMismatchedTag).
	if (GetLinkerCustomVersion(PCGVoxelPackPointsPrivate::PackPointsVersionGuid) < PCGVoxelPackPointsPrivate::PackPointsVersionGridCells)
	{
		MigrateFromBeforeGridCells();
	}
}

void UPCGVoxelPackPointsSettings::MigrateFromBeforeGridCells()
{
	GridCells = EPCGVoxelPackGridCells::Targets;
	// Keep the pin until the node's pins can be looked at; a node that is never asked keeps its old output.
	bOutputUnfilledCells = true;
	bCheckUnfilledPinOnLoad = true;
}

#if WITH_EDITOR
void UPCGVoxelPackPointsSettings::ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (!bCheckUnfilledPinOnLoad)
	{
		return;
	}
	bCheckUnfilledPinOnLoad = false;
	// An older node always had the Unfilled Cells pin: keep it only where something was plugged into it.
	bool bConnected = false;
	for (const UPCGPin* Pin : OutputPins)
	{
		if (Pin && Pin->Properties.Label == PCGVoxelPackPoints::UnfilledLabel)
		{
			bConnected = Pin->EdgeCount() > 0;
		}
	}
	bOutputUnfilledCells = bConnected;
}

EPCGChangeType UPCGVoxelPackPointsSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType Change = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGVoxelPackPointsSettings, bOutputUnfilledCells)
		|| PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGVoxelPackPointsSettings, bOutputPaths))
	{
		Change |= EPCGChangeType::Structural;
	}
	return Change;
}

FText UPCGVoxelPackPointsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Voxel | Pack Points");
}

FText UPCGVoxelPackPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Packs loose points into the empty cells around a voxel grid, as if each were a voxel that fell out of it. Points move one "
		"after another (Order): each finds a path through empty cells, along the allowed Axes, to the nearest free cell within Max "
		"Radius that lies against the Grid or a point that already arrived. Settle amounts (constant, random, attribute or distance) "
		"stop points part way; with Prevent Overlaps a point left part way blocks later points, which path around it or stop short. "
		"A point with no reachable cell is left as it came in. Several voxel sets on Grid are solved side by side. Out matches In "
		"point for point; Output Paths adds each packed point's route. Grid Cells = Targets fills the Grid's own cells instead.");
}
#endif

TArray<FPCGPinProperties> UPCGVoxelPackPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("InTooltip", "Loose points to pack, any number of data sets and points. Order sets which move first."))
		.SetRequiredPin();
	Pins.Emplace_GetRef(PCGVoxelPackPoints::GridLabel, EPCGDataType::Point, true, true,
		LOCTEXT("GridTooltip", "One or more voxel sets to pack against. Each point goes to the set with the nearest free cell; sets are solved separately and do not see each other."))
		.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGVoxelPackPointsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("OutTooltip", "The In points with their metadata: packed ones moved, the rest exactly as they came in. Removed points are left out."));
	if (bOutputPaths)
	{
		Pins.Emplace(PCGVoxelPackPoints::PathsLabel, EPCGDataType::Point, true, true,
			LOCTEXT("PathsTooltip", "For each In input, the route every packed point took: points in travel order, each a copy of its In point with the path attributes."));
	}
	if (bOutputUnfilledCells)
	{
		Pins.Emplace(PCGVoxelPackPoints::UnfilledLabel, EPCGDataType::Point, true, true,
			LOCTEXT("UnfilledTooltip", "Per Grid input, the Grid cells nothing claimed, as a voxel set (Grid Cells = Targets; in Solid, the whole Grid)."));
	}
	return Pins;
}

FPCGElementPtr UPCGVoxelPackPointsSettings::CreateElement() const
{
	return MakeShared<FPCGVoxelPackPointsElement>();
}

bool FPCGVoxelPackPointsElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGVoxelPackPointsPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGVoxelPackPointsElement::ExecuteInternal);
	check(Context);

	const UPCGVoxelPackPointsSettings* Settings = Context->GetInputSettings<UPCGVoxelPackPointsSettings>();
	check(Settings);
	const FText Title = LOCTEXT("ErrorTitle", "Voxel | Pack Points");

	if (Settings->MaxRadius.IsConstant() && !(Settings->MaxRadius.Constant > 0.0))
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("Radius", "Max Radius is {0}; it must be greater than 0."), FText::AsNumber(Settings->MaxRadius.Constant))), Context);
		return true;
	}
	const bool bUsesDistance = Settings->PositionSettle.Source == EPCGVoxelSettleSource::Distance
		|| Settings->RotationSettle.Source == EPCGVoxelSettleSource::Distance;
	if (bUsesDistance && Settings->MaxRadius.IsConstant() && Settings->MinRadius.IsConstant()
		&& Settings->MinRadius.Constant > Settings->MaxRadius.Constant)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("MinAboveMax", "Min Radius is {0} and Max Radius is {1}; Min Radius must not be above Max Radius."),
			FText::AsNumber(Settings->MinRadius.Constant), FText::AsNumber(Settings->MaxRadius.Constant))), Context);
		return true;
	}
	const bool bSolid = Settings->GridCells == EPCGVoxelPackGridCells::Solid;
	if (Settings->CellScoreWeight < 0.0)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE, FText::Format(
			LOCTEXT("ScoreWeight", "Cell Score Weight is {0}; it must not be negative."), FText::AsNumber(Settings->CellScoreWeight))), Context);
		return true;
	}

	// ---- 1. The grids. Each is solved on its own.
	const TArray<FPCGTaggedData> GridInputs = Context->InputData.GetInputsByPin(PCGVoxelPackPoints::GridLabel);
	if (GridInputs.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE,
			LOCTEXT("GridCount", "the Grid pin has 0 inputs; it needs at least one voxel set.")), Context);
		return true;
	}
	TArray<FPCGVoxelGrid> Grids;
	Grids.SetNum(GridInputs.Num());
	TArray<FGridState> States;
	States.SetNum(GridInputs.Num());
	for (int32 GridIndex = 0; GridIndex < GridInputs.Num(); ++GridIndex)
	{
		const UPCGBasePointData* GridPoints = Cast<const UPCGBasePointData>(GridInputs[GridIndex].Data);
		if (!FPCGVoxelGrid::Build(Context, GridPoints, Settings->Grid, FText::Format(LOCTEXT("GridTitle", "{0} (Grid)"), Title), GridIndex, Grids[GridIndex]))
		{
			return true;
		}
		FGridState& State = States[GridIndex];
		State.Grid = &Grids[GridIndex];
		State.bSolid = bSolid;
		State.AxisOn[0] = (Settings->Axes & static_cast<int32>(EPCGVoxelAxes::X)) != 0;
		State.AxisOn[1] = (Settings->Axes & static_cast<int32>(EPCGVoxelAxes::Y)) != 0;
		State.AxisOn[2] = (Settings->Axes & static_cast<int32>(EPCGVoxelAxes::Z)) != 0;
		State.ScoreWorth = bSolid ? FMath::Max(0.0, Settings->CellScoreWeight) * Grids[GridIndex].VoxelSize.GetMin() : 0.0;
		State.SupportMin = Grids[GridIndex].MinCell;
		State.SupportMax = Grids[GridIndex].MaxCell;
	}

	// ---- 2. The loose points: read and check everything before anything moves.
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	const int32 NodeSeed = Context->GetSeed();
	TArray<TArray<FPiece>> PiecesByInput;
	PiecesByInput.SetNum(Inputs.Num());
	TArray<bool> InputValid;
	InputValid.Init(false, Inputs.Num());
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Inputs[Index].Data);
		if (!Points)
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, LOCTEXT("NotPoints", "the input is not point data.")), Context);
			continue;
		}
		TArray<double> PositionSettle, RotationSettle;
		if (!ReadSettle(Context, Points, Settings->PositionSettle, NodeSeed, 1, PositionSettle, Title, Index, LOCTEXT("PositionSettle", "Position Settle"))
			|| !ReadSettle(Context, Points, Settings->RotationSettle, NodeSeed, 2, RotationSettle, Title, Index, LOCTEXT("RotationSettle", "Rotation Settle")))
		{
			continue;
		}
		TPCGUtilsPointValues<double> MaxRadii, MinRadii;
		FText ReadError;
		if (!Settings->MaxRadius.TryRead(Points, MaxRadii, ReadError, LOCTEXT("MaxRadiusLabel", "Max Radius")))
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, ReadError), Context);
			continue;
		}
		if (bUsesDistance && !Settings->MinRadius.TryRead(Points, MinRadii, ReadError, LOCTEXT("MinRadiusLabel", "Min Radius")))
		{
			PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, ReadError), Context);
			continue;
		}

		TArray<FVector> Spans;
		if (Settings->InChunks == EPCGVoxelInChunks::WholePiece && PCGVoxelPointIO::HasPointAttribute(Points, Settings->Grid.SpanAttribute))
		{
			FPCGAttributePropertyInputSelector Selector;
			Selector.SetAttributeName(Settings->Grid.SpanAttribute);
			if (!PCGVoxelPointIO::ReadPointValues<FVector>(Context, Points, Selector, Spans, Title, Index,
				LOCTEXT("SpanLabel", "Span Attribute"), LOCTEXT("SpanType", "a Vector of whole numbers")))
			{
				continue;
			}
		}

		const TConstPCGValueRange<FTransform> Transforms = Points->GetConstTransformValueRange();
		TArray<FPiece>& Pieces = PiecesByInput[Index];
		Pieces.SetNum(Points->GetNumPoints());
		bool bFailed = false;
		for (int32 Point = 0; Point < Pieces.Num() && !bFailed; ++Point)
		{
			FPiece& Piece = Pieces[Point];
			Piece.Input = Index;
			Piece.Point = Point;
			Piece.Original = Transforms[Point];
			Piece.Location = Piece.Original.GetLocation();
			Piece.Rotation = Piece.Original.GetRotation();
			Piece.PositionSettle = PositionSettle[Point];
			Piece.RotationSettle = RotationSettle[Point];
			if (!Spans.IsEmpty())
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					if (!PCGVoxel::ToSpan(Spans[Point][Axis], Piece.Span[Axis]))
					{
						PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
							LOCTEXT("SpanValue", "point {0}: '{1}' is {2}; a span must be whole numbers of cells, each at least 1."),
							FText::AsNumber(Point), FText::FromName(Settings->Grid.SpanAttribute), FText::FromString(Spans[Point].ToString()))), Context);
						bFailed = true;
						break;
					}
				}
				if (bFailed)
				{
					break;
				}
			}

			Piece.MaxRadius = MaxRadii.Get(Point);
			if (!(Piece.MaxRadius > 0.0))
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
					LOCTEXT("PointRadius", "point {0}: Max Radius is {1}; it must be greater than 0."),
					FText::AsNumber(Point), FText::AsNumber(Piece.MaxRadius))), Context);
				bFailed = true;
				break;
			}
			Piece.MinRadius = bUsesDistance ? MinRadii.Get(Point) : 0.0;
			if (Piece.MinRadius > Piece.MaxRadius)
			{
				PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, Index, FText::Format(
					LOCTEXT("PointMinAboveMax", "point {0}: Min Radius is {1} and Max Radius is {2}; Min Radius must not be above Max Radius."),
					FText::AsNumber(Point), FText::AsNumber(Piece.MinRadius), FText::AsNumber(Piece.MaxRadius))), Context);
				bFailed = true;
				break;
			}
		}
		if (bFailed)
		{
			Pieces.Reset();
			continue;
		}
		InputValid[Index] = true;
	}

	// ---- 3. Each point picks the grid with the nearest free cell, measured before anything is packed.
	TArray<FPiece*> AllPieces;
	for (TArray<FPiece>& Pieces : PiecesByInput)
	{
		for (FPiece& Piece : Pieces)
		{
			Piece.Global = AllPieces.Add(&Piece);
		}
	}
	const bool bPositionFromDistance = Settings->PositionSettle.Source == EPCGVoxelSettleSource::Distance;
	ParallelFor(AllPieces.Num(), [&AllPieces, &States, bPositionFromDistance](int32 PieceIndex)
	{
		FPiece& Piece = *AllPieces[PieceIndex];
		double NearestBody = 0.0;
		int32 NearestBodyGrid = INDEX_NONE;
		for (int32 GridIndex = 0; GridIndex < States.Num(); ++GridIndex)
		{
			const FGridState& State = States[GridIndex];
			const FPCGVoxelGrid& Grid = *State.Grid;
			if (Grid.NumCells() == 0)
			{
				continue;
			}
			FIntVector First;
			double Distance = 0.0;
			bool bCapped = false;
			if (FindPath(State, Piece.Original.GetLocation(), Piece.Span, Piece.MaxRadius, First, Distance, nullptr, bCapped))
			{
				if (!Piece.bFoundBeforePacking || Distance < Piece.DistanceBeforePacking)
				{
					Piece.bFoundBeforePacking = true;
					Piece.DistanceBeforePacking = Distance;
					Piece.GridIndex = GridIndex;
				}
				continue;
			}
			// No cell yet: it may still find one once earlier points have built out toward it. Remember the nearest body.
			const FVector Exact = Grid.GridToWorld.InverseTransformPositionNoScale(Piece.Original.GetLocation()) / Grid.VoxelSize;
			const FVector Lo(Grid.MinCell);
			const FVector Hi(Grid.MaxCell);
			const FVector Clamped(FMath::Clamp(Exact.X, Lo.X, Hi.X), FMath::Clamp(Exact.Y, Lo.Y, Hi.Y), FMath::Clamp(Exact.Z, Lo.Z, Hi.Z));
			const double ToBody = ((Clamped - Exact) * Grid.VoxelSize).Size();
			if (NearestBodyGrid == INDEX_NONE || ToBody < NearestBody)
			{
				NearestBody = ToBody;
				NearestBodyGrid = GridIndex;
			}
		}
		if (!Piece.bFoundBeforePacking)
		{
			Piece.GridIndex = NearestBodyGrid;
			Piece.DistanceBeforePacking = NearestBody;
		}
		Piece.SettleBeforePacking = bPositionFromDistance
			? DistanceSettle(Piece.DistanceBeforePacking, Piece.MinRadius, Piece.MaxRadius) : Piece.PositionSettle;
	});
	for (FPiece* Piece : AllPieces)
	{
		if (Piece->GridIndex != INDEX_NONE)
		{
			States[Piece->GridIndex].Pieces.Add(Piece);
		}
		else
		{
			Piece->bRemoved = Settings->UnpackedPoints == EPCGVoxelUnpackedPoints::Remove;
		}
	}

	// ---- 4. Pack, one grid per thread. Within a grid points move one after another.
	FSolveOptions Options;
	Options.bPreventOverlaps = Settings->bPreventOverlaps;
	Options.UnresolvedOverlap = Settings->UnresolvedOverlap;
	Options.bRemoveUnpacked = Settings->UnpackedPoints == EPCGVoxelUnpackedPoints::Remove;
	Options.bPositionFromDistance = bPositionFromDistance;
	Options.bRotationFromDistance = Settings->RotationSettle.Source == EPCGVoxelSettleSource::Distance;
	Options.bKeepPaths = Settings->bOutputPaths;
	const bool bSorted = Settings->Order != EPCGVoxelPackOrder::InputOrder;
	const bool bMostSettledFirst = Settings->Order == EPCGVoxelPackOrder::MostSettledFirst;
	ParallelFor(States.Num(), [&States, &Options, bSorted, bMostSettledFirst](int32 GridIndex)
	{
		FGridState& State = States[GridIndex];
		if (bSorted)
		{
			// Points with a cell in reach go first (most settled first if asked, then nearest); the rest follow,
			// nearest to the body first.
			State.Pieces.Sort([bMostSettledFirst](const FPiece& A, const FPiece& B)
			{
				if (A.bFoundBeforePacking != B.bFoundBeforePacking)
				{
					return A.bFoundBeforePacking;
				}
				if (bMostSettledFirst && A.bFoundBeforePacking && A.SettleBeforePacking != B.SettleBeforePacking)
				{
					return A.SettleBeforePacking > B.SettleBeforePacking;
				}
				return A.DistanceBeforePacking != B.DistanceBeforePacking ? A.DistanceBeforePacking < B.DistanceBeforePacking : A.Global < B.Global;
			});
		}
		SolveGrid(State, Options);
	});
	for (int32 GridIndex = 0; GridIndex < States.Num(); ++GridIndex)
	{
		if (States[GridIndex].bSearchCapped)
		{
			PCGLog::LogWarningOnGraph(PCGVoxel::FormatError(Title, GridIndex, FText::Format(
				LOCTEXT("SearchCapped", "Grid: at least one point looked at {0} cells without reaching a free one and was left unpacked. Lower Max Radius, or check that the free cells are not sealed off from the points."),
				FText::AsNumber(MaxSearchCells))), Context);
		}
	}

	// ---- 5. Out: the In points. Packed ones are moved; the rest are exactly as they came in.
	const bool bWriteOverlapping = Settings->bPreventOverlaps && Settings->UnresolvedOverlap == EPCGVoxelUnresolvedOverlap::Keep;
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (!InputValid[Index])
		{
			continue;
		}
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Inputs[Index].Data);
		const TArray<FPiece>& Pieces = PiecesByInput[Index];
		TArray<int32> Read, Write;
		for (const FPiece& Piece : Pieces)
		{
			if (!Piece.bRemoved)
			{
				Write.Add(Read.Num());
				Read.Add(Piece.Point);
			}
		}

		UPCGBasePointData* Out = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		Out->InitializeFromDataWithParams(FPCGInitializeFromDataParams(Points));
		Out->SetNumPoints(Read.Num(), /*bInitializeValues=*/false);
		Out->AllocateProperties(Points->GetAllocatedProperties() | EPCGPointNativeProperties::Transform
			| EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::MetadataEntry);
		Points->CopyPointsTo(Out, Read, Write);

		TPCGValueRange<FTransform> Transforms = Out->GetTransformValueRange();
		TPCGValueRange<FVector> Mins = Out->GetBoundsMinValueRange();
		TPCGValueRange<FVector> Maxs = Out->GetBoundsMaxValueRange();
		TArray<bool> Packed, Overlapping;
		TArray<int32> Targets, Orders, Parents, GridIndices;
		TArray<float> Settles;
		int32 NumPathPoints = 0;
		for (int32 OutIndex = 0; OutIndex < Read.Num(); ++OutIndex)
		{
			const FPiece& Piece = Pieces[Read[OutIndex]];
			if (Piece.bPacked)
			{
				FTransform& Transform = Transforms[OutIndex];
				Transform.SetLocation(Piece.Location);
				Transform.SetRotation(Piece.Rotation);
				if (Settings->bSetBounds)
				{
					Transform.SetScale3D(FVector::OneVector);
					Mins[OutIndex] = -Piece.Half;
					Maxs[OutIndex] = Piece.Half;
				}
				NumPathPoints += Piece.Travelled.Num();
			}
			Packed.Add(Piece.bPacked);
			Targets.Add(Piece.bPacked ? Piece.TargetIndex : INDEX_NONE);
			Settles.Add(static_cast<float>(Piece.bPacked ? Piece.UsedSettle : 0.0));
			Orders.Add(Piece.bPacked ? Piece.Order : INDEX_NONE);
			Parents.Add(Piece.bPacked ? Piece.Parent : INDEX_NONE);
			GridIndices.Add(Piece.bPacked ? Piece.GridIndex : INDEX_NONE);
			Overlapping.Add(Piece.bOverlapping);
		}

		PCGVoxelPointIO::MakeEntriesUnique(Out);
		PCGVoxelPointIO::WritePointAttribute<bool>(Out, Settings->PackedAttribute, false, Packed);
		PCGVoxelPointIO::WritePointAttribute<int32>(Out, Settings->TargetIndexAttribute, INDEX_NONE, Targets);
		PCGVoxelPointIO::WritePointAttribute<float>(Out, Settings->SettleAttribute, 0.0f, Settles);
		PCGVoxelPointIO::WritePointAttribute<int32>(Out, Settings->OrderAttribute, INDEX_NONE, Orders);
		PCGVoxelPointIO::WritePointAttribute<int32>(Out, Settings->ParentAttribute, INDEX_NONE, Parents);
		PCGVoxelPointIO::WritePointAttribute<int32>(Out, Settings->GridIndexAttribute, INDEX_NONE, GridIndices);
		if (bWriteOverlapping)
		{
			PCGVoxelPointIO::WritePointAttribute<bool>(Out, Settings->OverlappingAttribute, false, Overlapping);
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Inputs[Index]);
		Output.Data = Out;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;

		// Paths: every packed point's route, each path point a copy of its In point.
		if (!Settings->bOutputPaths)
		{
			continue;
		}
		TArray<int32> PathRead, PathWrite, PathOwner, PathOrder;
		TArray<float> PathAlpha;
		TArray<FVector> PathLocation;
		TArray<FQuat> PathRotation;
		PathRead.Reserve(NumPathPoints);
		for (int32 OutIndex = 0; OutIndex < Read.Num(); ++OutIndex)
		{
			const FPiece& Piece = Pieces[Read[OutIndex]];
			if (!Piece.bPacked || Piece.Travelled.IsEmpty())
			{
				continue;
			}
			double Total = 0.0;
			for (int32 Vertex = 1; Vertex < Piece.Travelled.Num(); ++Vertex)
			{
				Total += FVector::Dist(Piece.Travelled[Vertex - 1], Piece.Travelled[Vertex]);
			}
			double Travelled = 0.0;
			for (int32 Vertex = 0; Vertex < Piece.Travelled.Num(); ++Vertex)
			{
				Travelled += Vertex > 0 ? FVector::Dist(Piece.Travelled[Vertex - 1], Piece.Travelled[Vertex]) : 0.0;
				const bool bLast = Vertex == Piece.Travelled.Num() - 1;
				const double Alpha = bLast ? 1.0 : (Total > 0.0 ? Travelled / Total : 0.0);
				PathWrite.Add(PathRead.Num());
				PathRead.Add(Piece.Point);
				PathOwner.Add(OutIndex);
				PathOrder.Add(Piece.Order);
				PathAlpha.Add(static_cast<float>(Alpha));
				PathLocation.Add(Piece.Travelled[Vertex]);
				PathRotation.Add(FQuat::Slerp(Piece.Original.GetRotation(), Piece.Rotation, Alpha).GetNormalized());
			}
		}
		UPCGBasePointData* Paths = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		Paths->InitializeFromDataWithParams(FPCGInitializeFromDataParams(Points));
		Paths->SetNumPoints(PathRead.Num(), /*bInitializeValues=*/false);
		Paths->AllocateProperties(Points->GetAllocatedProperties() | EPCGPointNativeProperties::Transform
			| EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::MetadataEntry);
		Points->CopyPointsTo(Paths, PathRead, PathWrite);
		TPCGValueRange<FTransform> PathTransforms = Paths->GetTransformValueRange();
		TPCGValueRange<FVector> PathMins = Paths->GetBoundsMinValueRange();
		TPCGValueRange<FVector> PathMaxs = Paths->GetBoundsMaxValueRange();
		for (int32 PathPoint = 0; PathPoint < PathRead.Num(); ++PathPoint)
		{
			FTransform& Transform = PathTransforms[PathPoint];
			Transform.SetLocation(PathLocation[PathPoint]);
			Transform.SetRotation(PathRotation[PathPoint]);
			if (Settings->bSetBounds)
			{
				const FVector Half = Pieces[PathRead[PathPoint]].Half;
				Transform.SetScale3D(FVector::OneVector);
				PathMins[PathPoint] = -Half;
				PathMaxs[PathPoint] = Half;
			}
		}
		PCGVoxelPointIO::MakeEntriesUnique(Paths);
		PCGVoxelPointIO::WritePointAttribute<int32>(Paths, Settings->PathPointIndexAttribute, INDEX_NONE, PathOwner);
		PCGVoxelPointIO::WritePointAttribute<float>(Paths, Settings->PathAlphaAttribute, 0.0f, PathAlpha);
		PCGVoxelPointIO::WritePointAttribute<int32>(Paths, Settings->OrderAttribute, INDEX_NONE, PathOrder);
		FPCGTaggedData& PathsOutput = Context->OutputData.TaggedData.Emplace_GetRef(Inputs[Index]);
		PathsOutput.Data = Paths;
		PathsOutput.Pin = PCGVoxelPackPoints::PathsLabel;
	}

	// ---- 6. Unfilled Cells, one per Grid input (only when its pin is shown).
	if (!Settings->bOutputUnfilledCells)
	{
		return true;
	}
	for (int32 GridIndex = 0; GridIndex < States.Num(); ++GridIndex)
	{
		const FPCGVoxelGrid& Grid = Grids[GridIndex];
		const TSet<FIntVector>& Claimed = States[GridIndex].Claimed;
		const UPCGBasePointData* GridPoints = Cast<const UPCGBasePointData>(GridInputs[GridIndex].Data);
		TArray<FPCGVoxelCellOut> Unfilled;
		const bool bKeepChunks = Settings->UnfilledChunks == EPCGVoxelChunkOutput::Keep && Grid.bChunked;
		for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
		{
			if (!Grid.PointUsed[Point])
			{
				continue;
			}
			const FIntVector First = Grid.PointFirst[Point];
			const FIntVector Span = Grid.PointSpan[Point];
			TArray<FIntVector, TInlineAllocator<8>> Free;
			for (int32 Z = 0; Z < Span.Z; ++Z)
			{
				for (int32 Y = 0; Y < Span.Y; ++Y)
				{
					for (int32 X = 0; X < Span.X; ++X)
					{
						const FIntVector Cell = First + FIntVector(X, Y, Z);
						if (!Claimed.Contains(Cell))
						{
							Free.Add(Cell);
						}
					}
				}
			}
			if (bKeepChunks && Free.Num() == Span.X * Span.Y * Span.Z)
			{
				Unfilled.Add({ Point, First, Span });
				continue;
			}
			for (const FIntVector& Cell : Free)
			{
				Unfilled.Add({ Point, Cell, FIntVector(1) });
			}
		}
		FPCGTaggedData& UnfilledOutput = Context->OutputData.TaggedData.Emplace_GetRef(GridInputs[GridIndex]);
		UPCGBasePointData* UnfilledData = PCGVoxelPointIO::WriteCells(Context, GridPoints, Grid, Unfilled, Settings->Grid.SpanAttribute, bKeepChunks);
		// Surrounded by the whole grid, packed or not: packing fills slots, it does not change the grid.
		PCGVoxelPointIO::RefreshSurrounded(GridPoints, UnfilledData, Settings->Grid.SurroundedAttribute, Unfilled, [&Grid](const FIntVector& Cell) { return Grid.IsOccupied(Cell); });
		UnfilledOutput.Data = UnfilledData;
		UnfilledOutput.Pin = PCGVoxelPackPoints::UnfilledLabel;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
