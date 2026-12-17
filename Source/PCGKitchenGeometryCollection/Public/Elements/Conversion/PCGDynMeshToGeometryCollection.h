// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "PCGCommon.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGDynMeshToGeometryCollection.generated.h"

namespace PCGDynMeshToGeometryCollectionConstants
{
	inline const FName MeshInputPin = TEXT("DynMesh");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/** What counts as one island when DynMesh To GC splits a mesh into one bone per connected component. */
USTRUCT(BlueprintType)
struct PCGKITCHENGEOMETRYCOLLECTION_API FPCGUtilsGCSplitIslandsSettings
{
	GENERATED_BODY()

	/** Treat coincident vertices as connected even when the topology does not join them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Split Islands")
	bool bConnectIslandsByVertexOverlap = false;

	/** Vertices closer than this are considered overlapping (with Connect Islands By Vertex Overlap). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Split Islands", meta=(Units="cm", ClampMin="0.0"))
	float ConnectVerticesThreshold = 0.001f;

	/** If > 0, bridge islands whose surfaces are within this vertex-to-triangle distance. 0 disables. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Split Islands", meta=(Units="cm", ClampMin="0.0"))
	float VertexToSurfaceBridgeDistance = 0.0f;
};

/**
 * Builds a transient Geometry Collection from one or more DynMeshes so the Fracture backend can be used as a
 * procedural modelling step. No asset, actor or component is created.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection Mesh To Collection Fracture GC From DynMesh Convert GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGDynMeshToGeometryCollectionSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshToGC"); }
	/** A data bridge: the icon says everything the node does, so it draws compact with no title text. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/**
	 * Merge every DynMesh on the pin into one collection, each becoming its own bone under a shared root.
	 * When disabled, each input DynMesh produces its own single-bone collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bMergeInputsIntoOneCollection = true;

	/**
	 * Split each DynMesh into one bone per connected component. Useful when a mesh already contains separate
	 * shells; prefer feeding separate DynMeshes when you already have them apart. Shown as the checkbox on the
	 * Split Islands row; the row's options say what counts as connected.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(ScriptName="EnableSplitIslands", PCG_Overridable, InlineEditConditionToggle))
	bool bSplitIslands = false;

	/** How islands are found when Split Islands is on (the row's checkbox). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="bSplitIslands", DisplayName="Split Islands"))
	FPCGUtilsGCSplitIslandsSettings SplitIslands;

	/**
	 * Takes the interior material a mesh carries on @Data (written by GC | To DynMesh) as the material of faces cut
	 * later. A mesh without the attribute is not affected.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials", meta=(PCG_Overridable))
	bool bKeepInteriorMaterial = true;

	/** Optional @Data attribute (Soft Object Path or String) Keep Interior Material reads. Must match GC | To DynMesh's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials",
		meta=(PCG_Overridable, EditCondition="bKeepInteriorMaterial"))
	FName InteriorMaterialAttributeName = PCGUtilsGeometryCollectionIdentity::InteriorMaterialAttribute;

	//~Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
	//~End UObject interface

	/**
	 * Moves island options saved as the old top-level properties into SplitIslands. PostLoad calls it for nodes saved
	 * before FPCGUtilsCustomVersion::GCSplitIslandsToggle; public so tests can run it without an old archive.
	 */
	void MigrateDeprecatedSplitIslandsSettings();

	/**
	 * Name of the Bones-domain order guard attribute (Integer64, each bone's id) this node's GC data carries and every
	 * later revision keeps. GC nodes check it before reading Bones attributes, so a reordered Bones domain (for example
	 * after Sort Attributes) is an error instead of bones silently swapping values. Required: None is an error. Change
	 * it only if a Bones attribute of yours already uses the default name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName BoneGuardAttributeName = TEXT("GC_BoneId");

private:
	// Before 2026-12-10 these were top-level settings in a Split Islands category; PostLoad moves them into SplitIslands.
	// Loaded by name (the _DEPRECATED suffix is stripped when matching saved tags) and never saved again.
	UPROPERTY(meta=(DeprecatedProperty))
	bool bConnectIslandsByVertexOverlap_DEPRECATED = false;
	UPROPERTY(meta=(DeprecatedProperty))
	float ConnectVerticesThreshold_DEPRECATED = 0.001f;
	UPROPERTY(meta=(DeprecatedProperty))
	float VertexToSurfaceBridgeDistance_DEPRECATED = 0.0f;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGDynMeshToGeometryCollectionElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
