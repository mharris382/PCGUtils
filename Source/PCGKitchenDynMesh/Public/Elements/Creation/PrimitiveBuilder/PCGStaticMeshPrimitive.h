// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"

#include "PCGStaticMeshPrimitive.generated.h"

struct FStaticMeshBrushCachedMesh;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * The options object behind Builder | Static Mesh: the same role UPCGCreatePrimitiveCylinderSettings plays for the
 * cylinder. It holds the asset's mesh as read through FStaticMeshBrushCache (shared with Get Static Mesh Data and
 * the Static Mesh Brush components) and appends a copy at the placement transform. The mesh is resolved when the
 * Builder node runs, on the game thread, so realising it later on any thread only copies an immutable mesh.
 *
 * MeshPath, LODIndex, ContentHash and Materials are reflected so the Builder's CRC (which serializes this object)
 * changes with the asset, the LOD and the asset's content (a reimport changes the hash). Not exposed on a node of its own.
 */
UCLASS(DisplayName = "Static Mesh")
class PCGKITCHENDYNMESH_API UPCGCreatePrimitiveStaticMeshSettings : public UPCGCreatePrimitiveSettingsBase
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FSoftObjectPath MeshPath;

	UPROPERTY()
	int32 LODIndex = 0;

	/** Hash of the read mesh's vertices and triangles: a reimported asset with new geometry changes the Builder CRC. */
	UPROPERTY()
	uint32 ContentHash = 0;

	/** The asset's material slots, in slot order: the realised mesh's material IDs index these. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/** The cached read of the asset. Not reflected: a duplicated object re-reads it on the game thread. */
	TSharedPtr<const FStaticMeshBrushCachedMesh> CachedMesh;

	virtual void AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const override;
	virtual TArray<UMaterialInterface*> GetPrimitiveMaterials() const override;
};

namespace PCGUtilsStaticMeshPrimitive
{
	/** Order-dependent hash of a mesh's vertex positions and triangles. */
	PCGKITCHENDYNMESH_API uint32 HashMeshContent(const UE::Geometry::FDynamicMesh3& Mesh);

	/** Boundary edges of Mesh: 0 for a closed mesh. A non-manifold source edge arrives here split into boundary edges. */
	PCGKITCHENDYNMESH_API int32 CountBoundaryEdges(const UE::Geometry::FDynamicMesh3& Mesh);
}
