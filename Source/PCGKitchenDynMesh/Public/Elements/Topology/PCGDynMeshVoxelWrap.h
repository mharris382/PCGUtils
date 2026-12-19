// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "GeometryScript/MeshVoxelFunctions.h"

#include "PCGDynMeshVoxelWrap.generated.h"

/** Which of Geometry Script's two mesh voxel functions the node runs. */
UENUM()
enum class EPCGDynMeshVoxelWrapMode : uint8
{
	/** Apply Mesh Solidify (Voxel Wrap): a closed solid of everything inside the surface. Reads Options. */
	Solidify UMETA(DisplayName="Voxel Wrap (Solidify)"),
	/** Apply Mesh Morphology (Voxel Offset): dilate, contract, close or open the shape by a distance. Reads Morphology Options. */
	Morphology UMETA(DisplayName="Voxel Offset (Morphology)")
};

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
 *
 * Mode Voxel Offset (Morphology) (2026-12-18, palette entry DynMesh | Voxel Morphology) runs Geometry Script's Apply Mesh
 * Morphology instead: the same replacement rules, with the wrap grown (Dilate), shrunk (Contract), or closed / opened
 * by Distance through a signed distance field.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh voxel wrap vox solidify watertight closed solid remesh marching cubes winding apply"))
class PCGKITCHENDYNMESH_API UPCGDynMeshVoxelWrapSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshVoxelWrapSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshVoxelWrap"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** The default entry stays DynMesh | Voxel Wrap; one more entry places the node in Morphology mode. */
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** Voxel Wrap (Solidify) reads Options below; Voxel Offset (Morphology) reads Morphology Options. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshVoxelWrapMode Mode = EPCGDynMeshVoxelWrapMode::Solidify;

	/**
	 * Voxel Offset (Morphology) mode: Geometry Script's Morphology options. Operation (Dilate grows, Contract shrinks,
	 * Close dilates then contracts to remove small holes and sharp inner corners, Open contracts then dilates to remove
	 * small pieces and sharp outer corners) and Distance (mesh-local; must not be negative; 0 only rebuilds the surface).
	 * SDF Grid Parameters size the distance field; Use Separate Mesh Grid lets Mesh Grid Parameters size the output
	 * surface on its own. Custom Bounds is mesh-local; invalid = the processed faces' bounds. Grids are clamped to 256
	 * cells per axis unless geometry.GeometryScript.AllowUnclampedGridDimensions is on; a clamp is reported as a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGDynMeshVoxelWrapMode::Morphology", EditConditionHides))
	FGeometryScriptMorphologyOptions MorphologyOptions;

	/**
	 * Voxel Wrap (Solidify) mode. Geometry Script's Solidify options: grid sizing (cell size or resolution along the longest bounds axis), Custom Bounds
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
