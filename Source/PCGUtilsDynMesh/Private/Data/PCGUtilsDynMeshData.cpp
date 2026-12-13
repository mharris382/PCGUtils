// Copyright Max Harris

#include "Data/PCGUtilsDynMeshData.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshIslands
{
	namespace
	{
		/** Walks outward from Seed through shared vertices. TriangleIsland and VertexSeen are sized to the mesh's max IDs. */
		void FloodIsland(const UE::Geometry::FDynamicMesh3& Mesh, int32 Seed, int32 IslandIndex, TArray<int32>& TriangleIsland,
			TBitArray<>& VertexSeen, TArray<int32>& Stack, FPCGUtilsDynMeshIsland& OutIsland, TArray<int32>* OutTriangles)
		{
			OutIsland.SeedTriangle = Seed;
			TriangleIsland[Seed] = IslandIndex;
			Stack.Reset();
			Stack.Add(Seed);
			while (!Stack.IsEmpty())
			{
				const int32 TriangleID = Stack.Pop(EAllowShrinking::No);
				++OutIsland.TriangleCount;
				if (OutTriangles) { OutTriangles->Add(TriangleID); }
				const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 VertexID = Triangle[Corner];
					if (VertexSeen[VertexID]) { continue; }
					VertexSeen[VertexID] = true;
					++OutIsland.VertexCount;
					Mesh.EnumerateVertexTriangles(VertexID, [&](int32 Neighbour)
					{
						if (TriangleIsland[Neighbour] == INDEX_NONE)
						{
							TriangleIsland[Neighbour] = IslandIndex;
							Stack.Add(Neighbour);
						}
					});
				}
			}
		}
	}

	void Compute(const UE::Geometry::FDynamicMesh3& Mesh, TArray<FPCGUtilsDynMeshIsland>& OutIslands, TArray<int32>* OutTriangleIsland)
	{
		OutIslands.Reset();
		TArray<int32> LocalTriangleIsland;
		TArray<int32>& TriangleIsland = OutTriangleIsland ? *OutTriangleIsland : LocalTriangleIsland;
		TriangleIsland.Init(INDEX_NONE, Mesh.MaxTriangleID());
		TBitArray<> VertexSeen(false, Mesh.MaxVertexID());
		TArray<int32> Stack;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (TriangleIsland[TriangleID] == INDEX_NONE)
			{
				FPCGUtilsDynMeshIsland& Island = OutIslands.AddDefaulted_GetRef();
				FloodIsland(Mesh, TriangleID, OutIslands.Num() - 1, TriangleIsland, VertexSeen, Stack, Island, nullptr);
			}
		}
	}

	int32 CollectIsland(const UE::Geometry::FDynamicMesh3& Mesh, int32 SeedTriangle, TArray<int32>& OutTriangles)
	{
		if (!Mesh.IsTriangle(SeedTriangle)) { return 0; }
		// Local visited sets: only this island's elements are touched, so the cost follows the island, not the mesh.
		TSet<int32> TriangleSeen;
		TSet<int32> VertexSeen;
		TArray<int32> Stack;
		TriangleSeen.Add(SeedTriangle);
		Stack.Add(SeedTriangle);
		while (!Stack.IsEmpty())
		{
			const int32 TriangleID = Stack.Pop(EAllowShrinking::No);
			OutTriangles.Add(TriangleID);
			const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				bool bSeen = false;
				VertexSeen.Add(Triangle[Corner], &bSeen);
				if (bSeen) { continue; }
				Mesh.EnumerateVertexTriangles(Triangle[Corner], [&](int32 Neighbour)
				{
					bool bTriangleSeen = false;
					TriangleSeen.Add(Neighbour, &bTriangleSeen);
					if (!bTriangleSeen) { Stack.Add(Neighbour); }
				});
			}
		}
		return VertexSeen.Num();
	}

	void Get(const UPCGDynamicMeshData* Data, TArray<FPCGUtilsDynMeshIsland>& OutIslands)
	{
		OutIslands.Reset();
		if (const UPCGUtilsDynMeshData* Recorded = Cast<UPCGUtilsDynMeshData>(Data))
		{
			Recorded->GetIslands(OutIslands);
			return;
		}
		const UDynamicMesh* MeshObject = Data ? Data->GetDynamicMesh() : nullptr;
		if (const UE::Geometry::FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr)
		{
			Compute(*Mesh, OutIslands);
		}
	}
}

void UPCGUtilsDynMeshData::GetIslands(TArray<FPCGUtilsDynMeshIsland>& OutIslands) const
{
	OutIslands.Reset();
	const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
	if (!Mesh) { return; }
	FScopeLock Lock(&IslandLock);
	const uint32 Stamp = Mesh->GetTopologyChangeStamp();
	if (!bHasIslands || IslandTopologyStamp != Stamp)
	{
		PCGUtilsDynMeshIslands::Compute(*Mesh, Islands);
		IslandTopologyStamp = Stamp;
		bHasIslands = true;
	}
	OutIslands = Islands;
}

bool UPCGUtilsDynMeshData::HasIslandRecord() const
{
	const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
	FScopeLock Lock(&IslandLock);
	return Mesh && bHasIslands && IslandTopologyStamp == Mesh->GetTopologyChangeStamp();
}

UPCGSpatialData* UPCGUtilsDynMeshData::CopyInternal(FPCGContext* Context) const
{
	UPCGUtilsDynMeshData* Copy = FPCGContext::NewObject_AnyThread<UPCGUtilsDynMeshData>(Context);
	TArray<UMaterialInterface*> CopyMaterials;
	CopyMaterials.Reserve(Materials.Num());
	for (UMaterialInterface* Material : Materials) { CopyMaterials.Add(Material); }
	const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
	Copy->Initialize(Mesh ? UE::Geometry::FDynamicMesh3(*Mesh) : UE::Geometry::FDynamicMesh3(), CopyMaterials);
	if (Mesh)
	{
		FScopeLock Lock(&IslandLock);
		if (bHasIslands && IslandTopologyStamp == Mesh->GetTopologyChangeStamp())
		{
			// The copied mesh keeps every element ID, so the seeds and counts hold for it as they are.
			Copy->Islands = Islands;
			Copy->bHasIslands = true;
			Copy->IslandTopologyStamp = Copy->DynamicMesh->GetMeshPtr()->GetTopologyChangeStamp();
		}
	}
	return Copy;
}
