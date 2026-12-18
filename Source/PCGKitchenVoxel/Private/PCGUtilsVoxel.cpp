// Copyright Max Harris

#include "PCGUtilsVoxel.h"

#if WITH_EDITOR
#include "PCGModule.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Misc/CoreDelegates.h"
#include "Selectors/PCGVoxelSelector.h"
#endif

IMPLEMENT_MODULE(FPCGUtilsVoxelModule, PCGKitchenVoxel)

void FPCGUtilsVoxelModule::StartupModule()
{
#if WITH_EDITOR
	if (FPCGModule::IsPCGModuleLoaded())
	{
		RegisterPinColors();
	}
	else
	{
		FModuleManager::Get().OnModulesChanged().AddRaw(this, &FPCGUtilsVoxelModule::OnModulesChanged);
	}

	// The registry lives in the PCG module; clean up on PreExit (as PCGUtilsPainter does) rather than in
	// ShutdownModule, since module shutdown order is not guaranteed.
	FCoreDelegates::OnPreExit.AddRaw(this, &FPCGUtilsVoxelModule::OnPreExit);
#endif
}

void FPCGUtilsVoxelModule::ShutdownModule()
{
#if WITH_EDITOR
	FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
#endif
}

#if WITH_EDITOR
void FPCGUtilsVoxelModule::RegisterPinColors()
{
	if (bPinColorsRegistered)
	{
		return;
	}

	// A light tan, in the warm family of the Voxel | node titles.
	static const FLinearColor SelectorPinColor = FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("D2B48CFF")));

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGVoxelSelectorDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return SelectorPinColor; });

	bPinColorsRegistered = true;
}

void FPCGUtilsVoxelModule::OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (ModuleName == FName(TEXT("PCG")) && ChangeReason == EModuleChangeReason::ModuleLoaded)
	{
		RegisterPinColors();
		FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	}
}

void FPCGUtilsVoxelModule::OnPreExit()
{
	if (!bPinColorsRegistered || !FPCGModule::IsPCGModuleLoaded())
	{
		return;
	}

	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGVoxelSelectorDataTypeInfo::AsId());
	bPinColorsRegistered = false;
}
#endif
