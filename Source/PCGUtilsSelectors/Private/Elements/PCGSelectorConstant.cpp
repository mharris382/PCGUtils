// Copyright Max Harris

#include "Elements/PCGSelectorConstant.h"

#include "PCGContext.h"
#include "Selectors/PCGUtilsConstantPointSelector.h"

#define LOCTEXT_NAMESPACE "PCGSelectorConstant"

namespace PCGSelectorConstantPrivate
{
	/** A palette entry's index: the Selects value times this, plus the Domain value. */
	constexpr int32 SelectorConstantIndexStride = 16;

	FText SelectorConstantTitle(EPCGUtilsSelectorConstant Selects)
	{
		return Selects == EPCGUtilsSelectorConstant::None ? LOCTEXT("NoneTitle", "Selector | None") : LOCTEXT("AllTitle", "Selector | All");
	}
}

#if WITH_EDITOR
FText UPCGSelectorConstantSettings::GetDefaultNodeTitle() const
{
	return PCGSelectorConstantPrivate::SelectorConstantTitle(Selects);
}

FText UPCGSelectorConstantSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects everything (All) or nothing (None), whatever it is asked about: a switch for a selector input. Domain says "
		"which selector comes out (Voxel, DynMesh or GC); Invert swaps All and None. On a Voxel pin, None alone selects no "
		"cell, unlike an unconnected pin (every cell); beside other selectors, All selects everything on a Voxel or GC pin and "
		"changes nothing on a DynMesh pin, and None changes nothing on a Voxel or GC pin and leaves nothing on a DynMesh pin.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGSelectorConstantSettings::GetPreconfiguredInfo() const
{
	using namespace PCGSelectorConstantPrivate;
	TArray<FPCGPreConfiguredSettingsInfo> Infos;
	for (const EPCGUtilsSelectorConstant Value : { EPCGUtilsSelectorConstant::All, EPCGUtilsSelectorConstant::None })
	{
		for (const EPCGUtilsSelectorDomain Each : { EPCGUtilsSelectorDomain::Voxel, EPCGUtilsSelectorDomain::DynMesh, EPCGUtilsSelectorDomain::GC })
		{
			Infos.Emplace(
				static_cast<int32>(Value) * SelectorConstantIndexStride + static_cast<int32>(Each),
				FText::Format(LOCTEXT("Entry", "{0} ({1})"), SelectorConstantTitle(Value), GetDomainDisplayText(Each)),
				FText::Format(LOCTEXT("EntryTooltip", "{0}\n\nPlaced with Domain set to {1}; Domain and Selects can be changed on the node."),
					GetNodeTooltipText(), GetDomainDisplayText(Each)));
		}
	}
	return Infos;
}

void UPCGSelectorConstantSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	using namespace PCGSelectorConstantPrivate;
	const int32 DomainValue = PreconfiguredInfo.PreconfiguredIndex % SelectorConstantIndexStride;
	const int32 SelectsValue = PreconfiguredInfo.PreconfiguredIndex / SelectorConstantIndexStride;
	if (const UEnum* DomainEnum = StaticEnum<EPCGUtilsSelectorDomain>(); DomainEnum && DomainEnum->IsValidEnumValue(DomainValue))
	{
		Domain = static_cast<EPCGUtilsSelectorDomain>(DomainValue);
	}
	if (const UEnum* SelectsEnum = StaticEnum<EPCGUtilsSelectorConstant>(); SelectsEnum && SelectsEnum->IsValidEnumValue(SelectsValue))
	{
		Selects = static_cast<EPCGUtilsSelectorConstant>(SelectsValue);
	}
}

bool UPCGSelectorConstantSettings::CanEditChange(const FProperty* InProperty) const
{
	// Nothing is converted to points, so the conversion settings do nothing here.
	if (InProperty)
	{
		const FName Name = InProperty->GetFName();
		if (Name == GET_MEMBER_NAME_CHECKED(UPCGSelectorConstantSettings, VoxelConversion)
			|| Name == GET_MEMBER_NAME_CHECKED(UPCGSelectorConstantSettings, DynMeshConversion)
			|| Name == GET_MEMBER_NAME_CHECKED(UPCGSelectorConstantSettings, GCConversion))
		{
			return false;
		}
	}
	return Super::CanEditChange(InProperty);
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
