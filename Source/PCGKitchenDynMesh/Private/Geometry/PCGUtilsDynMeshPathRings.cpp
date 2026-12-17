// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshPathRings.h"

#include "CompGeom/Delaunay2.h"

namespace
{
	using namespace UE::Geometry;

	/** One level's points, de-duplicated, as indices into the output's point list, and its loop edges. */
	struct FLevelPoints
	{
		TArray<int32> Points;
		TArray<FIndex2i> Edges;
	};

	FLevelPoints AddLevel(const PCGUtilsDynMeshPathRings::FLevel& Level, int32 LevelIndex, double Tolerance,
		PCGUtilsDynMeshPathRings::FOutput& Output)
	{
		FLevelPoints Result;
		const double CellSize = FMath::Max(Tolerance, UE_DOUBLE_SMALL_NUMBER);
		TMap<FIntVector, int32> PointAt;
		for (int32 LoopIndex = 0; LoopIndex < Level.Loops.Num(); ++LoopIndex)
		{
			const TArray<FVector3d>& Loop = Level.Loops[LoopIndex];
			TArray<int32> LoopPoints;
			LoopPoints.Reserve(Loop.Num());
			for (int32 Index = 0; Index < Loop.Num(); ++Index)
			{
				const FVector3d& Position = Loop[Index];
				const FIntVector Cell(
					FMath::RoundToInt32(Position.X / CellSize),
					FMath::RoundToInt32(Position.Y / CellSize),
					FMath::RoundToInt32(Position.Z / CellSize));
				int32 PointIndex = INDEX_NONE;
				if (const int32* Existing = PointAt.Find(Cell))
				{
					PointIndex = *Existing;
				}
				else
				{
					PointIndex = Output.Points.Add(Position);
					Output.Sources.Add({ LevelIndex, LoopIndex, Index });
					PointAt.Add(Cell, PointIndex);
					Result.Points.Add(PointIndex);
				}
				LoopPoints.Add(PointIndex);
			}
			for (int32 Index = 0; Index < LoopPoints.Num(); ++Index)
			{
				const int32 A = LoopPoints[Index];
				const int32 B = LoopPoints[(Index + 1) % LoopPoints.Num()];
				if (A != B) { Result.Edges.Add(FIndex2i(A, B)); }
			}
		}
		return Result;
	}

	/**
	 * Fills the area the given levels bound by crossing parity. Triangles come back as indices into the output's point
	 * list. False when the edges cannot all be kept (they cross) or nothing is filled.
	 */
	bool FillLevels(TConstArrayView<const FLevelPoints*> Levels, TConstArrayView<FVector2d> AllPoints2D,
		TArray<FIndex3i>& OutTriangles, double& OutArea)
	{
		TArray<int32> Global;
		TMap<int32, int32> Local;
		TArray<FVector2d> Points;
		TArray<FIndex2i> Edges;
		for (const FLevelPoints* Level : Levels)
		{
			for (const int32 PointIndex : Level->Points)
			{
				Local.Add(PointIndex, Points.Num());
				Points.Add(AllPoints2D[PointIndex]);
				Global.Add(PointIndex);
			}
		}
		for (const FLevelPoints* Level : Levels)
		{
			for (const FIndex2i& Edge : Level->Edges) { Edges.Add(FIndex2i(Local[Edge.A], Local[Edge.B])); }
		}
		if (Points.Num() < 3 || Edges.Num() < 3) { return false; }

		FDelaunay2 Delaunay;
		// Two levels can share a place (an offset of zero width somewhere); the triangulation then uses one of the two
		// points and the edges of the other are read as going to it.
		Delaunay.bAutomaticallyFixEdgesToDuplicateVertices = true;
		Delaunay.bValidateEdges = true;
		TArray<FIndex3i> Triangles;
		if (!Delaunay.Triangulate(Points, Edges) ||
			!Delaunay.GetFilledTriangles(Triangles, Edges, FDelaunay2::EFillMode::OddWinding) ||
			Triangles.IsEmpty())
		{
			return false;
		}

		OutArea = 0.0;
		OutTriangles.Reset(Triangles.Num());
		for (const FIndex3i& Triangle : Triangles)
		{
			const FVector2d& A = Points[Triangle.A];
			const FVector2d& B = Points[Triangle.B];
			const FVector2d& C = Points[Triangle.C];
			OutArea += 0.5 * FMath::Abs((B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X));
			OutTriangles.Add(FIndex3i(Global[Triangle.A], Global[Triangle.B], Global[Triangle.C]));
		}
		return true;
	}
}

void PCGUtilsDynMeshPathRings::ProjectLoops(const UE::Geometry::FFrame3d& Frame, TConstArrayView<TArray<FVector3d>> Loops,
	TArray<TArray<FVector2d>>& OutLoops)
{
	OutLoops.Reset(Loops.Num());
	for (const TArray<FVector3d>& Loop : Loops)
	{
		TArray<FVector2d>& Out = OutLoops.AddDefaulted_GetRef();
		Out.Reserve(Loop.Num());
		for (const FVector3d& Position : Loop) { Out.Add(Frame.ToPlaneUV(Position, 2)); }
	}
}

