// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshBindSelection.generated.h"

namespace PCGDynMeshBindSelectionConstants
{
	/** The mesh the Selector is bound to: DynMesh, DynMesh Selection (its mesh) or a Builder. First: what the output describes. */
	inline const FName MeshPin = TEXT("Mesh");
	/** The Selector to bind: any rule Selector, or a bound one (re-bound to this mesh). */
	inline const FName SelectorInputPin = TEXT("Selector");
	inline const FName SelectorOutputPin = TEXT("Selector");
}

/**
 * Select | Bind: turns a rule Selector into a bound (gold) Selector for one mesh or Builder, so inspecting it (A) shows
 * the mesh with the selection solved on it.
 *
 * Binding is for seeing, not for freezing: the bound Selector selects exactly what the rule selects, on whatever mesh
 * a node uses it on, in that node's element type. It holds the rule and a reference to the mesh; nothing is written
 * to the mesh and no element IDs are stored. AND / OR / NOT and the Selector decorators keep a bound input bound.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh Bind Bound Selector Inspect Preview Solve"))
class PCGKITCHENDYNMESH_API UPCGDynMeshBindSelectionSettings : public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshSelection);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshBindSelection"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	virtual FName GetMainOutputPin() const override { return PCGDynMeshBindSelectionConstants::SelectorOutputPin; }

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/**
 * One bound Selector per (mesh input, Selector input) pair, mesh-major, each tagged with both inputs' tags. Captures
 * the rule and the mesh by reference only (no copy, no evaluation), so it is cheap and safe on any thread.
 */
class PCGKITCHENDYNMESH_API FPCGDynMeshBindSelectionElement final : public IPCGElement
{
public:
	virtual void DisabledPassThroughData(FPCGContext* Context) const override;

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
