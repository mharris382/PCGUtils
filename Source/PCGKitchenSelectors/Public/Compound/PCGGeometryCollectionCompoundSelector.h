// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Compound/PCGUtilsCompoundSelectors.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"

#include "PCGGeometryCollectionCompoundSelector.generated.h"

/**
 * The GC Selection made by GC | Select | AND / OR / NOT. GC selections are whole sets of bones, so the operands are
 * evaluated one at a time as sets (each with its own Invert, through EvaluateAndUnion), combined with bit-set AND /
 * OR, and the rest skipped once the result is settled. NOT is the complement over every bone, clusters included,
 * the same as a GC selector's own Invert.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENSELECTORS_API UPCGGeometryCollectionCompoundSelectorData : public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData>> ChildFactories;

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;

	virtual bool PriorityAffectsResult() const override { return false; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * GC | Select | AND, GC | Select | OR, GC | Select | NOT: combines GC Selections. AND and OR take any number on the
 * Selection pin, NOT exactly one. Replaces the deprecated GC | Select | Logic (A/B pins, XOR, Subtract): Subtract is
 * A AND (NOT B).
 *
 * Several GC Selections wired straight onto any other GC node's Selection pin already mean their union, so OR is
 * only needed to hand a union on as one selection (into NOT, or as one operand of AND).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Selection Logic Boolean And Or Not Invert Intersect Union Combine Subtract Difference Compound"))
class PCGKITCHENSELECTORS_API UPCGGeometryCollectionCompoundSelectorSettings
	: public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FName GetDefaultNodeName() const override { return TEXT("GCCompoundSelector"); }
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

	/** Order among the selections of the pin this one is wired into. Never changes what is selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
