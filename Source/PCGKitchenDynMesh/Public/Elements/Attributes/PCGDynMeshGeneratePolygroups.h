// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "GeometryScript/GeometryScriptTypes.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshGeneratePolygroups.generated.h"

/** Which Geometry Script PolyGroup function the node runs. One palette entry per value. */
UENUM()
enum class EPCGUtilsDynMeshGeneratePolygroupsMode : uint8
{
	/** Compute PolyGroups From Angle Threshold: neighbouring triangles share a group until the surface turns by more than Crease Angle. */
	AngleThreshold UMETA(DisplayName="From Angle Threshold"),
	/** Compute PolyGroups From Polygon Detection: pairs of triangles that form a reasonable quad share a group; the rest get one each. */
	PolygonDetection UMETA(DisplayName="From Polygon Detection"),
	/** Convert UV Islands To PolyGroups: one group per UV island of UV Layer. */
	UVIslands UMETA(DisplayName="From UV Islands"),
	/** Convert Connected Islands To PolyGroups (ConvertComponentsToPolygroups): one group per connected part of the mesh. */
	ConnectedIslands UMETA(DisplayName="From Connected Islands"),
	/** Copy PolyGroups Layer: copies every triangle's group from From Group Layer to Group Layer. */
	CopyLayer UMETA(DisplayName="Copy Layer"),
};

/**
 * Generates PolyGroups on a DynMesh: Geometry Script's PolyGroup generation functions (MeshPolygroupFunctions.h) as
 * one node with a Mode, one palette entry per mode. DynMesh | Set PolyGroup and DynMesh | Clear PolyGroups are the
 * other two PolyGroup processes; Group Layer is the same setting on all three.
 *
 * Unlike the Geometry Script functions, which do nothing when the target layer is missing, the node creates the
 * layer it writes (the default layer is enabled, extended layers are added up to the index), as DynMesh | Set
 * PolyGroup does. That is what Enable PolyGroups and Set Num Extended PolyGroup Layers are for in Geometry Script.
 *
 * Selections. The Geometry Script functions take no selection. With a DynMesh Selection or Selector the node works
 * on the selected triangles alone (any selection is converted to triangles): they are grouped as if they were the
 * whole mesh, so a group never crosses out of the selection, and each new group gets an ID above every ID already in
 * the layer, so it never joins a group of the unselected triangles, which keep theirs. Copy Layer copies only the
 * selected triangles. A selection that selects nothing changes nothing.
 *
 * Without a selection the groups are numbered from 1, as Geometry Script numbers them.
 * Only the PolyGroup attribute changes; the triangulation is untouched.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh mesh selection selector polygroup polygroups poly group groups generate compute convert create layer Compute PolyGroups From Angle Threshold Compute PolyGroups From Polygon Detection Convert UV Islands To PolyGroups Convert Components To PolyGroups Convert Connected Islands To PolyGroups Copy PolyGroups Layer Enable PolyGroups Set Num Extended PolyGroup Layers"))
class PCGKITCHENDYNMESH_API UPCGDynMeshGeneratePolygroupsSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshGeneratePolygroups"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;

	// One class, five palette entries: one per Mode.
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** How the groups are made. Also the node's title. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshGeneratePolygroupsMode Mode = EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold;

	/**
	 * Which PolyGroup layer to write (in Copy Layer mode, the layer copied to: Geometry Script's To Group Layer). The
	 * default layer is enabled if the mesh has none; an extended layer at the given index is created if the mesh does
	 * not already have it. Extended Layer Index must be 0 or more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptGroupLayer GroupLayer;

	/**
	 * Copy Layer: the layer copied from. It must exist on every input and must not be the same layer as Group Layer;
	 * an input that breaks either rule is an error and is skipped.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::CopyLayer", EditConditionHides))
	FGeometryScriptGroupLayer FromGroupLayer;

	/** From Angle Threshold: two neighbouring triangles share a group when their faces differ by no more than this many degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, Units="deg", EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold", EditConditionHides))
	float CreaseAngle = 15.0f;

	/** From Angle Threshold: a group of fewer triangles than this is merged into a neighbouring group. 1 or less keeps every group. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold", EditConditionHides))
	int32 MinGroupSize = 2;

	/** From Polygon Detection: never pair two triangles across a seam of the first UV layer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection", EditConditionHides))
	bool bRespectUVSeams = true;

	/** From Polygon Detection: never pair two triangles across a hard normal edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection", EditConditionHides))
	bool bRespectHardNormals = false;

	/** From Polygon Detection: how much a pairing is preferred when it lines up with the quads next to it. As in Geometry Script. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection", EditConditionHides))
	double QuadAdjacencyWeight = 1.0;

	/** From Polygon Detection: the upper limit on the quad quality score of one pairing. As in Geometry Script. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection", EditConditionHides))
	double QuadMetricClamp = 1.0;

	/** From Polygon Detection: how many rounds of pairing are tried. As in Geometry Script. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="1", EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::PolygonDetection", EditConditionHides))
	int32 MaxSearchRounds = 1;

	/** From UV Islands: the UV layer whose islands become groups. It must exist on every input; an input without it is an error and is skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", DisplayName="UV Layer", EditCondition="Mode == EPCGUtilsDynMeshGeneratePolygroupsMode::UVIslands", EditConditionHides))
	int32 UVLayer = 0;

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/** Only the PolyGroup attribute changes, so a Builder can be decorated and its active selection survives. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGDynMeshGeneratePolygroupsElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshGeneratePolygroupsOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGUtilsDynMeshGeneratePolygroupsMode Mode = EPCGUtilsDynMeshGeneratePolygroupsMode::AngleThreshold;
	FGeometryScriptGroupLayer GroupLayer;
	FGeometryScriptGroupLayer FromGroupLayer;
	float CreaseAngle = 15.0f;
	int32 MinGroupSize = 2;
	bool bRespectUVSeams = true;
	bool bRespectHardNormals = false;
	double QuadAdjacencyWeight = 1.0;
	double QuadMetricClamp = 1.0;
	int32 MaxSearchRounds = 1;
	int32 UVLayer = 0;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
