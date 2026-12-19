// Copyright Max Harris
#pragma once

#include "PCGSettings.h"
#include "PCGElement.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "Resources/PCGDynamicMeshManagedComponent.h"
#include "PCGUtilsSettingsBase.h"
#include "PCGDynMeshComponentOutput.generated.h"

class AActor;

/** Component output is a side effect, not a mesh process: the input data remains unmodified. */
UCLASS(Abstract)
class PCGKITCHENDYNMESH_API UPCGDynMeshComponentOutputSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()
public:

	/** Optional actor to own the generated components. Does not change the input mesh's coordinate frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	TSoftObjectPtr<AActor> TargetActor;

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMesh); }
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** The mesh is in the target actor's space; the components are placed in the world. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bInputIsActorLocal = true;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Managed component output for PCGUtils full actor-local DynMeshes. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh spawn component output actor local rotation scale material list set"))
class PCGKITCHENDYNMESH_API UPCGDynMeshSpawnSettings : public UPCGDynMeshComponentOutputSettings
{
	GENERATED_BODY()
#if WITH_EDITOR
public:
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSpawn"); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGUtils", "DynMeshSpawnTitle", "DynMesh | Spawn"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGUtils", "DynMeshSpawnTooltip", "Spawn managed DynMesh components using each input's full actor transform, including rotation and scale. Output data is passed through unchanged."); }
#endif
};

class PCGKITCHENDYNMESH_API FPCGDynMeshComponentOutputElement : public IPCGElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings*) const override { return false; }
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/** Separate resource identity prevents two output nodes sharing one component. */
UCLASS()
class PCGKITCHENDYNMESH_API UPCGDynMeshOutputManagedComponent : public UPCGDynamicMeshManagedComponent
{
	GENERATED_BODY()
public:
	UPROPERTY(Transient)
	TObjectPtr<const UPCGSettingsInterface> OutputSettings;
	UPROPERTY(Transient)
	int32 InputIndex = INDEX_NONE;
	UPROPERTY(Transient)
	TWeakObjectPtr<AActor> FrameActor;
	UPROPERTY(Transient)
	FTransform MeshToWorld = FTransform::Identity;
	virtual void MarkAsReused() override;
};
