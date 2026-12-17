// Copyright Max Harris

#pragma once

// DynMesh only: a DynMesh selection decorator, not a general Selector.

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionOperationBase.h"
#include "PCGUtilsDynMeshNodeColor.h"

#include "PCGDynMeshCheckerDeselect.generated.h"

namespace UE::Geometry { class FDynamicMesh3; enum class EGeometryElementType; }

namespace PCGDynMeshCheckerDeselectConstants
{
	inline const FName SeedSelectorPin = TEXT("Seed Selector");
}

namespace PCGUtilsDynMeshCheckerDeselect
{
	/**
	 * Keeps a repeating pattern of a selection. Selected elements that touch form groups (vertices that share an edge,
	 * edges that share a vertex, triangles that share an edge). Each group is walked outward from its lowest element
	 * ID, and an element's step is how many elements away from that start it is. Steps repeat as Selected kept, then
	 * Deselected dropped; Offset shifts where the pattern starts. Returns the kept element IDs.
	 */
	PCGKITCHENSELECTORS_API void Apply(const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType ElementType,
		const TSet<int32>& Selection, int32 Selected, int32 Deselected, int32 Offset, TSet<int32>& OutKept);
}

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENSELECTORS_API UPCGDynMeshCheckerDeselectFactoryData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData> SeedFactory;

	UPROPERTY()
	int32 Selected = 1;

	UPROPERTY()
	int32 Deselected = 1;

	UPROPERTY()
	int32 Offset = 0;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Select | Checker (Blender's Checker Deselect): keeps a repeating pattern of an incoming DynMesh selection, dropping the rest. On a ring
 * or loop of selected edges, Selected 1 and Deselected 1 keeps every other one.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Checker Deselect Nth Every Other Alternate Skip Pattern Stride Selection Selector DynMesh Select"))
class PCGKITCHENSELECTORS_API UPCGDynMeshCheckerDeselectSettings : public UPCGUtilsDynMeshSelectionOperationSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshCheckerDeselect"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual FString GetAdditionalTitleInformation() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** How many elements in a row are dropped. 0 drops nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0", UIMax="10"))
	int32 Deselected = 1;

	/** How many elements in a row are kept, before the dropped ones. At least 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1", UIMax="10"))
	int32 Selected = 1;

	/** Shifts where the pattern starts. With Selected 1 and Deselected 1, Offset 1 keeps the other half. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, UIMin="-10", UIMax="10"))
	int32 Offset = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

protected:
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const override;
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext, const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const override;
};
