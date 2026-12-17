// Copyright Max Harris

#include "Elements/PCGVoxelSettingsBase.h"

#include "Details/PCGUtilsInputShorthands.h"
#include "PCGContext.h"
#include "PCGPin.h"

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGVoxelSettingsBase::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

TArray<TObjectPtr<const UPCGVoxelSelectorData>> UPCGVoxelSettingsBase::GetVoxelSelectors(FPCGContext* Context) const
{
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> Selectors;
	if (UsesVoxelSelector() && Context)
	{
		// Optional: an empty pin is no selector, not an error.
		PCGUtilsFactories::GetInputFactories<UPCGVoxelSelectorData>(Context, PCGVoxelSelectorPins::SelectorLabel,
			Selectors, PCGVoxelSelectors::GetSelectorTypes(), /*bRequired=*/false);
	}
	return Selectors;
}

void UPCGVoxelSettingsBase::AddVoxelSelectorPin(TArray<FPCGPinProperties>& Pins, const FText& Tooltip) const
{
	if (!UsesVoxelSelector())
	{
		return;
	}
	FPCGPinProperties& Pin = Pins.Emplace_GetRef(PCGVoxelSelectorPins::SelectorLabel, FPCGVoxelSelectorDataTypeInfo::AsId(), true, true);
#if WITH_EDITOR
	Pin.Tooltip = Tooltip;
#endif
}
