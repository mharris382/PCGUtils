// Copyright Max Harris

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

PCGUTILSFRACTURE_API DECLARE_LOG_CATEGORY_EXTERN(LogPCGUtilsFracture, Log, All);

namespace PCGUtilsFracture
{
	/**
	 * The one colour every fracture-domain pin uses. Colour identifies the domain, the icon identifies the
	 * semantic type - so GC data, Fracture and GC Selection all share this and differ only by icon.
	 */
	inline const TCHAR* DomainColorHex = TEXT("2F7FA3FF");
}

class FPCGUtilsFractureModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	/** DynMesh -> GC and Builder -> DynMesh (for Builder -> GC chains) automatic conversion nodes. */
	void RegisterConversions();
	void UnregisterConversions();
	TArray<uint64> ConversionHandles;

#if WITH_EDITOR
	void RegisterPinColors();
	void OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason);
	void OnPreExit();
	bool bPinColorsRegistered = false;
#endif
};
