// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGVoxelRasterize.h"
#include "Elements/PCGVoxelSettingsBase.h"
#include "PCGElement.h"

#include "PCGVoxelVolumeSampler.generated.h"

namespace PCGVoxelVolumeSamplerPins
{
	const FName BoundingShape = TEXT("Bounding Shape");
}

/**
 * Samples Volume, point and DynMesh data onto voxel grids: the engine's Volume Sampler, made to output voxel sets.
 *
 * - The output is a valid voxel set: Voxel Size and the grid transform are written to @Data, so every Voxel | node
 *   reads it with default settings. With the grid at world identity, cell centres are where the engine's Volume
 *   Sampler puts them (whole multiples of Voxel Size).
 * - Volume data: a cell is filled where the volume samples its centre (the engine's test).
 * - Point data: a cell is filled where a point's density box (bounds widened by 2 - steepness, as the engine samples
 *   point data) overlaps the cell by more than touching. Density and color blend as the engine blends them; the
 *   cell's attributes come from the point that overlaps it most.
 * - DynMesh data: rasterized as Voxel | Rasterize does (Mesh Modes; Fill and Intersect by default).
 * - Inputs share one grid, unless an input carries its own grid transform (Use Input Grid Transform): then there is
 *   one grid per distinct transform. Keep Tags Separate also keeps inputs with different tag sets apart.
 * - Where two inputs of one grid fill the same cell, the earlier input (by input order) gives its values.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel", HideCategories=(Grid),
	meta=(Keywords="voxel voxels volume sampler sample sampling grid voxelize voxelise points mesh"))
class PCGKITCHENVOXEL_API UPCGVoxelVolumeSamplerSettings : public UPCGVoxelSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelVolumeSampler"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif

	/** Cell size along the grid's X, Y and Z. Every axis must be greater than 0. Written to @Data as Voxel Size Attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FVector VoxelSize = FVector(100.0);

	/**
	 * Where the grid's origin cell centre is and how it is turned (scale is ignored), for inputs that do not bring
	 * their own grid transform. Identity puts cell centres at whole multiples of Voxel Size in world space, exactly
	 * where the engine's Volume Sampler puts them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FTransform GridTransform = FTransform::Identity;

	/**
	 * On (default): an input carrying @Data Grid Transform Attribute (a Transform with scale 1, as on any voxel set) is
	 * sampled on that grid instead of Grid Transform. Inputs are grouped by grid: one output per distinct grid
	 * transform among the inputs (inputs without one share Grid Transform's grid). Off: every input uses Grid Transform.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bUseInputGridTransform = true;

	/**
	 * Two grid transforms are the same grid when their origins are at most this far apart (a fraction of the smallest
	 * Voxel Size axis) and their rotations agree to within about 0.01 degrees. A grid moved by a whole cell is still a
	 * different grid transform, so it is a separate output.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0", ClampMax="0.5"))
	double GridMatchTolerance = 0.01;

	/**
	 * Off (default): inputs on the same grid are joined into one voxel set whatever their tags. On: inputs are only
	 * joined when their tag sets are identical (the same tags, in any order; no tags matches only no tags).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bKeepTagsSeparate = false;

	/** The node stops with an error naming the input when the box of cells it would scan for one input has more cells than this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1"))
	int64 MaxCells = 64 * 1024 * 1024;

	/** DynMesh inputs: Fill (cells whose centre is inside), Intersect (cells the faces pass through), Surround (a shell just outside). At least one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh",
		meta=(PCG_Overridable, Bitmask, BitmaskEnum="/Script/PCGKitchenVoxel.EPCGVoxelRasterizeModes"))
	uint8 MeshModes = static_cast<uint8>(EPCGVoxelRasterizeModes::Fill | EPCGVoxelRasterizeModes::Intersect);

	/** DynMesh inputs: Voxel | Rasterize's Touch Margin (a fraction of a cell, above -0.5 and at most 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable, ClampMin="-0.49", ClampMax="1"))
	double MeshTouchMargin = 0.0;

	/** DynMesh inputs with Surround on: how many cells thick the shell is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable, ClampMin="1", ClampMax="64"))
	int32 MeshSurroundCells = 1;

	/** DynMesh inputs with Surround on: which cells count as next to each other when growing the shell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable))
	EPCGVoxelRasterizeNeighbors MeshSurroundNeighbors = EPCGVoxelRasterizeNeighbors::All;

	/** DynMesh data is in the PCG target actor's local space by convention. Off reads the mesh as world space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|DynMesh", meta=(PCG_Overridable))
	bool bMeshInLocalSpace = true;

	/**
	 * Required @Data output (Vector): the cell size, written on every output. It is the voxel contract's Voxel Size,
	 * so its name must match what downstream Voxel | nodes read (Grid > Voxel Size, 'VoxelSize' by default).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName VoxelSizeAttribute = TEXT("VoxelSize");

	/**
	 * @Data Transform, read and written. Read (optional) from each input when Use Input Grid Transform is on: the grid
	 * that input is sampled on; its scale must be 1. Written (always) on every output: the output's grid. It is the voxel
	 * contract's grid transform, so its name must match downstream Voxel | nodes (Grid > Grid Transform Attribute).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName GridTransformAttribute = TEXT("VoxelGridTransform");

	/**
	 * Every output point's steepness, as on the engine's Volume Sampler (1, the default, makes each cell a hard box when
	 * it is sampled again).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, ClampMin="0", ClampMax="1"))
	float PointSteepness = 1.0f;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENVOXEL_API FPCGVoxelVolumeSamplerElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
