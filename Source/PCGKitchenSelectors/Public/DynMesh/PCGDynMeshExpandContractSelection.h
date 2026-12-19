// Copyright Max Harris

#pragma once

// DynMesh only. Lives in PCGUtilsSelectors (moved from PCGUtilsDynMesh 2026-12-11) so it can use the selector
// module's shared step settings (Random); it is still a DynMesh selection decorator, not a general Selector.

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionOperationBase.h"
#include "Utilities/PCGUtilsRandomSubset.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshExpandContractSelection.generated.h"

namespace PCGDynMeshExpandContractSelectionConstants
{
	inline const FName SelectionPin = TEXT("Selection");
	inline const FName SeedSelectorPin = TEXT("Seed Selector");

	/**
	 * Compact-node icon brushes, registered by PCGUtilsEditor (FPCGUtilsEditorStyle). Not drawn since 2026-12-11: the
	 * nodes show their text title (with the Selection Domain glyph) until the icons are redrawn. Kept registered so
	 * the new icons only need returning from GetCompactNodeIcon again.
	 */
	inline const FName ExpandCompactIcon = TEXT("PCGUtils.Node.Compact.SelectionExpand");
	inline const FName ContractCompactIcon = TEXT("PCGUtils.Node.Compact.SelectionContract");
}

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENSELECTORS_API UPCGDynMeshExpandContractSelectionFactoryData
	: public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData> SeedFactory;

	UPROPERTY()
	int32 Iterations = 1;

	UPROPERTY()
	bool bContract = false;

	UPROPERTY()
	bool bOnlyExpandToFaceNeighbours = false;

	/** Contract only: a part of the selection is never contracted thinner than this many elements. 0 is off. */
	UPROPERTY()
	int32 MinThickness = 0;

	/** Each step changes only a random share of the elements it would add (Expand) or remove (Contract). */
	UPROPERTY()
	bool bRandom = false;

	UPROPERTY()
	FPCGUtilsRandomSubsetSettings Random;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Grows or shrinks an existing DynMesh selection across connected mesh elements. Drawn as a compact node titled with
 * its name (and the Selection Domain glyph when the domain is fixed).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Grow Shrink Selection Selector DynMesh Select Random contract expand"))
class PCGKITCHENSELECTORS_API UPCGDynMeshExpandContractSelectionSettings : public UPCGUtilsDynMeshSelectionOperationSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshExpandContractSelection"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** Compact, titled with text (no icon until the icons are redrawn); pin labels are hidden on a compact node. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
	/** Toggling Contract changes the title, which needs the node widget rebuilt. */
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** Number of connected-neighbour growth or shrink steps. Zero passes the selection through unchanged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="100", UIMin="0", UIMax="10"))
	int32 Iterations = 1;

	/** Shrink the selection instead of growing it. Set by the Expand/Contract palette preset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bContract = false;

	/** For triangle selections, grow only across shared edges instead of any shared vertex. Ignored when contracting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="!bContract", EditConditionHides))
	bool bOnlyExpandToFaceNeighbours = false;

	/**
	 * Contract only. Stops contracting a part of the selection before it gets thinner than this many elements, instead
	 * of letting it thin out and vanish. Each part keeps at least Min Thickness elements across (up to two more, as the
	 * middle of a band can be one or two elements wide); a band already that thin is left as it is; a wide area keeps
	 * contracting by every Iteration. Width is measured across each part separately, so thin parts stop early while
	 * thick parts carry on. 0 (default) is off. Width is read from how many steps it takes to contract each element away,
	 * so it is in elements (vertex rings, edge rings or triangle rows), not distance, and approximate on uneven
	 * triangulation. Where a thin part joins a thick one, the thin part's end can still be cut where the thick part
	 * contracts.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", UIMin="0", UIMax="10", EditCondition="bContract", EditConditionHides))
	int32 MinThickness = 0;

	/**
	 * Make each step random: of the elements a step would add (Expand) or remove (Contract), only Random's Count or
	 * Percent of them, picked at random, change. Each iteration picks again from what it can reach, so a random Expand
	 * creeps outward unevenly. Off: every step changes every element it reaches.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ScriptName="EnableRandom", PCG_Overridable, InlineEditConditionToggle))
	bool bRandom = false;

	/** How many of the elements each step would change actually change, and the seed that picks them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bRandom"))
	FPCGUtilsRandomSubsetSettings Random;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

protected:
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const override;
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext,
		const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const override;
};
