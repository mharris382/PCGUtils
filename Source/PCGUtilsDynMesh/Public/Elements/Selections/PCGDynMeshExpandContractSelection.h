// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionOperationBase.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshExpandContractSelection.generated.h"

namespace PCGDynMeshExpandContractSelectionConstants
{
	inline const FName SelectionPin = TEXT("Selection");
	inline const FName SeedSelectorPin = TEXT("Seed Selector");

	/**
	 * Compact-node icon brushes. The PCG editor looks compact icons up in its own style set (SPCGEditorGraphNodeCompact
	 * reads FPCGEditorStyle), so PCGUtilsEditor registers these two names there (FPCGUtilsEditorStyle). A runtime
	 * module cannot see the editor style, hence the names live here and the editor test checks they resolve.
	 */
	inline const FName ExpandCompactIcon = TEXT("PCGUtils.Node.Compact.SelectionExpand");
	inline const FName ContractCompactIcon = TEXT("PCGUtils.Node.Compact.SelectionContract");
}

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGUTILSDYNMESH_API UPCGDynMeshExpandContractSelectionFactoryData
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

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Grows or shrinks an existing DynMesh selection across connected mesh elements. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Grow Shrink Selection Selector DynMesh Select"))
class PCGUTILSDYNMESH_API UPCGDynMeshExpandContractSelectionSettings : public UPCGUtilsDynMeshSelectionOperationSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshExpandContractSelection"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** Drawn compact with the Expand or Contract icon, chosen by Contract; pin labels are hidden on a compact node. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = bContract
			? PCGDynMeshExpandContractSelectionConstants::ContractCompactIcon
			: PCGDynMeshExpandContractSelectionConstants::ExpandCompactIcon;
		return true;
	}
	/** Toggling Contract swaps the icon, which needs the node widget rebuilt. */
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

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

protected:
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const override;
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext,
		const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const override;
};
