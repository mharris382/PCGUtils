// Copyright Max Harris

#include "PCGUtilsSelectors.h"

#include "Elements/PCGSelectorConversions.h"

#if WITH_EDITOR
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Misc/CoreDelegates.h"
#include "PCGModule.h"
#include "Selectors/PCGUtilsPointSelector.h"
#endif

IMPLEMENT_MODULE(FPCGUtilsSelectorsModule, PCGKitchenSelectors)

void FPCGUtilsSelectorsModule::StartupModule()
{
	PCGUtilsSelectorConversions::RegisterConversions();

#if WITH_EDITOR
	if (FPCGModule::IsPCGModuleLoaded())
	{
		RegisterPinColors();
	}
	else
	{
		FModuleManager::Get().OnModulesChanged().AddRaw(this, &FPCGUtilsSelectorsModule::OnModulesChanged);
	}

	// The registry lives in the PCG module; clean up on PreExit (as PCGUtilsVoxel does) rather than in
	// ShutdownModule, since module shutdown order is not guaranteed.
	FCoreDelegates::OnPreExit.AddRaw(this, &FPCGUtilsSelectorsModule::OnPreExit);
#endif
}

void FPCGUtilsSelectorsModule::ShutdownModule()
{
	PCGUtilsSelectorConversions::UnregisterConversions();

#if WITH_EDITOR
	FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
#endif
}

#if WITH_EDITOR
void FPCGUtilsSelectorsModule::RegisterPinColors()
{
	if (bPinColorsRegistered)
	{
		return;
	}
	// The neutral slate of the Selector | node titles: a Selector belongs to no one domain.
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGUtilsSelectorDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return PCGUtilsSelectorColors::Neutral(); });
	bPinColorsRegistered = true;
}

void FPCGUtilsSelectorsModule::OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (ModuleName == FName(TEXT("PCG")) && ChangeReason == EModuleChangeReason::ModuleLoaded)
	{
		RegisterPinColors();
		FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	}
}

void FPCGUtilsSelectorsModule::OnPreExit()
{
	if (!bPinColorsRegistered || !FPCGModule::IsPCGModuleLoaded())
	{
		return;
	}
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGUtilsSelectorDataTypeInfo::AsId());
	bPinColorsRegistered = false;
}
#endif
