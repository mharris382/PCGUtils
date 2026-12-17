#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGDynMeshActorSpaceTransform.generated.h"

UENUM()
enum class EPCGDynMeshActorSpaceTransformDirection : uint8
{
	ToWorld,
	ToLocal
};

/** Transforms Dynamic Mesh data between actor-local and world space. Exposed only through ToWorld and ToLocal aliases. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh to world local space actor transform"))
class PCGKITCHENDYNMESH_API UPCGDynMeshActorSpaceTransformSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bIgnoreRotation = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bIgnoreScale = false;

	EPCGDynMeshActorSpaceTransformDirection GetDirection() const { return Direction; }

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshDeform);
	}
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title;	}
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY()
	EPCGDynMeshActorSpaceTransformDirection Direction = EPCGDynMeshActorSpaceTransformDirection::ToWorld;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshActorSpaceTransformElement : public IPCGDynamicMeshBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
