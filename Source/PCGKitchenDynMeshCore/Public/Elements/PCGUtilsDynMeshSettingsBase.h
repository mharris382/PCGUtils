// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGUtilsSettingsBase.h"

#include "PCGUtilsDynMeshSettingsBase.generated.h"

/**
 * Parent of PCGUtils nodes whose main data is a dynamic mesh. It replaces the engine's UPCGDynamicMeshBaseSettings
 * and gives the same defaults: one required mesh input, one mesh output, and the Dynamic Mesh palette type. A node
 * overrides any of the three as it needs.
 *
 * Elements keep deriving from the engine's IPCGDynamicMeshBaseElement, which is what makes mesh stealing safe.
 * Nodes of another domain that also handle meshes (voxel to mesh, geometry collection conversions) do not derive from
 * this class; they call the plain functions in this module.
 */
UCLASS(Abstract, ClassGroup=(Procedural))
class PCGKITCHENDYNMESHCORE_API UPCGUtilsDynMeshSettingsBase : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::DynamicMesh; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
};
