// Copyright Max Harris

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"

PCGKITCHENCOMPONENTS_API DECLARE_LOG_CATEGORY_EXTERN(LogPCGUtilsComponents, Log, All);

/**
 * The PCGUtils authoring layer: PCG Actor, PCG spline/marker/volume/shape path components, Static Mesh Brushes and the
 * Get nodes that read them. No PCG element module depends on this one, so it can be removed from the plugin; see the
 * "Module layout" section of the plugin README.
 */
class FPCGUtilsComponentsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