bool PCGUtilsDynMeshPathRings::IsInsideLoops(const FVector2d& Point, TConstArrayView<TArray<FVector2d>> Loops)
{
	bool bInside = false;
	for (const TArray<FVector2d>& Loop : Loops)
	{
		const int32 Num = Loop.Num();
		for (int32 Index = 0, Previous = Num - 1; Index < Num; Previous = Index++)
		{
			const FVector2d& A = Loop[Index];
			const FVector2d& B = Loop[Previous];
			if ((A.Y > Point.Y) != (B.Y > Point.Y) &&
				Point.X < (B.X - A.X) * (Point.Y - A.Y) / (B.Y - A.Y) + A.X)
			{
				bInside = !bInside;
			}
		}
	}
	return bInside;
}

double PCGUtilsDynMeshPathRings::FractionInside(TConstArrayView<TArray<FVector2d>> Points, TConstArrayView<TArray<FVector2d>> Loops)
{
	int32 NumPoints = 0;
	int32 NumInside = 0;
	for (const TArray<FVector2d>& Loop : Points)
	{
		for (const FVector2d& Point : Loop)
		{
			++NumPoints;
			NumInside += IsInsideLoops(Point, Loops) ? 1 : 0;
		}
	}
	return NumPoints > 0 ? double(NumInside) / double(NumPoints) : 0.0;
}

bool PCGUtilsDynMeshPathRings::Build(const FInput& Input, FOutput& Output)
{
	Output = FOutput();

	TArray<FLevelPoints> Levels;
	Levels.Add(AddLevel(Input.Rim, 0, Input.Tolerance, Output));
	Output.NumRimPoints = Output.Points.Num();
	for (int32 LevelIndex = 0; LevelIndex < Input.Levels.Num(); ++LevelIndex)
	{
		Levels.Add(AddLevel(Input.Levels[LevelIndex], LevelIndex + 1, Input.Tolerance, Output));
	}

	TArray<FVector2d> Points2D;
	Points2D.Reserve(Output.Points.Num());
	for (const FVector3d& Position : Output.Points) { Points2D.Add(Input.Frame.ToPlaneUV(Position, 2)); }

	auto Fail = [&Output](FString&& Error)
	{
		Output.Triangles.Reset();
		Output.TriangleRing.Reset();
		Output.Error = MoveTemp(Error);
		return false;
	};

	for (int32 Ring = 0; Ring + 1 < Levels.Num(); ++Ring)
	{
		const FLevelPoints* Pair[] = { &Levels[Ring], &Levels[Ring + 1] };
		TArray<FIndex3i> Triangles;
		double Area = 0.0;
		if (!FillLevels(Pair, Points2D, Triangles, Area))
		{
			return Fail(Ring == 0
				? FString::Printf(TEXT("the area between the rim (%d points) and the first level of paths (%d points) could not be triangulated: on the selection's plane the paths cross the rim, each other or themselves"),
					Levels[0].Points.Num(), Levels[1].Points.Num())
				: FString::Printf(TEXT("the area between path levels %d (%d points) and %d (%d points) could not be triangulated: on the selection's plane the paths of the two levels cross each other or themselves"),
					Ring - 1, Levels[Ring].Points.Num(), Ring, Levels[Ring + 1].Points.Num()));
		}
		for (const FIndex3i& Triangle : Triangles)
		{
			Output.Triangles.Add(Triangle);
			Output.TriangleRing.Add(Ring);
		}
	}

	if (Input.bFillInside)
	{
		// Whichever of the rim and the last level is the smaller area is the inside one: the last level for an inset,
		// the rim for an outset.
		const FLevelPoints* RimOnly[] = { &Levels[0] };
		const FLevelPoints* LastOnly[] = { &Levels.Last() };
		TArray<FIndex3i> RimTriangles;
		TArray<FIndex3i> LastTriangles;
		double RimArea = 0.0;
		double LastArea = 0.0;
		const bool bRimFilled = FillLevels(RimOnly, Points2D, RimTriangles, RimArea);
		const bool bLastFilled = Levels.Num() == 1 ? bRimFilled : FillLevels(LastOnly, Points2D, LastTriangles, LastArea);
		if (Levels.Num() == 1)
		{
			LastTriangles = RimTriangles;
			LastArea = RimArea;
		}

		Output.bOutward = bRimFilled && bLastFilled && Levels.Num() > 1 && RimArea < LastArea;
		const bool bUseRim = Output.bOutward;
		if (!(bUseRim ? bRimFilled : bLastFilled))
		{
			return Fail(FString::Printf(TEXT("the area inside the last level of paths (%d points) could not be triangulated: on the selection's plane its paths cross each other or themselves"),
				Levels.Last().Points.Num()));
		}
		for (const FIndex3i& Triangle : bUseRim ? RimTriangles : LastTriangles)
		{
			Output.Triangles.Add(Triangle);
			Output.TriangleRing.Add(Input.Levels.Num());
		}
	}
	else if (Levels.Num() > 1)
	{
		// Still wanted by callers that pick a normal direction or report what happened.
		const FLevelPoints* RimOnly[] = { &Levels[0] };
		const FLevelPoints* LastOnly[] = { &Levels.Last() };
		TArray<FIndex3i> Unused;
		double RimArea = 0.0;
		double LastArea = 0.0;
		Output.bOutward = FillLevels(RimOnly, Points2D, Unused, RimArea) && FillLevels(LastOnly, Points2D, Unused, LastArea)
			&& RimArea < LastArea;
	}

	if (Output.Triangles.IsEmpty())
	{
		return Fail(TEXT("there was nothing to fill: no paths were given and Fill Inside is off"));
	}
	return true;
}
