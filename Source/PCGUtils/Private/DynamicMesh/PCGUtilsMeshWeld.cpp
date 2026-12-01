// Copyright Max Harris

#include "DynamicMesh/PCGUtilsMeshWeld.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"

namespace PCGUtilsMeshWeldPrivate
{
	using namespace UE::Geometry;

	/** Union-find over dense indices, with path halving. */
	struct FWeldSets
	{
		TArray<int32> Parent;

		explicit FWeldSets(int32 Count)
		{
			Parent.SetNumUninitialized(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Parent[Index] = Index;
			}
		}

		int32 Find(int32 Index)
		{
			while (Parent[Index] != Index)
			{
				Parent[Index] = Parent[Parent[Index]];
				Index = Parent[Index];
			}
			return Index;
		}

		/** The lower index becomes the root, so a set's root is its lowest member. */
		void Union(int32 A, int32 B)
		{
			A = Find(A);
			B = Find(B);
			if (A != B)
			{
				Parent[FMath::Max(A, B)] = FMath::Min(A, B);
			}
		}
	};

	/** The average primary color over a vertex's overlay elements. False when it has none. */
	static bool WeldVertexColor(const FDynamicMeshColorOverlay& Colors, int32 VertexID, FVector4f& OutColor)
	{
		TArray<int> Elements;
		Colors.GetVertexElements(VertexID, Elements);
		if (Elements.IsEmpty())
		{
			return false;
		}
		FVector4f Sum(0.f, 0.f, 0.f, 0.f);
		for (const int ElementID : Elements)
		{
			Sum += Colors.GetElement(ElementID);
		}
		OutColor = Sum / static_cast<float>(Elements.Num());
		return true;
	}
}

void PCGUtilsMeshWeld::BuildDistanceClusters(const UE::Geometry::FDynamicMesh3& Mesh, double Distance,
	const TSet<int32>* Candidates, bool bAveragePosition, TArray<FCluster>& OutClusters)
{
	using namespace PCGUtilsMeshWeldPrivate;
	OutClusters.Reset();

	// Ascending vertex IDs, so dense index order is vertex ID order and a set's root is its lowest vertex.
	TArray<int32> VertexIDs;
	VertexIDs.Reserve(Candidates ? Candidates->Num() : Mesh.VertexCount());
	for (const int32 VertexID : Mesh.VertexIndicesItr())
	{
		if (!Candidates || Candidates->Contains(VertexID))
		{
			VertexIDs.Add(VertexID);
		}
	}
	const int32 Count = VertexIDs.Num();
	if (Count < 2 || Distance < 0.0)
	{
		return;
	}

	// Hash grid with cells one Distance wide: every vertex within Distance is in the 27 cells around a vertex.
	const double CellSize = FMath::Max(Distance, UE_DOUBLE_KINDA_SMALL_NUMBER);
	auto CellOf = [CellSize](const FVector3d& P)
	{
		return FIntVector(FMath::FloorToInt32(P.X / CellSize), FMath::FloorToInt32(P.Y / CellSize), FMath::FloorToInt32(P.Z / CellSize));
	};
	TMap<FIntVector, TArray<int32, TInlineAllocator<4>>> Grid;
	Grid.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Grid.FindOrAdd(CellOf(Mesh.GetVertex(VertexIDs[Index]))).Add(Index);
	}

	FWeldSets Sets(Count);
	const double DistanceSquared = Distance * Distance;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FVector3d Position = Mesh.GetVertex(VertexIDs[Index]);
		const FIntVector Cell = CellOf(Position);
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DZ = -1; DZ <= 1; ++DZ)
				{
					const auto* Bucket = Grid.Find(Cell + FIntVector(DX, DY, DZ));
					if (!Bucket)
					{
						continue;
					}
					for (const int32 Other : *Bucket)
					{
						if (Other > Index && UE::Geometry::DistanceSquared(Position, Mesh.GetVertex(VertexIDs[Other])) <= DistanceSquared)
						{
							Sets.Union(Index, Other);
						}
					}
				}
			}
		}
	}

	TMap<int32, int32> ClusterOfRoot;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int32 Root = Sets.Find(Index);
		if (Root == Index)
		{
			continue;
		}
		int32* ClusterIndex = ClusterOfRoot.Find(Root);
		if (!ClusterIndex)
		{
			ClusterIndex = &ClusterOfRoot.Add(Root, OutClusters.Num());
			FCluster& Cluster = OutClusters.AddDefaulted_GetRef();
			Cluster.KeepVertex = VertexIDs[Root];
			Cluster.Vertices.Add(VertexIDs[Root]);
		}
		OutClusters[*ClusterIndex].Vertices.Add(VertexIDs[Index]);
	}

	for (FCluster& Cluster : OutClusters)
	{
		if (bAveragePosition)
		{
			FVector3d Sum = FVector3d::Zero();
			for (const int32 VertexID : Cluster.Vertices)
			{
				Sum += Mesh.GetVertex(VertexID);
			}
			Cluster.Position = Sum / static_cast<double>(Cluster.Vertices.Num());
		}
		else
		{
			Cluster.Position = Mesh.GetVertex(Cluster.KeepVertex);
		}
	}
}

