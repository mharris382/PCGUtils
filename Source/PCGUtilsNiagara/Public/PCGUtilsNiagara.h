// Copyright Max Harris

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPCGUtilsNiagara, Log, All);

/**
 * PCG nodes that write into Niagara components: Niagara | Write User Parameters sets user parameters (scalars,
 * vectors, textures, meshes, materials) and array data interfaces from attribute sets and point data.
 * See Docs/PCGUtilsNiagara.md.
 */
class FPCGUtilsNiagaraModule : public IModuleInterface
{
};
