// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsBase.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGDynMeshFromBuilder.generated.h"

/**
 * DynMesh | From Builder: turns Builders straight into DynMesh data, as authored. No seed points, so nothing is fitted:
 * Scale To Fit, Justification, Padding and Orientation do not apply, and every leaf keeps its authored size.
 *
 * The same realisation as DynMesh | Copy Builders in No Seeds mode (one shared implementation), with only the settings
 * that mean something without seeds. Copy Builders is for placing Builders on points; this is the plain conversion.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh Builder Builders From Convert Realize realise materialize make mesh as authored no seeds"))
class PCGKITCHENDYNMESH_API UPCGDynMeshFromBuilderSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshFromBuilder"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
#endif

	/** Empty for the defaults; "World" and/or "Per Builder" otherwise. */
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * Where the Builder's own origin lands. Actor Local (the default) puts it at the PCG actor's origin, so the mesh
	 * moves, turns and scales with the actor (its vertices are the Builder's own coordinates). World puts it at the
	 * world origin, axis-aligned and unscaled.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshBuilderSpace Space = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/**
	 * Off (the default): every Builder on the pin goes into one DynMesh, carrying the union of their tags. On: one
	 * DynMesh per Builder, each carrying that Builder's tags. A single Builder gives the same mesh either way.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bOnePerBuilder = false;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshFromBuilderElement : public IPCGElement
{
public:
	/** World space resolves the target actor's transform, which needs the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
