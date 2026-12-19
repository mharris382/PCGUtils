// Copyright Max Harris

#include "Elements/PCGSelectorConstant.h"
#include "PCGUtilsSettingsBase.h"

#include "PCGContext.h"
#include "Selectors/PCGUtilsConstantPointSelector.h"

#define LOCTEXT_NAMESPACE "PCGSelectorConstant"

namespace PCGSelectorConstantPrivate
{
	FText SelectorConstantTitle(EPCGUtilsSelectorConstant Selects)
	{
		return Selects == EPCGUtilsSelectorConstant::None ? LOCTEXT("NoneTitle", "Selector | None") : LOCTEXT("AllTitle", "Selector | All");
	}
}

#if WITH_EDITOR
FText UPCGSelectorConstantSettings::GetUndecoratedNodeTitle() const
{
	return PCGSelectorConstantPrivate::SelectorConstantTitle(Selects);
}

FText UPCGSelectorConstantSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects everything (All) or nothing (None), whatever it is asked about: a switch for a selector input. Invert swaps "
		"All and None. Wire it onto a Voxel, DynMesh or GC selector pin and the matching Selector | To node is inserted. "
		"On a Voxel pin, None alone selects no cell, unlike an unconnected pin (every cell); beside other selectors, All "
		"selects everything on a Voxel or GC pin and changes nothing on a DynMesh pin, and None changes nothing on a Voxel "
		"or GC pin and leaves nothing on a DynMesh pin.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGSelectorConstantSettings::GetPreconfiguredInfo() const
{
	using namespace PCGSelectorConstantPrivate;
	// One node, two palette entries: the index is the Selects value.
	TArray<FPCGPreConfiguredSettingsInfo> Infos;
	for (const EPCGUtilsSelectorConstant Value : { EPCGUtilsSelectorConstant::All, EPCGUtilsSelectorConstant::None })
	{
		Infos.Emplace(static_cast<int32>(Value), SelectorConstantTitle(Value),
			FText::Format(LOCTEXT("EntryTooltip", "{0}\n\nSelects can be changed on the node."), GetNodeTooltipText()));
	}
	return PCGUtilsPaletteSearch::WithClassKeywords(this, Infos);
}

void UPCGSelectorConstantSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (const UEnum* SelectsEnum = StaticEnum<EPCGUtilsSelectorConstant>(); SelectsEnum && SelectsEnum->IsValidEnumValue(PreconfiguredInfo.PreconfiguredIndex))
	{
		Selects = static_cast<EPCGUtilsSelectorConstant>(PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

UPCGUtilsPointSelectorData* UPCGSelectorConstantSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	UPCGUtilsConstantPointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsConstantPointSelectorData>(InContext);
	Selector->bSelectAll = Selects == EPCGUtilsSelectorConstant::All;
	return Selector;
}

#undef LOCTEXT_NAMESPACE
