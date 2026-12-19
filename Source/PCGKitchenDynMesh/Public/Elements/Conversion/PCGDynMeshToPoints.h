#pragma once

#include "CoreMinimal.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGSettings.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGDynMeshToPoints.generated.h"

namespace PCGDynMeshToPointsConstants
{
	const FName InDynamicMeshLabel = TEXT("In Dynamic Mesh");
}

/** One UV channel DynMesh | To Points writes as a point attribute. */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESH_API FPCGDynMeshToPointsUVChannel
{
	GENERATED_BODY()

	/** The mesh UV channel to read, from 0. A channel the mesh does not have is reported and skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UV", meta=(ClampMin="0"))
	int32 Channel = 0;

	/**
	 * Point attribute, Vector2, that receives the UV. Optional: None skips this entry. A vertex on a UV seam takes
	 * the UV of its lowest-ID triangle; a triangle takes the average of its three corners.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UV")
	FName AttributeName = TEXT("UV0");
};

/** Which mesh element DynMesh | To Points makes a point for. */
UENUM()
enum class EPCGDynMeshToPointsMode : uint8
{
	/** One point per vertex, in vertex ID order. */
	Vertices,
	/** One point per triangle, at its centroid, in triangle ID order. */
	Triangles
};

UCLASS(BlueprintType, ClassGroup = (Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh to points vertices triangles faces centroid convert Builder material ids vertex normals positions uvs colors get of all per"))
class PCGKITCHENDYNMESH_API UPCGDynMeshToPointsSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title;	}
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("DynMesh|Point")); }
	virtual FText GetDefaultNodeTitle() const override
	{
		return NSLOCTEXT("PCGUtils", "DynMeshToPoints_Title", "DynMesh | To Points");
	}
	virtual FText GetNodeTooltipText() const override
	{
		return NSLOCTEXT("PCGUtils", "DynMeshToPoints_Tooltip",
			"Converts a Dynamic Mesh to PCG points. Vertices mode makes one point per vertex in vertex ID order, with the vertex's position and color. "
			"Triangles mode makes one point per triangle in triangle ID order, at the centroid, facing the triangle's normal, with the average color of its corners; "
			"its Triangle ID attribute is what Select | From Triangle IDs reads. Point Z follows the normal; point X follows the tangent when available, otherwise rotation is derived from the normal alone. "
			"A Builder input is realised as authored in Builder Space first, so its points are exactly those of Copy Builders (No Seeds, same Space) followed by this node.");
	}
	/** The mesh is in the target actor's space; the points it emits are world space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	/** Vertices (default) makes one point per vertex. Triangles makes one point per triangle, at its centroid and facing its normal. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	EPCGDynMeshToPointsMode Mode = EPCGDynMeshToPointsMode::Vertices;

	/**
	 * Builder inputs only: where the Builder's origin sits when it is realised for these points, as Copy Builders' No
	 * Seeds Space. Actor Local puts it at the PCG actor; World at the world origin. Convert To Local Space then applies
	 * exactly as on a realised mesh. The points equal Copy Builders (No Seeds, this Space) followed by this node, except
	 * the mesh ID attribute, which names the intermediate mesh each time it is realised.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Builders", meta = (PCG_Overridable))
	EPCGUtilsDynMeshBuilderSpace BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/** Vertices mode. Add the source dynamic-mesh vertex ID to every generated point. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable,
		EditCondition = "Mode == EPCGDynMeshToPointsMode::Vertices", EditConditionHides))
	bool bOutputVertexIndex = true;

	/** Attribute (int32) that receives the source dynamic-mesh vertex ID. Optional; written only in Vertices mode with Output Vertex Index on. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable,
		EditCondition = "Mode == EPCGDynMeshToPointsMode::Vertices && bOutputVertexIndex", EditConditionHides))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/** Triangles mode. Add the source dynamic-mesh triangle ID to every generated point. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable,
		EditCondition = "Mode == EPCGDynMeshToPointsMode::Triangles", EditConditionHides))
	bool bOutputTriangleId = false;

	/**
	 * Attribute (int32) that receives the source dynamic-mesh triangle ID. Optional; written only in Triangles mode
	 * with Output Triangle Id on. The default matches the attribute Select | From Triangle IDs reads.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable,
		EditCondition = "Mode == EPCGDynMeshToPointsMode::Triangles && bOutputTriangleId", EditConditionHides))
	FName TriangleIdAttribute = TEXT("TriangleId");

	/**
	 * Copy the mesh's @Data attributes onto the points' @Data, so what upstream nodes recorded about the mesh
	 * (DynMesh | Properties results, your own attributes) travels with the points.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bCopyDataAttributes = true;

	/** Tag the points of a closed mesh (triangles, and no boundary edge) with Tag Is Closed. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Output", meta = (ScriptName="EnableTagIsClosed", PCG_Overridable))
	bool bTagIsClosed = false;

	/** The tag the points of a closed mesh get. Removed from the points of an open one. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Output", meta = (PCG_Overridable, EditCondition = "bTagIsClosed", EditConditionHides))
	FString TagIsClosed = TEXT("IsClosed");

	/** Tag the points of an open mesh (at least one boundary edge, or no triangles) with Tag Is Open. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Output", meta = (ScriptName="EnableTagIsOpen", PCG_Overridable))
	bool bTagIsOpen = false;

	/** The tag the points of an open mesh get. Removed from the points of a closed one. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Output", meta = (PCG_Overridable, EditCondition = "bTagIsOpen", EditConditionHides))
	FString TagIsOpen = TEXT("IsOpen");

	/** Write whether each point's vertex is on an open boundary (Triangles mode: whether the triangle has a boundary edge). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable))
	bool bWriteIsBoundary = false;

	/** Point attribute, bool, optional: true on an open boundary. Written only with Write Is Boundary on. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteIsBoundary", EditConditionHides))
	FName IsBoundaryAttribute = TEXT("IsBoundary");

	/** Off: the boundary attribute is only created for an open mesh, so a closed mesh's points do not carry an all-false attribute. On: always created. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteIsBoundary", EditConditionHides))
	bool bAlwaysWriteIsBoundary = false;

	/** Write each point's material. A vertex takes the material of its lowest-ID triangle. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable))
	bool bWriteMaterialAttribute = false;

	/** Write the material ID (the index into the mesh's material list). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteMaterialAttribute", EditConditionHides))
	bool bWriteMaterialID = false;

	/** Point attribute, int32, optional: the material ID. -1 for a vertex with no triangle. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteMaterialAttribute && bWriteMaterialID", EditConditionHides))
	FName MaterialIDAttribute = TEXT("MaterialID");

	/** Write the material itself: the entry of the mesh's material list the ID points at. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteMaterialAttribute", EditConditionHides))
	bool bWriteMaterialAssignments = false;

	/** Point attribute, soft object path, optional: the material. Empty when the ID has no entry in the mesh's material list. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable, EditCondition = "bWriteMaterialAttribute && bWriteMaterialAssignments", EditConditionHides))
	FName MaterialAssignmentAttribute = TEXT("Material");

	/** Write the UV channels listed in UV Channel Attributes as point attributes. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (PCG_Overridable))
	bool bWriteUVChannelAttributes = false;

	/** One entry per UV channel to write: the channel and the Vector2 point attribute it goes to. Not overridable (an array of structs). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Element Properties", meta = (EditCondition = "bWriteUVChannelAttributes", EditConditionHides, TitleProperty = "AttributeName"))
	TArray<FPCGDynMeshToPointsUVChannel> UVChannelAttributes = {FPCGDynMeshToPointsUVChannel()};

	/**
	 * Write the mesh's ID and operation count (see Identity) onto the points' @Data. On by default: it is how a later
	 * node (the Groups pin of DynMesh | Merge at First / Last / Center) knows which mesh these points were read from.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Advanced", meta = (PCG_Overridable))
	bool bWriteMeshID = true;

	/** The two @Data attributes the mesh identity is kept in. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Advanced", AdvancedDisplay, meta = (PCG_Overridable, ShowOnlyInnerProperties, EditCondition = "bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bOutputToWorldSpace = true;

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

struct FPCGDynMeshToPointsContext : public FPCGContext {};

class FPCGDynMeshToPointsElement : public IPCGDynamicMeshBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual FPCGContext* CreateContext() override;
	virtual bool PrepareDataInternal(FPCGContext* InContext) const override { return true; }
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
