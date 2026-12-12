// Copyright Max Harris

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

/**
 * Selectors that belong to no one domain, and the Selector | nodes. A Selector only knows points and is its own pin
 * type; the Selector | To Voxel, To DynMesh and To GC nodes turn one into that domain's own selector, using the
 * domain's own conversion to points. The module registers those three conversions, so the PCG editor inserts the
 * node when a Selector wire is dropped on a domain's selector pin. A Selector | node can also convert inline: its
 * Domain setting (EPCGUtilsSelectorDomain) makes its output that domain's pin. See Docs/PCGUtilsSelectors.md.
 */
class FPCGUtilsSelectorsModule : public IModuleInterface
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
