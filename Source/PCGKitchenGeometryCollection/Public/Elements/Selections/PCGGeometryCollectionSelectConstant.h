// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsFractureElementBase.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"

#include "PCGGeometryCollectionSelectConstant.generated.h"

/** Selects either every bone in the collection, or none, with no reference to any other input. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectConstantFactoryData
	: public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	bool bAlwaysPass = true;

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * A fixed GC Selector that always resolves to every bone or to no bones.
 *
 * Useful as a neutral placeholder while building a selection graph, or as an explicit "everything"/"nothing"
 * leaf for GC | Select | AND / OR / NOT. Only the two named aliases appear in the context menu; there is no third,
 * unconfigured default.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections|Constants",
	meta=(Keywords="Geometry Collection GC Select Constant Always Pass Fail True False All None",
		DeprecatedNode, DeprecationMessage="Use Selector | All or Selector | None (any domain)."))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectConstantSettings
	: public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
	/** Hidden from the palette since 2026-12-17: Selector | All and Selector | None do this for every domain. Saved nodes still load and run. */
	UPCGGeometryCollectionSelectConstantSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectConstant"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bAlwaysPass = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
