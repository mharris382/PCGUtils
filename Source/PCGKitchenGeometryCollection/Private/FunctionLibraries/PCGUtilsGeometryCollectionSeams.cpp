// Copyright Max Harris

#include "FunctionLibraries/PCGUtilsGeometryCollectionSeams.h"

#include "Adjacency/PCGUtilsAdjacency.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"

namespace
{
	using FSeamOwners = TArray<int32, TInlineAllocator<2>>;

	uint64 SeamEdgeKey(int32 A, int32 B)
	{
		return (static_cast<uint64>(FMath::Min(A, B)) << 32) | static_cast<uint32>(FMath::Max(A, B));
	}

	/** Welds positions closer than Tolerance: the first position of a group stands for it. */
	struct FSeamWelder
	{
		explicit FSeamWelder(double InTolerance) : Tolerance(FMath::Max(InTolerance, UE_DOUBLE_SMALL_NUMBER)) {}

		int32 FindOrAdd(const FVector& Position)
		{
			const FIntVector Cell(FMath::FloorToInt32(Position.X / Tolerance), FMath::FloorToInt32(Position.Y / Tolerance),
				FMath::FloorToInt32(Position.Z / Tolerance));
			const double ToleranceSquared = Tolerance * Tolerance;
			for (int32 X = -1; X <= 1; ++X)
			{
				for (int32 Y = -1; Y <= 1; ++Y)
				{
					for (int32 Z = -1; Z <= 1; ++Z)
					{
						if (const TArray<int32, TInlineAllocator<2>>* Found = Cells.Find(Cell + FIntVector(X, Y, Z)))
						{
							for (const int32 Index : *Found)
							{
								if (FVector::DistSquared(Positions[Index], Position) <= ToleranceSquared)
								{
									return Index;
								}
							}
						}
					}
				}
			}
			const int32 Index = Positions.Add(Position);
			Cells.FindOrAdd(Cell).Add(Index);
			return Index;
		}

		double Tolerance;
		TArray<FVector> Positions;
		TMap<FIntVector, TArray<int32, TInlineAllocator<2>>> Cells;
	};

	struct FSeamLocalEdge
	{
		int32 A = INDEX_NONE;
		int32 B = INDEX_NONE;
		int32 ExteriorFaces = 0;
		int32 InteriorFaces = 0;
		/** Sum of the exterior faces' normals, weighted by area, in bone space. */
		FVector ExteriorNormal = FVector::ZeroVector;
	};

	void SeamAddOwner(FSeamOwners& Owners, int32 Bone)
	{
		if (!Owners.Contains(Bone))
		{
			Owners.Add(Bone);
		}
	}
}

