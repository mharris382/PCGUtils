// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Selectors/PCGUtilsFromPointsPointSelector.h"

#include "PCGSelectorFromPoints.generated.h"

namespace PCGSelectorFromPointsPins
{
	inline const FName PointsLabel = TEXT("Points");
}

/**
 * Selector | From Points: turns points back into a selection of the elements they stand for, in any domain. Each point
 * selects one element: a mesh vertex, edge or triangle, a GC bone, or a voxel cell.
 *
 * The usual chain: convert a mesh, collection or voxel set to points (DynMesh | To Points, GC | Bones To Points, or the
 * voxel set itself), filter the points with any PCG or PCGEx node, and wire what is left here. Automatic finds the
 * elements by the ID attribute those nodes wrote, and falls back to position when the points carry none.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select From Points Point IDs Vertex Triangle Bone Cell Index ID Nearest Closest Filter Mask DynMesh GC Voxel convert array to mesh selection"))
class PCGKITCHENSELECTORS_API UPCGSelectorFromPointsSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	/** By Domain: the family the node's title and palette category belong to follow what it puts out. */
	virtual EPCGSettingsType GetType() const override;
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/**
	 * How the elements are found. Automatic (default), per point data: the ID attribute of the element type asked
	 * for; failing that another ID attribute the points carry, converted (triangle IDs when vertices are asked for,
	 * and so on); failing that position. By ID: an ID attribute only, an error without one. By Position: never reads
	 * ID attributes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsSelectorFromPointsMatch FindBy = EPCGUtilsSelectorFromPointsMatch::Automatic;

	/**
	 * By position, for mesh elements and GC bones: each point selects the one element nearest to it, and a point
	 * further than this from every element selects nothing. 0 (default): no limit. Voxel cells ignore it: a cell is
	 * selected when a point lies in it, or when its centre lies inside a point's bounds.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", Units="cm", EditCondition="FindBy != EPCGUtilsSelectorFromPointsMatch::ByID", EditConditionHides))
	double MaxDistance = 0.0;

	/** Optional. Integer point attribute holding mesh vertex IDs, as DynMesh | To Points writes it. Read when vertices are asked for, or converted for edges and triangles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|ID Attributes", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="FindBy != EPCGUtilsSelectorFromPointsMatch::ByPosition", EditConditionHides))
	FName VertexIDAttribute = TEXT("VertexIndex");

	/** Optional. Integer point attribute holding mesh triangle IDs, as DynMesh | To Points writes it in triangle mode. Read when triangles are asked for, or converted for vertices and edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|ID Attributes", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="FindBy != EPCGUtilsSelectorFromPointsMatch::ByPosition", EditConditionHides))
	FName TriangleIDAttribute = TEXT("TriangleId");

	/** Optional. Integer point attribute holding GC bone indices, as GC | Bones To Points writes it. Read when bones are asked for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|ID Attributes", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="FindBy != EPCGUtilsSelectorFromPointsMatch::ByPosition", EditConditionHides))
	FName BoneIDAttribute = TEXT("GC_BoneIndex");

	/**
	 * Optional. Integer64 point attribute (or @Data attribute) naming the mesh each point was made from, as DynMesh |
	 * To Points writes it. Point data that carries it gives each mesh only the points made from that mesh, in every
	 * Find By mode. None turns this off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|ID Attributes", AdvancedDisplay, meta=(PCG_Overridable))
	FName MeshIDAttribute = TEXT("DynMeshID");

	/**
	 * Optional. Integer64 point attribute (or @Data attribute) naming the GC each point was made from, as GC | Bones
	 * To Points writes it. Point data that carries it gives each GC only the points made from that GC, in every Find By
	 * mode; points made from an earlier revision whose bones have since changed are skipped. None turns this off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|ID Attributes", AdvancedDisplay, meta=(PCG_Overridable))
	FName CollectionIDAttribute = TEXT("GC_DataId");

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};

/**
 * The domain entries of Selector | From Points. Each is the same node with Domain already set, listed in the palette
 * under that domain's own family and found by that family's searches. They add no behaviour: the title and category
 * follow Domain, so changing Domain on any of them gives the same node as the others.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh Select Selection Vertex Vertices From Points Point IDs Vertex IDs Index Nearest Closest"))
class PCGKITCHENSELECTORS_API UPCGSelectVerticesFromPointsSettings : public UPCGSelectorFromPointsSettings
{
	GENERATED_BODY()
public:
	UPCGSelectVerticesFromPointsSettings() { SelectorDomain = EPCGUtilsSelectorDomain::MeshVertices; }
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh Select Selection Triangle Triangles Face Faces From Points Point IDs Triangle IDs Index Nearest Closest"))
class PCGKITCHENSELECTORS_API UPCGSelectTrianglesFromPointsSettings : public UPCGSelectorFromPointsSettings
{
	GENERATED_BODY()
public:
	UPCGSelectTrianglesFromPointsSettings() { SelectorDomain = EPCGUtilsSelectorDomain::MeshTriangles; }
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh Select Selection Edge Edges From Points Point IDs Vertex IDs Index Nearest Closest"))
class PCGKITCHENSELECTORS_API UPCGSelectEdgesFromPointsSettings : public UPCGSelectorFromPointsSettings
{
	GENERATED_BODY()
public:
	UPCGSelectEdgesFromPointsSettings() { SelectorDomain = EPCGUtilsSelectorDomain::MeshEdges; }
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Select Selection Bone Bones Piece Pieces Bone Indices From Points Nearest Closest"))
class PCGKITCHENSELECTORS_API UPCGGCSelectFromPointsSettings : public UPCGSelectorFromPointsSettings
{
	GENERATED_BODY()
public:
	UPCGGCSelectFromPointsSettings() { SelectorDomain = EPCGUtilsSelectorDomain::GCBones; }
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="Voxel Cell Cells Selector Select From Points Filter Mask Chunk"))
class PCGKITCHENSELECTORS_API UPCGVoxelSelectFromPointsSettings : public UPCGSelectorFromPointsSettings
{
	GENERATED_BODY()
public:
	UPCGVoxelSelectFromPointsSettings() { SelectorDomain = EPCGUtilsSelectorDomain::Voxels; }
};
