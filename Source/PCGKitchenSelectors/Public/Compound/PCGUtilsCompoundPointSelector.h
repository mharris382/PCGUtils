// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Compound/PCGUtilsCompoundSelectors.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsCompoundPointSelector.generated.h"

/**
 * The Selector made by Selector | AND / OR / NOT. It combines answers per element, not per point: a wrapper asks it
 * through SelectElements, and each input is reduced to one answer per element with the domain's match rule and its
 * own Invert before the inputs are combined. So an element shown as several points (Vertices, Bounds Corners) gets
 * the same answer as the domain compound over the same inputs. The inputs are evaluated as whole sets, one after the
 * other, and the rest skipped once the result is settled.
 *
 * Asked about bare points (CreateOperation, which no wrapper does), it combines per point instead.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsCompoundPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsPointSelectorData>> ChildSelectors;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;
	virtual bool SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const override;

	/** Set when every input has a constant answer (Selector | All / None): the combination of those answers. */
	virtual TOptional<bool> GetConstantAnswer() const override;
	virtual bool PriorityAffectsResult() const override { return false; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Selector | AND, Selector | OR, Selector | NOT: combines Selectors (the spatial selectors that belong to no domain)
 * into one Selector. AND and OR take any number on the Selectors pin, NOT exactly one. The result is still a Selector:
 * wire it onto a Voxel, DynMesh or GC pin and the matching Selector | To node is inserted, as for any Selector.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Logic Boolean And Or Not Invert Intersect Union Combine Compound Spatial"))
class PCGKITCHENSELECTORS_API UPCGUtilsCompoundPointSelectorSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorCompound"); }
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

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