namespace PCGUtilsGeometryCollectionSeams
{
	void Build(const FGeometryCollection& Collection, TConstArrayView<int32> Pieces, TConstArrayView<FTransform> GlobalTransforms,
		const FOptions& Options, FGraph& OutGraph)
	{
		OutGraph = FGraph();

		FSeamWelder Merged(Options.MergeTolerance);
		TArray<FSeamOwners> VertexOwners;
		TArray<FSeamOwners> EdgeOwners;
		TMap<uint64, int32> EdgeByKey;

		for (const int32 Bone : Pieces)
		{
			if (!PCGUtilsGeometryCollectionHierarchy::IsPiece(Collection, Bone) || !GlobalTransforms.IsValidIndex(Bone))
			{
				continue;
			}
			const int32 Geometry = Collection.TransformToGeometryIndex[Bone];
			const int32 FaceStart = Collection.FaceStart[Geometry];
			const int32 FaceEnd = FaceStart + Collection.FaceCount[Geometry];

			// Weld this piece's corners, then count the faces on each welded edge.
			FSeamWelder Local(Options.WeldTolerance);
			TArray<FSeamLocalEdge> LocalEdges;
			TMap<uint64, int32> LocalEdgeByKey;
			TBitArray<> bTouchesInterior;
			bool bAnyInterior = false;

			for (int32 Face = FaceStart; Face < FaceEnd; ++Face)
			{
				if (Options.bVisibleFacesOnly && !Collection.Visible[Face])
				{
					continue;
				}
				const FIntVector& Corners = Collection.Indices[Face];
				const FVector P0(Collection.Vertex[Corners.X]), P1(Collection.Vertex[Corners.Y]), P2(Collection.Vertex[Corners.Z]);
				const int32 Ids[3] = {Local.FindOrAdd(P0), Local.FindOrAdd(P1), Local.FindOrAdd(P2)};
				if (Ids[0] == Ids[1] || Ids[1] == Ids[2] || Ids[2] == Ids[0])
				{
					continue;
				}
				const bool bInterior = Collection.Internal[Face];
				bAnyInterior |= bInterior;
				// Unreal's faces wind clockwise seen from outside, so the outward normal is this way round.
				const FVector AreaNormal = FVector::CrossProduct(P2 - P0, P1 - P0);
				if (bTouchesInterior.Num() < Local.Positions.Num())
				{
					bTouchesInterior.Add(false, Local.Positions.Num() - bTouchesInterior.Num());
				}
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 A = Ids[Corner], B = Ids[(Corner + 1) % 3];
					if (bInterior)
					{
						bTouchesInterior[A] = true;
					}
					const uint64 Key = SeamEdgeKey(A, B);
					int32 EdgeIndex;
					if (const int32* Found = LocalEdgeByKey.Find(Key))
					{
						EdgeIndex = *Found;
					}
					else
					{
						EdgeIndex = LocalEdges.AddDefaulted();
						LocalEdges[EdgeIndex].A = FMath::Min(A, B);
						LocalEdges[EdgeIndex].B = FMath::Max(A, B);
						LocalEdgeByKey.Add(Key, EdgeIndex);
					}
					FSeamLocalEdge& Edge = LocalEdges[EdgeIndex];
					if (bInterior)
					{
						++Edge.InteriorFaces;
					}
					else
					{
						++Edge.ExteriorFaces;
						Edge.ExteriorNormal += AreaNormal;
					}
				}
			}
			if (!bAnyInterior)
			{
				continue;
			}

			const FTransform& ToCollection = GlobalTransforms[Bone];
			// This piece's welded corners as graph vertices, made when a seam edge first uses them.
			TArray<int32> GraphVertex;
			GraphVertex.Init(INDEX_NONE, Local.Positions.Num());
			auto ToGraphVertex = [&](int32 LocalId)
			{
				if (GraphVertex[LocalId] == INDEX_NONE)
				{
					const FVector Position = ToCollection.TransformPosition(Local.Positions[LocalId]);
					int32 Index;
					if (Options.bMergeCoincident)
					{
						Index = Merged.FindOrAdd(Position);
						if (Index == OutGraph.Positions.Num())
						{
							OutGraph.Positions.Add(Position);
						}
					}
					else
					{
						Index = OutGraph.Positions.Add(Position);
					}
					if (VertexOwners.Num() < OutGraph.Positions.Num())
					{
						VertexOwners.SetNum(OutGraph.Positions.Num());
						OutGraph.Normals.SetNumZeroed(OutGraph.Positions.Num());
					}
					SeamAddOwner(VertexOwners[Index], Bone);
					GraphVertex[LocalId] = Index;
				}
				return GraphVertex[LocalId];
			};

			for (const FSeamLocalEdge& Edge : LocalEdges)
			{
				const bool bShared = Edge.ExteriorFaces > 0 && Edge.InteriorFaces > 0;
				const bool bRim = Edge.ExteriorFaces == 1 && Edge.InteriorFaces == 0 && bTouchesInterior[Edge.A] && bTouchesInterior[Edge.B];
				if (!bShared && !bRim)
				{
					continue;
				}
				const int32 A = ToGraphVertex(Edge.A), B = ToGraphVertex(Edge.B);
				if (A == B)
				{
					continue;
				}
				const FVector Normal = ToCollection.TransformVectorNoScale(Edge.ExteriorNormal).GetSafeNormal();
				const uint64 Key = SeamEdgeKey(A, B);
				int32 EdgeIndex;
				if (const int32* Found = EdgeByKey.Find(Key))
				{
					EdgeIndex = *Found;
					OutGraph.EdgeNormals[EdgeIndex] += Normal;
				}
				else
				{
					EdgeIndex = OutGraph.Edges.Emplace(FMath::Min(A, B), FMath::Max(A, B));
					OutGraph.EdgeNormals.Add(Normal);
					EdgeOwners.AddDefaulted();
					EdgeByKey.Add(Key, EdgeIndex);
				}
				SeamAddOwner(EdgeOwners[EdgeIndex], Bone);
				OutGraph.Normals[A] += Normal;
				OutGraph.Normals[B] += Normal;
			}
		}

