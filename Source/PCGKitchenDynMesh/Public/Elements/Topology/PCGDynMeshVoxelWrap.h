// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "GeometryScript/MeshVoxelFunctions.h"

#include "PCGDynMeshVoxelWrap.generated.h"

/**
 * Replaces a mesh with a closed, watertight voxel approximation of it: Geometry Script's Apply Mesh Solidify (Voxel Wrap),
 * the same operation as Modeling Mode's Voxel Wrap tool. Space whose generalized winding number is above Winding
 * Threshold counts as inside, so overlapping parts, small holes and self-intersections all melt into one solid.
 *
 * Which triangles: with no selection, the whole mesh. With a Selection or Selector, only the selected faces are wrapped:
 * they are removed and replaced by the closed wrap of themselves, and the rest of the mesh is kept exactly as it was
 * (the wrap is not welded to it, since a closed solid has no border to weld). Vertex and edge selections are converted to
 * faces. The wrap triangles are the result selection.
 *
 * The output carries no UVs or material IDs from the wrapped faces (the voxel surface is new geometry); its normals are
 * per vertex. Custom Bounds is in the mesh's own (actor-local) space, as the mesh vertices are.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh voxel wrap vox solidify watertight closed solid remesh marching cubes winding"))
class PCGKITCHENDYNMESH_API UPCGDynMeshVoxelWrapSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshVoxelWrapSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshVoxelWrap"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/**
	 * Geometry Script's Solidify options: grid sizing (cell size or resolution along the longest bounds axis), Custom Bounds
	 * (mesh-local; invalid = the wrapped faces' bounds), Winding Threshold, Solid At Boundaries, Extend Mesh Bounds, Surface
	 * Search Steps, and Thicken Shells / Shell Thickness for open surfaces. Grids are clamped to 256 cells per axis unless the
	 * console variable geometry.GeometryScript.AllowUnclampedGridDimensions is on; a clamp is reported as a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptSolidifyOptions Options;

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Face;
		return true;
	}

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* Context) const override;
};
