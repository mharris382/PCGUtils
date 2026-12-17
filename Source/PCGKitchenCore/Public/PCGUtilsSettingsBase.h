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
class PCGKITCHENCORE_API UPCGUtilsSettingsBase : public UPCGSettings
{
	GENERATED_BODY()

public:
	/** Registers the plugin's custom version, so a subclass can read it in its own Serialize without declaring it. */
	virtual void Serialize(FArchive& Ar) override;

	/**
	 * PCG points, paths, splines and bounds are in world space; DynMesh and Geometry Collection data is in the target
	 * actor's local space. On: this node converts between the two, bringing world-space inputs into the mesh's space
	 * and taking what it emits from the mesh back out to world space. Off: the node treats every input as already in
	 * one shared space and converts nothing. Turn it off when your points or paths were made in local space (for
	 * example read off a mesh with world conversion off), or the result lands offset by the actor's transform.
	 *
	 * Shown at the top of the panel, and only on nodes that relate the two spaces (UsesLocalSpaceConversion).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Space", meta=(PCG_Overridable, DisplayName="Convert To Local Space"))
	bool bConvertWorldToLocal = true;

#if WITH_EDITOR
	/**
	 * Whether Convert To Local Space means anything on this node: true for a node that mixes mesh or Geometry Collection
	 * data with points, paths, splines or bounds. The panel hides the setting when this is false. Editor only: at run
	 * time a node that does not use the flag simply never reads it.
	 */
	virtual bool UsesLocalSpaceConversion() const { return false; }
#endif

protected:
	/**
	 * For a node whose own space switch was replaced by Convert To Local Space: call from PostLoad with the old
	 * (now hidden) property and its old default. A saved non-default value is copied into bConvertWorldToLocal and the
	 * old property reset, so it is migrated once. Old switches all meant "convert" when true.
	 */
	void MigrateLegacySpaceSwitch(bool& bOldSwitch, bool bOldDefault);

#if WITH_EDITOR
	/** Gives input-shorthand members their plain override labels (Distance, DistanceAttribute). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
};
