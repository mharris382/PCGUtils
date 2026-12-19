// Copyright Max Harris

#include "PCGUtilsSettingsBase.h"

#include "Details/PCGUtilsInputShorthands.h"
#include "PCGUtilsCustomVersion.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsSettingsBase)

void UPCGUtilsSettingsBase::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
}

void UPCGUtilsSettingsBase::MigrateLegacySpaceSwitch(bool& bOldSwitch, const bool bOldDefault)
{
	if (bOldSwitch != bOldDefault)
	{
		bConvertWorldToLocal = bOldSwitch;
		bOldSwitch = bOldDefault;
	}
}

#if WITH_EDITOR
FString PCGUtilsPaletteSearch::GetClassKeywords(const UClass* SettingsClass)
{
	return SettingsClass ? SettingsClass->GetMetaData(TEXT("Keywords")) : FString();
}

TArray<FPCGPreConfiguredSettingsInfo> PCGUtilsPaletteSearch::WithClassKeywords(const UPCGSettings* Settings, TArray<FPCGPreConfiguredSettingsInfo> Presets)
{
	const FString Keywords = GetClassKeywords(Settings ? Settings->GetClass() : nullptr);
	if (Keywords.IsEmpty())
	{
		return Presets;
	}
	for (FPCGPreConfiguredSettingsInfo& Preset : Presets)
	{
		// Words are matched one by one, so the order does not matter; the preset's own hints stay as written.
		const FString Hints = Preset.SearchHints.ToString();
		Preset.SearchHints = FText::FromString(Hints.IsEmpty() ? Keywords : Keywords + TEXT(" ") + Hints);
	}
	return Presets;
}
#endif

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGUtilsSettingsBase::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	if (!UsesLocalSpaceConversion())
	{
		// The switch is on every PCGUtils node but means something only on some: no override pin on the others.
		static const FName SpaceSwitch = GET_MEMBER_NAME_CHECKED(UPCGUtilsSettingsBase, bConvertWorldToLocal);
		Params.RemoveAll([](const FPCGSettingsOverridableParam& Param)
		{
			return Param.PropertiesNames.Num() == 1 && Param.PropertiesNames[0] == SpaceSwitch;
		});
	}
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif
