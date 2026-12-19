// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Compound/PCGUtilsCompoundSelectors.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"

#include "PCGDynMeshCompoundSelector.generated.h"

/**
 * The DynMesh Selector made by Select | AND / OR / NOT: holds its operands and combines them per element in the
 * consumer's element type, each operand converted and inverted first, stopping at the first operand that decides.
 *
 * Moved from PCGUtilsDynMesh (UPCGDynMeshSelectionFactoryGroupData) on 2026-12-09; Config/DefaultPCGUtils.ini
 * redirects the old names.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENSELECTORS_API UPCGDynMeshCompoundSelectorData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> ChildFactories;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;
	virtual bool PriorityAffectsResult() const override { return false; }
	virtual FString GetCompositionLabel() const override;
	virtual void GetChildSelectors(TArray<const UPCGUtilsDynMeshSelectionFactoryData*>& OutChildren) const override;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Select | AND, Select | OR, Select | NOT: combines DynMesh Selectors. AND and OR take any number on the Selectors
 * pin, NOT exactly one. Has the DynMesh selection node's Selection Domain, Invert and Representation (a Selector,
 * or a Selection evaluated against Candidates), and stays bound when fed a bound Selector (gold output, bound to the
 * same mesh; inputs bound to different meshes are an error).
 *
 * Moved from PCGUtilsDynMesh (UPCGDynMeshSelectionFactoryGroupProviderSettings) on 2026-12-09 into the shared
 * compound selector family; Config/DefaultPCGUtils.ini redirects the old class and its mode enum, so saved graphs
 * load unchanged.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Intersect Add Union Invert Selection Logic Selector DynMesh Select AND OR NOT Compound combine selections",
		AutomaticDomain="Dynamic", AutomaticDomainTooltip="Auto: the element type comes from whatever consumes this Selector (vertices, edges or triangles), decided when the graph runs. Every input is tested per element of that type and the results are combined. Inputs with different Selection Domains are not an error: each is tested in its own domain, converted to the consumer's type, then combined."))
class PCGKITCHENSELECTORS_API UPCGDynMeshCompoundSelectorSettings : public UPCGUtilsDynMeshSelectionSourceSettings
{
	GENERATED_BODY()

protected:
	/** Auto combines in the consumer's element type; a fixed Selection Domain combines in that type, then converts. */
	virtual bool ExposesSelectionDomain() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSelectionFactoryGroup"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsCompoundSelectorMode Mode = EPCGUtilsCompoundSelectorMode::And;

	/**
	 * Order among the selectors of the pin this one is wired into: DynMesh tests higher Priority first, so AND / OR
	 * can stop sooner. Never changes what is selected, and is not part of this selector's cache identity.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** The Selector pin reads bound (gold) while a bound Selector is wired into Selectors, rule (yellow) otherwise. */
	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> SourceInputPinProperties() const override;
};
