// Copyright Max Harris

#include "PCGUtilsSettingsBase.h"

#include "Details/PCGUtilsInputShorthands.h"
#include "PCGUtilsCustomVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsSettingsBase)

void UPCGUtilsSettingsBase::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGUtilsSettingsBase::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif
