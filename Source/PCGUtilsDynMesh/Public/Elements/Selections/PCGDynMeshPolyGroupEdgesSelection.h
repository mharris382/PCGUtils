// Copyright Max Harris

#pragma once

#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"

#include "PCGDynMeshPolyGroupEdgesSelection.generated.h"

/** Which PolyGroup borders Select | PolyGroup Edges keeps. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshPolyGroupEdgeFilter : uint8
{
	AllBorders UMETA(DisplayName="All Borders", ToolTip="Every edge whose two faces are in different PolyGroups (and open boundary edges, if included)."),
	TouchingGroup UMETA(DisplayName="Touching Group", ToolTip="Only borders with Group A on at least one side (and open boundary edges of Group A faces, if included): the outline of Group A."),
	BetweenGroups UMETA(DisplayName="Between Two Groups", ToolTip="Only borders with Group A on one side and Group B on the other. Open boundary edges have one side only, so they are never selected.")
};

/** Native edge predicate: the two faces of the edge are in different PolyGroups of the chosen layer. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGUTILSDYNMESH_API UPCGDynMeshPolyGroupEdgesSelectionFactoryData : public UPCGUtilsDynMeshDomainSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FName GroupLayerName = NAME_None;

	UPROPERTY()
	bool bIncludeOpenBoundary = true;

	UPROPERTY()
	EPCGUtilsDynMeshPolyGroupEdgeFilter Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders;

	UPROPERTY()
	int32 GroupA = 0;

	UPROPERTY()
	int32 GroupB = 1;

protected:
	virtual UE::Geometry::EGeometryElementType GetNativeElementTypeInternal() const override
	{
		return UE::Geometry::EGeometryElementType::Edge;
	}
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateNativeOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Select | PolyGroup Edges: the modelling edges of a mesh, not the diagonals that split each quad into two triangles.
 * An edge is selected when its two faces are in different PolyGroups (Modeling Mode's PolyGroup edges), plus open
 * boundary edges by default. Edge native; vertex and face consumers get the converted result.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh PolyGroup Polygroup Edges Quad Quads Border Borders Diagonal Modeling Outline Region Boundary"))
class PCGUTILSDYNMESH_API UPCGDynMeshPolyGroupEdgesSelectionSettings : public UPCGUtilsDynMeshDomainSelectionSourceSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshPolyGroupEdgesSelectionSettings();
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPolyGroupEdgesSelection"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * Optional. Name of an extended PolyGroup layer (type: int32 per triangle) to read the groups from. None (default)
	 * reads the mesh's default PolyGroups, which the primitives, Extrude, Inset, Bevel, Mirror and Boolean keep up to
	 * date. Set it to a topology node's Result PolyGroup Name, or a Planar Cut / Boolean selection layer name, to get
	 * the border of that region (its values are 1 for the region and 0 elsewhere). A named layer the mesh does not
	 * have is an error naming the layer.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="PolyGroup Layer Name"))
	FName GroupLayerName = NAME_None;

	/** Also select open boundary edges (edges with a face on one side only), such as the rim of a cut-open box. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bIncludeOpenBoundary = true;

	/** All borders (default), only the outline of Group A, or only the border between Group A and Group B. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPolyGroupEdgeFilter Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders;

	/** Group ID used by Touching Group and Between Two Groups. On a result layer, 1 is the region and 0 the rest. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Filter != EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders", EditConditionHides))
	int32 GroupA = 0;

	/** The other group for Between Two Groups. Must differ from Group A. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Filter == EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups", EditConditionHides))
	int32 GroupB = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(FPCGContext* Context, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;
};
