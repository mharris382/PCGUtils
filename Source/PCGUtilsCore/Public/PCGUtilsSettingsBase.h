// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"

#include "PCGUtilsSettingsBase.generated.h"

/**
 * Common parent of PCGUtils node settings, whatever data the node works on.
 *
 * It holds only what is the same for every domain: the plugin's custom version on every save and load, and plain
 * override pin labels for input shorthands. It declares no pins, no category and no colour; those belong to the
 * domain bases beneath it (mesh, voxel, geometry collection).
 *
 * Nodes that must derive from an engine settings class with real behaviour (the Get ... Data family on
 * UPCGDataFromActorSettings, the primitive creators) stay outside this base.
 */
UCLASS(Abstract, ClassGroup=(Procedural))
class PCGUTILSCORE_API UPCGUtilsSettingsBase : public UPCGSettings
{
	GENERATED_BODY()

public:
	/** Registers the plugin's custom version, so a subclass can read it in its own Serialize without declaring it. */
	virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
protected:
	/** Gives input-shorthand members their plain override labels (Distance, DistanceAttribute). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
};
