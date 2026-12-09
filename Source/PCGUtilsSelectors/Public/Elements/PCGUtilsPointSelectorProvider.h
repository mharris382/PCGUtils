// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsFactoryProvider.h"

#include "PCGUtilsPointSelectorProvider.generated.h"

class UPCGUtilsPointSelectorData;

/**
 * Base of every Selector | node: a node that makes a selector that belongs to no one domain. Its output pin is a
 * Selector (FPCGUtilsSelectorDataTypeInfo), which no Voxel, DynMesh or GC pin takes as it is: wiring it onto one of
 * those pins inserts the Selector | To Voxel, To DynMesh or To GC node, and that node holds the settings that say
 * how the domain's elements are shown to the selector as points.
 *
 * A subclass only says how to make its point selector (CreatePointSelector) and adds its own pins and settings.
 * It contains no per-domain code, and it is in the palette once.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors")
class PCGUTILSSELECTORS_API UPCGUtilsPointSelectorProviderSettings : public UPCGUtilsFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
#endif

	/** Always Selector. */
	virtual FName GetMainOutputPin() const override;

	/**
	 * Select everything the selector does not, among the same candidates. The domain the selector is converted to
	 * applies it: voxel cells, DynMesh elements, or GC pieces (never clusters).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

#if WITH_EDITOR
	/** Invert flags the placed node's title. No domain glyph: the domain it lands in is chosen downstream. */
	virtual bool IsNodeTitleInverted() const override { return bInvert; }
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsPointSelectorProviderSettings, bInvert);
	}
#endif

protected:
	/**
	 * The one thing a subclass implements: makes this node's point selector from its settings and input pins. Null
	 * (already logged on the graph) emits nothing. The base sets Invert and calls Prepare on it, so do not.
	 */
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const
		PURE_VIRTUAL(UPCGUtilsPointSelectorProviderSettings::CreatePointSelector, return nullptr;);

	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const override final;
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override final;
};
