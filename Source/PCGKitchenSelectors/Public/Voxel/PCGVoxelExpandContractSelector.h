// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsFactoryProvider.h"
#include "Selectors/PCGVoxelSelector.h"
#include "Utilities/PCGUtilsRandomSubset.h"
#include "Voxel/PCGVoxelGrid.h"

#include "PCGVoxelExpandContractSelector.generated.h"

namespace PCGVoxelExpandContractSelectorPins
{
	/** The Voxel Selectors whose selection is grown or shrunk. Several select a cell when any of them does. */
	inline const FName SeedSelectorsLabel = TEXT("Seed Selectors");
}

/**
 * The Voxel Selector made by Voxel | Select | Expand / Contract: the seed selectors' selection of a voxel set's filled
 * cells, grown or shrunk across neighbouring filled cells. It runs on the shared neighbour graph (FPCGUtilsAdjacency,
 * PCGUtilsAdjacencyOps), the same code DynMesh vertex selections use.
 *
 * Only filled cells are in the graph, so growth never crosses a gap. An empty cell is answered as the seed selectors
 * answer it.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel")
class PCGKITCHENSELECTORS_API UPCGVoxelExpandContractSelectorData : public UPCGVoxelSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> SeedSelectors;

	UPROPERTY()
	int32 Iterations = 1;

	UPROPERTY()
	bool bContract = false;

	UPROPERTY()
	EPCGVoxelConnectivity Connectivity = EPCGVoxelConnectivity::Faces;

	UPROPERTY()
	bool bContractFromSurface = false;

	UPROPERTY()
	bool bRandom = false;

	UPROPERTY()
	FPCGUtilsRandomSubsetSettings Random;

	virtual TSharedPtr<FPCGVoxelSelectorOperation> CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const override;
	virtual bool PriorityAffectsResult() const override { return false; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Voxel | Select | Expand and Voxel | Select | Contract: grows or shrinks what Voxel Selectors select, one ring of
 * neighbouring filled cells per iteration. The output plugs into any Voxel Selector pin.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="Voxel Cell Cells Selector Select Expand Contract Grow Shrink Dilate Erode Neighbours Neighbors Random"))
class PCGKITCHENSELECTORS_API UPCGVoxelExpandContractSelectorSettings : public UPCGUtilsFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelExpandContractSelector"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
	/** Toggling Contract changes the title, which needs the node widget rebuilt. */
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** Number of growth or shrink steps, one ring of neighbouring cells each. Zero passes the selection through unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="100", UIMin="0", UIMax="10"))
	int32 Iterations = 1;

	/** Shrink the selection instead of growing it. Set by the Expand / Contract palette entry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bContract = false;

	/** Which filled cells count as neighbours: sharing a face (6), a face or an edge (18), or a face, an edge or a corner (26). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelConnectivity Connectivity = EPCGVoxelConnectivity::Faces;

	/**
	 * Contract only. Off (default): a step removes the selected cells that have an unselected filled neighbour, so a
	 * selection covering a whole island does not shrink. On: a step also removes the selected cells that have an empty
	 * cell next to them, so the selection shrinks in from the surface of the voxel set as well.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="bContract", EditConditionHides))
	bool bContractFromSurface = false;

	/**
	 * Make each step random: of the cells a step would add (Expand) or remove (Contract), only Random's Count or
	 * Percent of them, picked at random, change. Each iteration picks again from what it can reach. Off: every step
	 * changes every cell it reaches.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ScriptName="EnableRandom", PCG_Overridable, InlineEditConditionToggle))
	bool bRandom = false;

	/** How many of the cells each step would change actually change, and the seed that picks them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bRandom"))
	FPCGUtilsRandomSubsetSettings Random;

	/** Select every cell the result does not. Applied by the voxel node this selector is wired into. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

	/** Order among the selectors of the pin this one is wired into. Never changes what is selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;

#if WITH_EDITOR
	virtual bool IsNodeTitleInverted() const override { return bInvert; }
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGVoxelExpandContractSelectorSettings, bInvert);
	}
#endif

protected:
	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const override;
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
