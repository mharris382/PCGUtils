// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"

#include "PCGSelectorConstant.generated.h"

/** What Selector | All / None selects. */
UENUM()
enum class EPCGUtilsSelectorConstant : uint8
{
	/** Everything: every cell, every DynMesh element, every GC piece. */
	All,
	/** Nothing at all. */
	None,
};

/**
 * Selector | All and Selector | None: a selector that selects everything or nothing, whatever it is asked about. Use it
 * to switch a selector input on or off (override Selects from a graph parameter), or as a stand-in while building a
 * graph. One node, listed in the palette as Selector | All and Selector | None.
 *
 * No input pins. The conversion settings of the Selector | To node after it have no effect: nothing is converted to
 * points.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select All None Everything Nothing Constant Null Pass Fail Toggle Switch On Off selection create mesh"))
class PCGKITCHENSELECTORS_API UPCGSelectorConstantSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorConstant"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/**
	 * All (Selector | All): everything is selected. None (Selector | None): nothing is. With Invert on, the other one.
	 * What that means once converted for each domain's pins:
	 * Voxel: several selectors on one pin select a cell when any of them does, so All selects every cell and None adds
	 * nothing to the others; None alone selects no cell (unlike an unconnected pin, which means every cell).
	 * DynMesh: an element must pass every selector it is combined with, so All changes nothing and None leaves nothing.
	 * GC: several selections on one pin are joined, so All selects every piece (never a cluster) and None adds nothing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsSelectorConstant Selects = EPCGUtilsSelectorConstant::All;

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override { return {}; }
};
