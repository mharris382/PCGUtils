// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGPrimitiveBuilderFactory.generated.h"

class UPCGCreatePrimitiveSettingsBase;

/**
 * Leaf Builder data: one Geometry Script primitive plus how it fits into a seed's bounds. This is the concrete
 * leaf of the generic DynMesh Builder architecture - it creates geometry rather than decorating it.
 *
 * `Primitive` here is a *runtime-built* options object, populated from the authoring node's own reflected,
 * overridable properties. It is an implementation detail of the Geometry Script call, not a place to hide
 * settings: every primitive parameter lives on the node itself so PCG can drive it through an override pin.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation")
class PCGKITCHENDYNMESH_API UPCGPrimitiveBuilderFactoryData : public UPCGUtilsDynMeshBuilderFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGCreatePrimitiveSettingsBase> Primitive;

	UPROPERTY()
	FPCGUtilsFittingDetails Fitting;

	virtual bool GetCarriedFitting(FPCGUtilsFittingDetails& OutFitting) const override
	{
		OutFitting = Fitting;
		return true;
	}

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Shared base for the per-primitive-type Builder nodes (Box Builder, Cylinder Builder, ...).
 *
 * Each concrete node declares its own primitive's parameters as ordinary `PCG_Overridable` properties, so
 * every one of them - dimensions, step counts, radii, angles - becomes a real PCG override pin. That is the
 * point of having one node per primitive type rather than a single node with an inline instanced options
 * object: properties inside an inline UObject cannot be driven by PCG at all.
 *
 * This base owns everything that is not primitive-specific: the Fitting block, the Builder output pin, and
 * assembling the leaf factory.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation", meta=(PCGExProxyInterface))
class PCGKITCHENDYNMESH_API UPCGPrimitiveBuilderProviderSettingsBase : public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	/** Two palette entries per shape: Builder | <Shape> and DynMesh | <Shape> (Output DynMesh on). */
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return OffersDynMeshOutput(); }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

public:
	virtual void PostInitProperties() override;

	/**
	 * Whether this node can put out a DynMesh itself (Output DynMesh). True for every shape node; false for a node
	 * whose input already is a mesh.
	 */
	virtual bool OffersDynMeshOutput() const { return true; }

	/** True when this node puts out DynMesh data rather than a Builder. */
	bool OutputsDynMesh() const { return bOutputDynMesh && OffersDynMeshOutput(); }

	/**
	 * Off (default): the node puts out a Builder, to place on points with DynMesh | Copy Builders or to use in a
	 * Builder chain. On: the node puts out the shape as DynMesh data, as authored (what Builder | To DynMesh would
	 * make of it); the Fitting settings do not apply and are hidden. Set by the DynMesh | <Shape> palette entries.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (DisplayName = "Output DynMesh", EditCondition = "bShowOutputDynMesh", EditConditionHides, HideEditConditionToggle))
	bool bOutputDynMesh = false;

	/**
	 * Output DynMesh only. Actor Local (default): the shape's origin is the PCG actor's origin. World: the shape's
	 * origin is the world origin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, DisplayName = "Space", EditCondition = "bOutputDynMesh && bShowOutputDynMesh", EditConditionHides))
	EPCGUtilsDynMeshBuilderSpace DynMeshSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/** OffersDynMeshOutput, for the edit conditions. Set in PostInitProperties; never saved. */
	UPROPERTY(Transient)
	bool bShowOutputDynMesh = true;

	/** Puts back the Scale To Fit default (Uniform) that nodes saved before it became None relied on. */
	virtual void Serialize(FArchive& Ar) override;

	/** How this primitive fits, aligns, pads, and offsets into each seed's bounds. Scale To Fit is off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (ShowOnlyInnerProperties, PCG_Overridable, EditCondition = "!bOutputDynMesh", EditConditionHides))
	FPCGUtilsFittingDetails Fitting;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	/**
	 * Builds the Geometry Script options object for this primitive type from this node's own (already
	 * override-resolved) properties. Called once per execution; the result is owned by the PCG context.
	 */
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const
		PURE_VIRTUAL(UPCGPrimitiveBuilderProviderSettingsBase::CreatePrimitiveSettings, return nullptr;);

	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

#if WITH_EDITOR
	using Super::GetChangeTypeForProperty;
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;

	/** The title for the current output: BuilderTitle ("Builder | Box") as it is, or "DynMesh | Box" with Output DynMesh on. */
	FText MakeShapeTitle(const FText& BuilderTitle) const;
#endif
};

/** Runs a shape node with Output DynMesh on: builds the shape once, as authored, and puts it out as DynMesh data. */
class PCGKITCHENDYNMESH_API FPCGPrimitiveBuilderDynMeshElement final : public IPCGElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
