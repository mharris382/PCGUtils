// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Compound/PCGUtilsCompoundSelectors.h"
#include "Factories/PCGUtilsFactoryProvider.h"
#include "Selectors/PCGVoxelSelector.h"

#include "PCGVoxelCompoundSelector.generated.h"

/**
 * The Voxel Selector made by Voxel | Select | AND / OR / NOT. Voxel selectors answer one cell at a time, so the
 * operands are asked per cell, each with its own Invert applied, stopping at the operand that decides the cell.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel")
class PCGKITCHENSELECTORS_API UPCGVoxelCompoundSelectorData : public UPCGVoxelSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> ChildSelectors;

	virtual TSharedPtr<FPCGVoxelSelectorOperation> CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const override;
	virtual bool PriorityAffectsResult() const override { return false; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Voxel | Select | AND, Voxel | Select | OR, Voxel | Select | NOT: combines Voxel Selectors. AND and OR take any
 * number on the Selectors pin, NOT exactly one. The output plugs into any Voxel Selector pin (Voxel | Pattern,
 * Extrude, Compress, Offset Surface).
 *
 * Several Voxel Selectors wired straight onto a voxel node's Selector pin already mean "any of them" (OR), so AND and
 * NOT are what this node adds; OR hands such a union on as one selector.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="Voxel Cell Cells Selector Select Logic Boolean And Or Not Invert Intersect Union Combine Compound"))
class PCGKITCHENSELECTORS_API UPCGVoxelCompoundSelectorSettings : public UPCGUtilsFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelCompoundSelector"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	/** Select every cell the combination does not. Applied by the voxel node this selector is wired into. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

	/** Order among the selectors of the pin this one is wired into. Never changes what is selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;

#if WITH_EDITOR
	/** Invert flags the placed node's title. */
	virtual bool IsNodeTitleInverted() const override { return bInvert; }
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGVoxelCompoundSelectorSettings, bInvert);
	}
#endif

protected:
	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const override;
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