		// Vertices that no seam edge kept cannot exist: they are only made by one. Finish the per-element facts.
		auto Finish = [](TArray<FSeamOwners>& Owners, TArray<int32>& OutLowest, TArray<int32>* OutNext, TArray<int32>& OutCount)
		{
			OutLowest.Reserve(Owners.Num());
			OutCount.Reserve(Owners.Num());
			for (FSeamOwners& Set : Owners)
			{
				Set.Sort();
				OutLowest.Add(Set.IsEmpty() ? INDEX_NONE : Set[0]);
				OutCount.Add(Set.Num());
				if (OutNext)
				{
					OutNext->Add(Set.Num() > 1 ? Set[1] : INDEX_NONE);
				}
			}
		};
		Finish(VertexOwners, OutGraph.VertexBone, nullptr, OutGraph.VertexBoneCount);
		Finish(EdgeOwners, OutGraph.EdgeBone, &OutGraph.EdgeOtherBone, OutGraph.EdgeBoneCount);
		for (FVector& Normal : OutGraph.Normals)
		{
			Normal = Normal.GetSafeNormal();
		}
		for (FVector& Normal : OutGraph.EdgeNormals)
		{
			Normal = Normal.GetSafeNormal();
		}
	}

	void SplitIntoPaths(const FGraph& Graph, TArray<FPath>& OutPaths)
	{
		OutPaths.Reset();
		if (Graph.IsEmpty())
		{
			return;
		}

		FPCGUtilsAdjacency Adjacency;
		Adjacency.BuildFromPairs(Graph.Positions.Num(), Graph.Edges);
		TArray<FPCGUtilsAdjacencyChain> Chains;
		PCGUtilsAdjacencyOps::SplitIntoChains(Adjacency, Chains);

		TMap<uint64, int32> EdgeByKey;
		EdgeByKey.Reserve(Graph.Edges.Num());
		for (int32 Edge = 0; Edge < Graph.Edges.Num(); ++Edge)
		{
			EdgeByKey.Add(SeamEdgeKey(Graph.Edges[Edge].X, Graph.Edges[Edge].Y), Edge);
		}
		auto SameOwners = [&Graph](int32 A, int32 B)
		{
			return Graph.EdgeBone[A] == Graph.EdgeBone[B] && Graph.EdgeOtherBone[A] == Graph.EdgeOtherBone[B]
				&& Graph.EdgeBoneCount[A] == Graph.EdgeBoneCount[B];
		};
		auto Emit = [&Graph, &OutPaths](TArray<int32>&& Vertices, bool bClosed, int32 Edge)
		{
			FPath& Path = OutPaths.AddDefaulted_GetRef();
			Path.Vertices = MoveTemp(Vertices);
			Path.bClosed = bClosed;
			Path.Bone = Graph.EdgeBone[Edge];
			Path.OtherBone = Graph.EdgeOtherBone[Edge];
			Path.BoneCount = Graph.EdgeBoneCount[Edge];
		};

		for (FPCGUtilsAdjacencyChain& Chain : Chains)
		{
			const int32 Num = Chain.Elements.Num();
			const int32 NumSteps = Chain.bClosed ? Num : Num - 1;
			if (NumSteps < 1)
			{
				continue;
			}
			// The edge of each step along the chain.
			TArray<int32> StepEdge;
			StepEdge.Reserve(NumSteps);
			bool bMissing = false;
			for (int32 Step = 0; Step < NumSteps; ++Step)
			{
				const int32* Edge = EdgeByKey.Find(SeamEdgeKey(Chain.Elements[Step], Chain.Elements[(Step + 1) % Num]));
				bMissing |= Edge == nullptr;
				StepEdge.Add(Edge ? *Edge : 0);
			}
			if (bMissing)
			{
				continue;
			}

			// Where the owners change along the chain. A closed chain starts its walk at a change, if it has one.
			int32 FirstChange = INDEX_NONE;
			for (int32 Step = 0; Step < NumSteps; ++Step)
			{
				const int32 Previous = Step == 0 ? (Chain.bClosed ? NumSteps - 1 : INDEX_NONE) : Step - 1;
				if (Previous != INDEX_NONE && !SameOwners(StepEdge[Previous], StepEdge[Step]))
				{
					FirstChange = Step;
					break;
				}
			}
			if (FirstChange == INDEX_NONE)
			{
				Emit(MoveTemp(Chain.Elements), Chain.bClosed, StepEdge[0]);
				continue;
			}

			const int32 Start = Chain.bClosed ? FirstChange : 0;
			TArray<int32> Run;
			int32 RunEdge = INDEX_NONE;
			for (int32 Offset = 0; Offset < NumSteps; ++Offset)
			{
				const int32 Step = (Start + Offset) % NumSteps;
				if (RunEdge != INDEX_NONE && !SameOwners(RunEdge, StepEdge[Step]))
				{
					Emit(MoveTemp(Run), false, RunEdge);
					Run.Reset();
					RunEdge = INDEX_NONE;
				}
				if (RunEdge == INDEX_NONE)
				{
					RunEdge = StepEdge[Step];
					Run.Add(Chain.Elements[Step]);
				}
				Run.Add(Chain.Elements[(Step + 1) % Num]);
			}
			if (RunEdge != INDEX_NONE)
			{
				Emit(MoveTemp(Run), false, RunEdge);
			}
		}
	}
}
