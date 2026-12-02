// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshMergeByDistance.generated.h"

namespace PCGDynMeshMergeConstants
{
	inline const FName GroupsPin = TEXT("Groups");
}

/** What DynMesh | Merge welds, and where the welded vertex ends up. Named after Blender's Merge menu. */
UENUM(BlueprintType)
enum class EPCGDynMeshMergeMode : uint8
{
	/** Weld vertices closer than Merge Distance. No Groups pin. */
	ByDistance UMETA(DisplayName="By Distance"),
	/** Weld each group on the Groups pin into one vertex, at the group's first vertex. */
	AtFirst UMETA(DisplayName="At First"),
	/** Weld each group on the Groups pin into one vertex, at the group's last vertex. */
	AtLast UMETA(DisplayName="At Last"),
	/** Weld each group on the Groups pin into one vertex, at the average position of the group's vertices. */
	AtCenter UMETA(DisplayName="At Center"),
};

/**
 * Welds vertices, like Blender's Merge. By Distance welds vertices that are close together. At First, At Last and At
 * Center weld groups of vertices, however far apart: each point data on the Groups pin is one group, its points name
 * mesh vertices by vertex ID, and their order is the selection order (sort the points to set it).
 *
 * UVs, normals, colors, material and PolyGroup IDs are kept. A weld the mesh cannot hold (three triangles on one edge,
 * or two triangles on the same three vertices) leaves those vertices separate at the same position, so no hole opens.
 *
 * Out: In, mutated. A DynMesh Selection or Selector limits which vertices may be welded.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh weld remove doubles merge vertices distance first last center collapse group selection selector"))
class PCGUTILSDYNMESH_API UPCGDynMeshMergeByDistanceSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshMergeByDistance"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/**
	 * By Distance welds near vertices. At First / At Last / At Center weld the groups on the Groups pin, which only
	 * exists in those modes. Not overridable: it changes the node's pins.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	EPCGDynMeshMergeMode Mode = EPCGDynMeshMergeMode::ByDistance;

	/** By Distance: the largest mesh-local distance between two vertices that are welded. Chains: A near B and B near C welds all three. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0001",
		EditCondition="Mode == EPCGDynMeshMergeMode::ByDistance", EditConditionHides))
	float MergeDistance = 1.0f;

	/** By Distance: place each welded vertex at the average position of its vertices; otherwise at the lowest-ID vertex. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode == EPCGDynMeshMergeMode::ByDistance", EditConditionHides))
	bool bAveragePosition = true;

	/**
	 * Group modes. Point attribute on the Groups pin, an integer, required: the mesh vertex ID each point stands for.
	 * DynMesh | To Points and DynMesh | Selection To Points write it under this name (Output Vertex Index).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode != EPCGDynMeshMergeMode::ByDistance", EditConditionHides))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/**
	 * Group modes: warn when a group was read off its mesh before a node that changed the mesh's topology (the group's
	 * operation count differs from the mesh's), because its vertex IDs may then name other vertices. The weld is still done.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable,
		EditCondition="Mode != EPCGDynMeshMergeMode::ByDistance", EditConditionHides))
	bool bWarnOnStaleGroups = true;

	/** Give each welded vertex the average vertex color of its vertices. Off: it keeps the color of the vertex that survives. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bAverageColors = true;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mesh Stats", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext*) const override;
	/** Groups are matched to meshes by their @Data identity, which a Builder does not have until it is realized. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return Mode == EPCGDynMeshMergeMode::ByDistance; }
	virtual FText GetBuilderInputRejectionReason() const override;
	virtual bool HasDynamicPins() const override { return true; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** One group of the Groups pin, copied out of its point data so the operation holds no PCG object. */
struct FPCGUtilsDynMeshMergeGroup
{
	/** Index of the data on the Groups pin, for messages. */
	int32 DataIndex = 0;
	/** False when the group's data has no mesh ID attribute: it then applies to the only mesh there is. */
	bool bHasMeshID = false;
	int64 MeshID = 0;
	int32 OperationCount = 0;
	/** Vertex IDs in point order. */
	TArray<int32> Vertices;
};

class PCGUTILSDYNMESH_API FPCGUtilsDynMeshMergeByDistanceOperation final
	: public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGDynMeshMergeMode Mode = EPCGDynMeshMergeMode::ByDistance;
	float MergeDistance = 1.0f;
	bool bAveragePosition = true;
	bool bAverageColors = true;
	bool bWarnOnStaleGroups = true;
	FPCGUtilsDynMeshIdentityNames Identity;
	TArray<FPCGUtilsDynMeshMergeGroup> Groups;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};

class PCGUTILSDYNMESH_API FPCGDynMeshMergeByDistanceElement final
	: public FPCGUtilsDynMeshProcessBaseElement
{
};
