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
 * Builder | To DynMesh: turns Builders straight into DynMesh data, as authored. No seed points, so nothing is fitted:
 * Scale To Fit, Justification, Padding and Orientation do not apply, and every leaf keeps its authored size.
 *
 * The same realisation as DynMesh | Copy Builders in No Seeds mode (one shared implementation), with no settings: one
 * DynMesh per Builder, with that Builder's tags, its origin at the actor. Copy Builders is for placing Builders on
 * points; this is the plain conversion, inserted when a Builder is wired to a DynMesh pin.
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
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
#endif

	/**
	 * Not a setting any more (2026-12-18): not shown and not overridable. The Builder's origin sits at the PCG actor's
	 * origin. A node saved as World keeps putting it at the world origin.
	 */
	UPROPERTY()
	EPCGUtilsDynMeshBuilderSpace Space = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/**
	 * Not a setting any more (2026-12-18): not shown and not overridable. A node saved before that with it off keeps
	 * merging its Builders into one DynMesh.
	 */
	UPROPERTY()
	bool bOnePerBuilder = true;

	/** Nodes saved before FPCGUtilsCustomVersion::FromBuilderOnePerBuilder load with One Per Builder's old default, off. */
	virtual void Serialize(FArchive& Ar) override;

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
