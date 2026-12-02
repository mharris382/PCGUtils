// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGVoxelSettingsBase.h"
#include "PCGElement.h"
#include "Selectors/PCGVoxelSelector.h"

#include "PCGVoxelBoolean.generated.h"

namespace PCGVoxelBooleanPins
{
	const FName Operand = TEXT("Operand");
}

/** What Voxel | Boolean does with the In cells and the Operand cells. */
UENUM(BlueprintType)
enum class EPCGVoxelBooleanOperation : uint8
{
	/** In's cells plus every Operand cell In does not have. */
	Union,
	/** Only In's cells that Operand also has. */
	Intersect,
	/** In's cells that Operand does not have: Operand is cut out of In. */
	Subtract,
};

/** The cells of one grid that a Voxel | Boolean selector holds: grid frame plus cell indices on that grid. */
USTRUCT()
struct PCGUTILSVOXEL_API FPCGVoxelBooleanSelectorRegion
{
	GENERATED_BODY()

	UPROPERTY()
	FVector VoxelSize = FVector(100.0);

	/** Grid space to world (location and rotation). */
	UPROPERTY()
	FTransform GridToWorld = FTransform::Identity;

	UPROPERTY()
	TArray<FIntVector> Cells;
};

/**
 * A region Voxel | Boolean found (Overlapping or Effected), on the Selector output. Holds one cell set per In set; a
 * consumer prepares it against its own grid, where a cell is selected when its centre is on a held cell's centre
 * (within 1% of a cell). Several In sets: a cell is selected when any of them holds it.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel")
class PCGUTILSVOXEL_API UPCGVoxelBooleanSelectorData : public UPCGVoxelSelectorData
{
	GENERATED_BODY()

public:
	/** One per In set the Boolean wrote. Empty: selects nothing. */
	UPROPERTY()
	TArray<FPCGVoxelBooleanSelectorRegion> Regions;

	/** True for the Overlapping region, false for Effected. */
	UPROPERTY()
	bool bOverlapping = false;

	virtual TSharedPtr<FPCGVoxelSelectorOperation> CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Where a cell that Union adds gets its values from. */
UENUM(BlueprintType)
enum class EPCGVoxelBooleanAddedValues : uint8
{
	/**
	 * The Operand cell's attributes, color, density and steepness; any In attribute the Operand lacks (or has with
	 * another type) comes from the nearest In cell. Operand attributes In lacks are added (In's cells get their default).
	 */
	OperandThenNearest UMETA(DisplayName="Operand, Then Nearest"),
	/** Everything from the nearest In cell, as if In had grown there. */
	Nearest,
	/** Attribute defaults; properties from the nearest In cell. */
	None,
};

/**
 * Union, intersect or subtract voxel sets cell by cell. Cells are matched by their index on In's grid, not by
 * overlapping bounds, so a cell is either in or out and nothing is lost to touching faces or rounding. Operand sets
 * must use In's cell size and line up with its grid (any whole-cell offset is fine); Voxel | Rasterize with In on its
 * Grid pin makes such a set from a mesh or path.
 *
 * Out: In, mutated: its points, metadata, tags and @Data, with cells removed (Intersect, Subtract) or added (Union).
 * All Operand inputs together count as one set of cells. With nothing on Operand the node changes nothing: every In
 * set passes through as it is, whatever the operation (as DynMesh | Boolean does).
 *
 * Output Selectors adds a Selector pin with Voxel Selectors for the regions the operation touched (Overlapping,
 * Effected), tagged by category, as DynMesh | Boolean's selector outputs.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="voxel voxels boolean union intersect intersection subtract difference cut carve merge combine csg"))
class PCGUTILSVOXEL_API UPCGVoxelBooleanSettings : public UPCGVoxelSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelBoolean"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Union adds Operand's cells, Intersect keeps only shared cells, Subtract cuts Operand's cells out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelBooleanOperation Operation = EPCGVoxelBooleanOperation::Subtract;

	/** Union: where an added cell's values come from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGVoxelBooleanOperation::Union", EditConditionHides))
	EPCGVoxelBooleanAddedValues AddedValues = EPCGVoxelBooleanAddedValues::OperandThenNearest;

	/**
	 * Adds one Selector output carrying one Voxel Selector per enabled region (Overlapping, Effected), each covering
	 * every In set. Filter by category tag before connecting to a voxel Selector input. Changes the node's pins, so
	 * it cannot be overridden. With nothing on Operand the selectors are still output, empty (they select nothing).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs")
	bool bOutputSelectors = false;

	/** Select the cells In and Operand share (for Subtract, the cells cut out, now empty; for Intersect, all of Out). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors", EditConditionHides))
	bool bOverlappingSelector = true;

	/** Tag added to the Overlapping selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs",
		meta=(PCG_Overridable, EditCondition="bOutputSelectors && bOverlappingSelector", EditConditionHides))
	FName OverlappingSelectorTag = TEXT("Overlapping");

	/**
	 * Select what the operation made: Union, the cells it added; Subtract, the cavity walls (Out cells sharing a face
	 * with a cell it cut out); Intersect, the new surface (Out cells sharing a face with a cell it removed).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors", EditConditionHides))
	bool bEffectedSelector = true;

	/** Tag added to the Effected selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs",
		meta=(PCG_Overridable, EditCondition="bOutputSelectors && bEffectedSelector", EditConditionHides))
	FName EffectedSelectorTag = TEXT("Effected");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSVOXEL_API FPCGVoxelBooleanElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
