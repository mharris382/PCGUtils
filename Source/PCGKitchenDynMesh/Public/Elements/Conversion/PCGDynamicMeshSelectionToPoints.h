#pragma once

#include "Data/PCGUtilsDynMeshIdentity.h"
#include "CoreMinimal.h"
#include "PCGCommon.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGDynamicMeshSelectionToPoints.generated.h"

/**
 * Converts an existing Dynamic Mesh Selection's unique mesh vertices to PCG points.
 *
 * Documented exception to the module's standard unified DynMesh/Selection + Selector input contract
 * (see PCGUtilsDynMesh/AGENTS.md, "Every operation should support DynMesh Selection data and the optional
 * Selector input"): this node's whole purpose is converting an *already materialized* selection to points
 * without paying to copy or resolve the rest of the mesh, so it intentionally accepts only DynMesh Selection
 * data - no bare DynMesh input, no Selector pin. A bare mesh's vertices are already served by DynMesh To Points.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh selection selector to points convert index array list"))
class PCGKITCHENDYNMESH_API UPCGDynamicMeshSelectionToPointsSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSelectionToPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title;	}
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	/** The mesh is in the target actor's space; the points it emits are world space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** Add the source dynamic-mesh vertex ID to every generated point. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	bool bOutputVertexIndex = false;

	/** Attribute that receives the source dynamic-mesh vertex ID. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "bOutputVertexIndex"))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/** Include a vertex when any incident source element is selected. Disable to require full inclusion. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bAllowPartialInclusion = true;

	/**
	 * Write the source mesh's ID and operation count (see Identity) onto the points' @Data, so a later node (the
	 * Groups pin of DynMesh | Merge at First / Last / Center) knows which mesh these points were read from.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", meta=(PCG_Overridable))
	bool bWriteMeshID = true;

	/** The two @Data attributes the mesh identity is kept in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", AdvancedDisplay, meta=(PCG_Overridable, ShowOnlyInnerProperties, EditCondition="bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bOutputToWorldSpace = true;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynamicMeshSelectionToPointsElement : public IPCGDynamicMeshBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
