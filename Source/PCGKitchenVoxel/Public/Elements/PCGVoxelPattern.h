// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/Registry/PCGDataType.h"
#include "Factories/PCGUtilsFactoryData.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsVoxel.h"
#include "Selectors/PCGVoxelSelector.h"
#include "Voxel/PCGVoxelPatterns.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGVoxelPattern.generated.h"

/**
 * A kind of attribute set (experiment, 2026-11-24): a pattern wire fits the attribute set pins of ordinary attribute
 * nodes, so a pattern's @Data attributes can be changed between Voxel | Pattern and Voxel | Apply Patterns.
 */
USTRUCT(meta=(PCG_DataTypeDisplayName="Voxel Pattern"))
struct FPCGVoxelPatternDataTypeInfo : public FPCGDataTypeInfoParam
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENVOXEL_API);
};

/**
 * The names of the @Data attributes a pattern carries. Voxel | Pattern writes them; Voxel | Apply Patterns reads them
 * back, so a node between the two can change them. The same names must be set on both nodes.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENVOXEL_API FPCGVoxelPatternAttributeNames
{
	GENERATED_BODY()

	/**
	 * @Data attribute on the pattern, Integer32 (Integer64, Float and Double are also read, as a whole number).
	 * When the pattern runs among the others: lower first. Optional: None, or an attribute that is not on the
	 * pattern, leaves the Order set on the Voxel | Pattern node.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Attributes")
	FName OrderAttribute = TEXT("Order");

	/**
	 * @Data attribute on the pattern, Vector (a single number is also read, as the same scale on every axis). How
	 * many cells each cell of the pattern stands for along the pattern's X, Y and Z: whole numbers from 1 to 256.
	 * Optional: None, or an attribute that is not on the pattern, leaves the Scale set on the Voxel | Pattern node.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Attributes")
	FName ScaleAttribute = TEXT("Scale");
};

/** What a pattern's selectors limit. */
UENUM()
enum class EPCGVoxelPatternSelectorScope : uint8
{
	/** Every cell the pattern takes (or adds) must be selected. A pattern never reaches into unselected cells. */
	Cells,
	/** Only the cell the pattern starts on (its origin cell) must be selected; its boxes may reach outside. */
	Origin,
	/** Both: the origin cell and every cell taken. */
	Both,
};

/**
 * One pattern on a wire, from a Voxel | Pattern node to Voxel | Apply Patterns. Never changed once emitted.
 * A PCGUtils factory like any other: Priority is the node's Order (lower runs first; ties keep the pin's
 * connection order).
 *
 * It is also an attribute set. Its @Data domain carries the settings that may be changed on the way to Apply
 * Patterns (Order and Scale, under the names in FPCGVoxelPatternAttributeNames); the fields here are what applies
 * when an attribute is absent. An attribute node edits a duplicate, which DuplicateData keeps a pattern.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural))
class PCGKITCHENVOXEL_API UPCGVoxelPatternData : public UPCGUtilsFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGVoxelPatternDataTypeInfo)

	UPROPERTY()
	FPCGVoxelPattern Pattern;

	/** Where the pattern may be applied. None: everywhere. Several: a cell is selected when any of them selects it. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> Selectors;

	UPROPERTY()
	EPCGVoxelPatternSelectorScope SelectorScope = EPCGVoxelPatternSelectorScope::Cells;

	/** How many cells each cell of the pattern stands for, per pattern axis. Used when the Scale attribute is absent. */
	UPROPERTY()
	FIntVector Scale = FIntVector(1);

	/** A pattern again, with every field and (when asked) the metadata copied: what an attribute node edits. */
	virtual UPCGParamData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;

	/**
	 * Reads Order and Scale: the @Data attribute when Names gives one and the pattern has it, this object's field
	 * otherwise. False with OutError naming the attribute, its value or type and what is allowed.
	 */
	bool ResolveSettings(const FPCGVoxelPatternAttributeNames& Names, int32& OutOrder, FIntVector& OutScale, FText& OutError) const;

	/** Writes Order (Priority) and Scale to @Data under Names; a None name is not written. */
	void WriteSettingsAttributes(const FPCGVoxelPatternAttributeNames& Names);

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Where Voxel | Pattern reads its pattern. */
UENUM()
enum class EPCGVoxelPatternSource : uint8
{
	/** The pattern on the node. */
	Inline,
	/** A pattern asset. */
	Asset,
};

