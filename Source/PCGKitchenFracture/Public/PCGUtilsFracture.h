// Copyright Max Harris

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

PCGKITCHENFRACTURE_API DECLARE_LOG_CATEGORY_EXTERN(LogPCGUtilsFracture, Log, All);

// The domain colour (PCGUtilsFracture::DomainColorHex) lives with the geometry collection module.
#include "PCGUtilsGeometryCollection.h"

class FPCGUtilsFractureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

#if WITH_EDITOR
private:
	void RegisterPinColors();
	void OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason);
	void OnPreExit();
	bool bPinColorsRegistered = false;
#endif
};
