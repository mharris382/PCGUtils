// Copyright Max Harris

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

PCGKITCHENGEOMETRYCOLLECTION_API DECLARE_LOG_CATEGORY_EXTERN(LogPCGUtilsGeometryCollection, Log, All);

namespace PCGUtilsFracture
{
	/**
	 * The one colour every geometry-collection-domain pin uses. Colour identifies the domain, the icon identifies the
	 * semantic type - so GC data, Fracture and GC Selection all share this and differ only by icon.
	 * The namespace keeps its name from when this module was part of PCGUtilsFracture.
	 */
	inline const TCHAR* DomainColorHex = TEXT("2F7FA3FF");
}

class FPCGUtilsGeometryCollectionModule : public IModuleInterface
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