/**
 * One voxel pattern, for the Patterns pin of Voxel | Apply Patterns: what the grid must look like around a cell
 * (Probes), the chunks made where it does (Boxes, each with a mesh index and a mesh turn), the rotations it may take
 * (Turns) and whether neighbouring fits join into longer chunks (Join Along).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="voxel voxels pattern patterns stencil template corner edge chamfer bevel wedge ramp chunk orient rotate mesh index autotile tile"))
class PCGKITCHENVOXEL_API UPCGVoxelPatternSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelPattern"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
	}
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsVoxelNodeColor::Title; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/** Inline (default): the pattern below. Asset: a pattern asset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	EPCGVoxelPatternSource PatternSource = EPCGVoxelPatternSource::Inline;

	/** Required when Pattern Source is Asset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PatternSource == EPCGVoxelPatternSource::Asset", EditConditionHides))
	TSoftObjectPtr<UPCGVoxelPatternAsset> PatternAsset;

	/** Written in the pattern's own frame, which is the frame of the mesh it places. The origin cell (0,0,0) is always a filled cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(EditCondition="PatternSource == EPCGVoxelPatternSource::Inline", EditConditionHides, ShowOnlyInnerProperties))
	FPCGVoxelPattern Pattern;

	/**
	 * When this pattern runs among the patterns on one Apply Patterns node: lower first. An earlier pattern takes its
	 * cells before a later one is tried. Patterns with the same Order run in the order they are connected.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	int32 Order = 0;

	/**
	 * How many cells each cell of the pattern stands for, along the pattern's X, Y and Z (each 1 to 256). 2, 2, 1
	 * turns a one-cell corner into a 2 x 2 x 1 corner: boxes grow, and a probe on one cell asks the same of the
	 * whole block that cell became. Written to the pattern as the Scale attribute, so it can be changed downstream.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FIntVector Scale = FIntVector(1);

	/**
	 * The @Data attributes written on the pattern: Order and Scale as set above. A node between this one and
	 * Voxel | Apply Patterns may change them (Apply Patterns reads them under the names set there). A name set to
	 * None is not written.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Attributes", meta=(ShowOnlyInnerProperties))
	FPCGVoxelPatternAttributeNames Attributes;

	/**
	 * Only used when something is connected to the Selector pin. Cells (default): every cell the pattern takes or
	 * adds must be selected. Origin: only the cell it starts on. Both: both. Selectors never change what probes
	 * read: an unselected cell still counts as filled.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(PCG_Overridable))
	EPCGVoxelPatternSelectorScope SelectorScope = EPCGVoxelPatternSelectorScope::Cells;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	/**
	 * The Selector pin is the only input and it is optional. The graph compiler culls a node that has non-advanced
	 * input pins and nothing active wired to any of them, unless this returns false; with it, an unwired pattern
	 * still runs (and one wired only to a culled selector is still culled).
	 */
	virtual bool CanCullTaskIfUnwired() const override { return false; }
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENVOXEL_API FPCGVoxelPatternElement : public IPCGElement
{
public:
	/** Loading the pattern asset must happen on the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

namespace PCGVoxelPatternPins
{
	/** The pattern output of Voxel | Pattern. */
	const FName PatternLabel = TEXT("Pattern");
	/** The pattern input of Voxel | Apply Patterns. */
	const FName PatternsLabel = TEXT("Patterns");
}
