// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsFractureElementBase.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"

#include "PCGGeometryCollectionSelectionLogic.generated.h"

namespace PCGGeometryCollectionSelectionLogicConstants
{
	/** The set every other selection is combined into. */
	inline const FName SelectionAInputPin = TEXT("A");

	/** The set combined with A. Multiple connections here are unioned first. */
	inline const FName SelectionBInputPin = TEXT("B");
}

/** How two GC selections combine. */
UENUM()
enum class EPCGGeometryCollectionSelectionLogicMode : uint8
{
	/** In A and in B. */
	And UMETA(DisplayName="AND"),

	/** In A or in B. */
	Or UMETA(DisplayName="OR"),

	/** In one but not both. */
	Xor UMETA(DisplayName="XOR"),

	/** In A but not in B. */
	Subtract UMETA(DisplayName="Subtract")
};

/** Combines two GC selections with a set operation. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectionLogicFactoryData
	: public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGGeometryCollectionSelectionLogicMode Mode = EPCGGeometryCollectionSelectionLogicMode::And;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData>> FactoriesA;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData>> FactoriesB;

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Set algebra over bone selections.
 *
 * DEPRECATED 2026-12-09: replaced by GC | Select | AND / OR / NOT (UPCGGeometryCollectionCompoundSelectorSettings in
 * PCGUtilsSelectors), which follow the rules every selector family shares (any number of inputs on one pin, NOT
 * exactly one). Hidden from the palette; saved nodes still load and run exactly as before, A/B pins, XOR and
 * Subtract included. Subtract is A AND (NOT B); XOR is (A OR B) AND NOT (A AND B).
 *
 * Connecting several selectors to one Selection pin anywhere else already means their union, so this node
 * exists for everything else: intersection, difference, and exclusive or. Difference is the one that comes up
 * most - "the exposed pieces, except the ones I already damaged".
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Selection Logic Boolean And Or Xor Subtract Difference Intersect Union Combine",
		DeprecatedNode, DeprecationMessage="Use GC | Select | AND, OR or NOT. Subtract is A AND (NOT B)."))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectionLogicSettings
	: public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGGeometryCollectionSelectionLogicSettings()
	{
#if WITH_EDITORONLY_DATA
		bExposeToLibrary = false;
#endif
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectionLogic"); }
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
	EPCGGeometryCollectionSelectionLogicMode Mode = EPCGGeometryCollectionSelectionLogicMode::And;

	virtual bool HasDynamicPins() const override { return true; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