PCGUtilsMeshWeld::FResult PCGUtilsMeshWeld::MergeClusters(UE::Geometry::FDynamicMesh3& Mesh,
	TConstArrayView<FCluster> Clusters, const FOptions& Options)
{
	using namespace PCGUtilsMeshWeldPrivate;
	FResult Result;

	FDynamicMeshColorOverlay* Colors = (Options.bAverageColors && Mesh.HasAttributes())
		? Mesh.Attributes()->PrimaryColors() : nullptr;

	FDynamicMesh3::FMergeVerticesOptions MergeOptions;
	// Two vertices far apart on the surface (or on two separate shells) must be weldable: that joins them at a point.
	MergeOptions.bAllowNonBoundaryBowtieCreation = true;

	TSet<int32> Claimed;
	TArray<int32> Members;
	TArray<int32> Pending;
	for (const FCluster& Cluster : Clusters)
	{
		// The cluster's valid, unclaimed vertices. The kept vertex first.
		Members.Reset();
		if (Mesh.IsVertex(Cluster.KeepVertex) && !Claimed.Contains(Cluster.KeepVertex))
		{
			Members.Add(Cluster.KeepVertex);
		}
		for (const int32 VertexID : Cluster.Vertices)
		{
			if (!Mesh.IsVertex(VertexID))
			{
				++Result.InvalidVertices;
			}
			else if (Claimed.Contains(VertexID))
			{
				++Result.SharedVertices;
			}
			else
			{
				Members.AddUnique(VertexID);
			}
		}
		if (Members.Num() < 2)
		{
			continue;
		}
		++Result.Clusters;
		for (const int32 VertexID : Members)
		{
			Claimed.Add(VertexID);
		}
		// The kept vertex was claimed by an earlier cluster or is invalid: the first member stands in for it.
		const int32 KeepVertex = Members[0];

		FVector4f AverageColor(0.f, 0.f, 0.f, 0.f);
		int32 ColoredVertices = 0;
		if (Colors)
		{
			for (const int32 VertexID : Members)
			{
				FVector4f VertexColor;
				if (WeldVertexColor(*Colors, VertexID, VertexColor))
				{
					AverageColor += VertexColor;
					++ColoredVertices;
				}
			}
			if (ColoredVertices > 0)
			{
				AverageColor /= static_cast<float>(ColoredVertices);
			}
		}

		// Move first: a vertex whose weld is refused below is then at least coincident, so no gap shows.
		for (const int32 VertexID : Members)
		{
			Mesh.SetVertex(VertexID, Cluster.Position);
		}

		// Weld until a whole pass makes no progress. A weld refused now can become possible once its neighbours are
		// welded (two boundary strips zip together one vertex at a time).
		Pending.Reset();
		Pending.Append(Members.GetData() + 1, Members.Num() - 1);
		bool bProgress = true;
		while (bProgress && !Pending.IsEmpty())
		{
			bProgress = false;
			for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
			{
				const int32 VertexID = Pending[Index];
				bool bGone = !Mesh.IsVertex(VertexID);
				if (!bGone)
				{
					FDynamicMesh3::FMergeVerticesInfo Info;
					bGone = Mesh.MergeVertices(KeepVertex, VertexID, 0.0, MergeOptions, Info) == EMeshResult::Ok;
				}
				if (bGone)
				{
					Pending.RemoveAtSwap(Index, EAllowShrinking::No);
					++Result.MergedVertices;
					bProgress = true;
				}
			}
		}
		Result.UnmergedVertices += Pending.Num();

		if (Colors && ColoredVertices > 0)
		{
			TArray<int> Elements;
			auto SetColor = [&](int32 VertexID)
			{
				if (Mesh.IsVertex(VertexID))
				{
					Elements.Reset();
					Colors->GetVertexElements(VertexID, Elements);
					for (const int ElementID : Elements)
					{
						Colors->SetElement(ElementID, AverageColor);
					}
				}
			};
			SetColor(KeepVertex);
			for (const int32 VertexID : Pending)
			{
				SetColor(VertexID);
			}
		}
	}
	return Result;
}
