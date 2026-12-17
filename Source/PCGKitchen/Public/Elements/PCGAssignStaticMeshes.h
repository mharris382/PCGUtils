// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGAssignStaticMeshes.generated.h"

namespace PCGAssignStaticMeshesConstants
{
	inline const FName MeshesPinLabel = TEXT("Meshes");
	inline const FName TargetsPinLabel = TEXT("Targets");
}

/** How a Meshes entry gets the label that pairs it with a target. */
UENUM()
enum class EPCGUtilsAssignStaticMeshesMatchBy : uint8
{
	/** The entry's Mesh Label Attribute (read per entry, or once from @Data for the whole attribute set). */
	Attribute,
	/** The mesh asset's short name, such as SM_Rock for /Game/Meshes/SM_Rock.SM_Rock. */
	AssetName UMETA(DisplayName="Asset Name"),
};

/**
 * Assigns static mesh assets to existing Static Mesh Components in the level, paired by label. Each Meshes entry
 * names a mesh asset and a label; each Targets entry names a component and a label. A target whose label has a
 * mesh gets that mesh; with Clear Unmatched, a target whose label has none gets no mesh.
 *
 * Built for meshes baked by DynMesh | Save Static Mesh. The assignment calls SetStaticMesh directly and raises no
 * property-changed event, so a PCG component regenerating in editor is not re-triggered by it.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Params",
	meta=(Keywords="assign set static mesh component bake baked asset apply label target replace swap"))
class PCGKITCHEN_API UPCGAssignStaticMeshesSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("AssignStaticMeshes")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Params); }
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	/** Disabled, the node passes Targets through, never Meshes. */
	virtual bool DoesPinSupportPassThrough(UPCGPin* InPin) const override;

	/**
	 * Required. Soft object path attribute (a String naming the path also works) on each Meshes entry: the Static
	 * Mesh asset to assign. Read per entry, or once from @Data for every entry. DynMesh | Save Static Mesh writes
	 * it as AssetPath.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Meshes", meta=(PCG_Overridable))
	FName MeshAttribute = TEXT("AssetPath");

	/** Where each Meshes entry's label comes from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Meshes", meta=(PCG_Overridable))
	EPCGUtilsAssignStaticMeshesMatchBy MatchBy = EPCGUtilsAssignStaticMeshesMatchBy::Attribute;

	/**
	 * Required with Match By Attribute. Name or String attribute on each Meshes entry holding its label. Read per
	 * entry, or once from @Data. DynMesh | Save Static Mesh carries the saved mesh's @Data onto its output, so a
	 * @Data.Label given to the mesh before saving (Param | Write Save Parameters reads the same one) arrives here.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Meshes",
		meta=(PCG_Overridable, EditCondition="MatchBy == EPCGUtilsAssignStaticMeshesMatchBy::Attribute", EditConditionHides))
	FName MeshLabelAttribute = TEXT("Label");

	/**
	 * Required. Soft object path attribute (or String) on each Targets entry: the Static Mesh Component to assign
	 * to. Read per entry, or once from @Data. Default ComponentReference, the name the engine's Get Actor Data
	 * writes for component references.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Targets", meta=(PCG_Overridable))
	FName TargetComponentAttribute = TEXT("ComponentReference");

	/** Required. Name or String attribute on each Targets entry holding its label. Read per entry, or once from @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Targets", meta=(PCG_Overridable))
	FName TargetLabelAttribute = TEXT("Label");

	/**
	 * A target whose label has no mesh this run gets its mesh set to none. Also applies when nothing is connected to
	 * Meshes, so a skipped bake branch clears the targets. A target whose mesh failed to load is left alone.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bClearUnmatched = true;

	/**
	 * Editor only: marks the level (or actor, with one file per actor) dirty when a component's mesh changes, so the
	 * assignment is saved. Raises no change event PCG listens to. Off leaves the change in memory only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bMarkPackageDirty = true;

	/**
	 * Written on the output (always: it is what the output reports). Soft object path attribute on each forwarded
	 * Targets entry naming the mesh the component has after this run; empty when it was cleared or has none.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName AssignedMeshAttribute = TEXT("AssignedMesh");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** What one Assign run did, for tests and the log. */
struct FPCGUtilsAssignStaticMeshesResult
{
	/** Targets whose component got a different mesh (including none) this run. */
	int32 NumChanged = 0;
	/** Targets whose component already had the mesh it would get; SetStaticMesh was not called. */
	int32 NumUnchanged = 0;
	/** Targets left alone: unmatched with Clear Unmatched off, or skipped by an error. */
	int32 NumSkipped = 0;
};

class PCGKITCHEN_API FPCGAssignStaticMeshesElement : public IPCGElement
{
public:
	/**
	 * Does the whole job: reads both pins' attribute sets, loads meshes, assigns them, and fills OutOutputs with the
	 * forwarded Targets. Logs one graph message per failed check. Context may be null (tests): messages then go to
	 * the log.
	 */
	static FPCGUtilsAssignStaticMeshesResult Assign(FPCGContext* Context, const UPCGAssignStaticMeshesSettings& Settings,
		const TArray<FPCGTaggedData>& MeshInputs, const TArray<FPCGTaggedData>& TargetInputs, TArray<FPCGTaggedData>& OutOutputs);

	/** Changes level objects. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	/** Writes to components, which PCG's data flow does not represent: a cache hit would skip the assignment. */
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
