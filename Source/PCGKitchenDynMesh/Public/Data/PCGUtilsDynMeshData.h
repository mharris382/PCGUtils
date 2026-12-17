// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGDynamicMeshData.h"
#include "PCGUtilsDynMeshData.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }

/** One island of a mesh: a set of triangles joined to each other by shared vertices, and to nothing else. */
struct FPCGUtilsDynMeshIsland
{
	/** One triangle of the island: enough to find the rest by walking outward from it. */
	int32 SeedTriangle = INDEX_NONE;
	int32 TriangleCount = 0;
	int32 VertexCount = 0;
};

/**
 * The DynMesh data PCGUtils nodes output: the engine's DynMesh data plus records the process base keeps so the next
 * node does not have to work them out again. It is a DynMesh in every other respect: the same data type, pin and
 * colour, and any node that takes the engine's DynMesh data takes this. PCGUtils nodes still take the engine's data
 * too; they only emit this.
 *
 * What is recorded: the mesh's islands (one seed triangle and the counts for each). The record belongs to the mesh's
 * topology as it was when the record was made, and is dropped as soon as the topology changes.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), DisplayName="DynMesh")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshData : public UPCGDynamicMeshData
{
	GENERATED_BODY()

public:
	/**
	 * The mesh's islands. Worked out on the first call and kept; later calls are free until the mesh's topology changes.
	 * Safe to call from several threads.
	 */
	void GetIslands(TArray<FPCGUtilsDynMeshIsland>& OutIslands) const;

	/** True when an island record for the mesh's current topology is held (GetIslands would not have to compute). */
	bool HasIslandRecord() const;

protected:
	//~Begin UPCGSpatialData interface
	/** A copy is still this class, and keeps the island record (the copy's mesh has the same element IDs). */
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

private:
	mutable FCriticalSection IslandLock;
	mutable TArray<FPCGUtilsDynMeshIsland> Islands;
	mutable bool bHasIslands = false;
	/** FDynamicMesh3::GetTopologyChangeStamp of this data's own mesh when Islands was written. */
	mutable uint32 IslandTopologyStamp = 0;
};

namespace PCGUtilsDynMeshIslands
{
	/**
	 * Finds every island of Mesh. Triangles that share a vertex are in one island, so splitting a mesh by island never
	 * separates a shared vertex. OutTriangleIsland, if given, receives the island index of every triangle ID (INDEX_NONE
	 * for unused IDs).
	 */
	PCGKITCHENDYNMESH_API void Compute(const UE::Geometry::FDynamicMesh3& Mesh, TArray<FPCGUtilsDynMeshIsland>& OutIslands,
		TArray<int32>* OutTriangleIsland = nullptr);

	/** The triangles of the island SeedTriangle is in, appended to OutTriangles; returns the island's vertex count. */
	PCGKITCHENDYNMESH_API int32 CollectIsland(const UE::Geometry::FDynamicMesh3& Mesh, int32 SeedTriangle, TArray<int32>& OutTriangles);

	/** Data's islands: from its record when it is PCGUtils DynMesh data, otherwise computed. */
	PCGKITCHENDYNMESH_API void Get(const UPCGDynamicMeshData* Data, TArray<FPCGUtilsDynMeshIsland>& OutIslands);
}
