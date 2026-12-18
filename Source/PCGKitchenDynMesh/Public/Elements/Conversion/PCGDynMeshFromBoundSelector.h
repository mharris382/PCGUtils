// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshFromBoundSelector.generated.h"

/**
 * DynMesh | From Bound Selector: the meshes a bound Selector is bound to, as DynMesh data. The meshes are passed on as
 * they are (no copy, nothing selected or changed), one output per bound mesh, each carrying the Selector input's tags.
 * A Selector bound to a Builder has no mesh until the Builder is built, which is an error here.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Conversion",
	meta=(Keywords="DynMesh Bound Selector Bind Mesh Convert Conversion To From Get Target"))
class PCGKITCHENDYNMESH_API UPCGDynMeshFromBoundSelectorSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshFromBoundSelector"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshFromBoundSelectorElement final : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
