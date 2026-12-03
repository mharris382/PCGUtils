// Copyright Max Harris

#include "Elements/PCGUtilsPointSelectorProvider.h"

#include "PCGContext.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selectors/PCGUtilsPointSelector.h"

#if WITH_EDITOR
EPCGSettingsType UPCGUtilsPointSelectorProviderSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Selectors);
}

FLinearColor UPCGUtilsPointSelectorProviderSettings::GetNodeTitleColor() const
{
	return PCGUtilsSelectorColors::Neutral();
}
#endif

FName UPCGUtilsPointSelectorProviderSettings::GetMainOutputPin() const
{
	return PCGUtilsSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGUtilsPointSelectorProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsSelectorDataTypeInfo::AsId();
}

UPCGUtilsFactoryData* UPCGUtilsPointSelectorProviderSettings::CreateFactoryBase(FPCGContext* InContext) const
{
	check(InContext);
	UPCGUtilsPointSelectorData* PointSelector = CreatePointSelector(InContext);
	if (!PointSelector)
	{
		return nullptr;
	}
	// Carried on the selector; the domain it is converted to applies it, once, with its own invert.
	PointSelector->bInvert = bInvert;
	if (!PointSelector->Prepare(InContext))
	{
		return nullptr;
	}
	return PointSelector;
}
