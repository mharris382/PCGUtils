// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "GeometryScript/ContainmentFunctions.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshHull.generated.h"

/** Which Geometry Script containment function the node runs. One palette entry per value. */
UENUM()
enum class EPCGUtilsDynMeshHullMode : uint8
{
	/** Geometry Script's Compute Mesh Convex Hull: the smallest convex solid that holds the vertices. */
	ConvexHull UMETA(DisplayName="Convex Hull"),
	/**
	 * Geometry Script's Compute Mesh Swept Hull: the vertices are projected onto the plane of Projection Frame, their
	 * 2D convex hull is found, and that outline is swept along the plane's normal over the extent of the mesh.
	 */
	SweptHull UMETA(DisplayName="Swept Hull"),
	/** Geometry Script's Compute Mesh Convex Decomposition: several convex hulls that together approximate the mesh. */
	ConvexDecomposition UMETA(DisplayName="Convex Decomposition"),
	/** Geometry Script's Compute Mesh Oriented Box: the fitted oriented bounding box, as a box mesh of 8 vertices. */
	OrientedBox UMETA(DisplayName="Oriented Box"),
};

/**
 * Replaces a DynMesh with a hull of itself: Geometry Script's containment library (ContainmentFunctions.h).
 * Convex Hull, Swept Hull, Convex Decomposition and Oriented Box are one node with a Mode; each mode has its own
 * palette entry and shows Geometry Script's own options struct for that function, with the same names.
 *
 * The node runs the engine operators behind those functions (FMeshConvexHull, FMeshProjectionHull,
 * FMeshSimpleShapeApproximation, FMinVolumeBox3d) on the operation's own FDynamicMesh3, so no UDynamicMesh is
 * allocated on a worker thread and inputs run in parallel.
 *
 * Selections. Convex Hull and Oriented Box take a selection in Geometry Script, and mean the same here: the hull or
 * box holds the selected vertices (a triangle or edge selection is converted to vertices first), and Convex Hull's
 * Prefilter Vertices is not used. Swept Hull and Convex Decomposition take no selection in Geometry Script; here they
 * run on the selected triangles alone. A selection that selects nothing leaves the mesh as it is.
 *
 * The data keeps its metadata, tags and materials; the hull's triangles read material ID 0.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh selection selector hull convex swept projection decomposition oriented box bounding fit OBB containment collision proxy blockout Compute Mesh Convex Hull Compute Mesh Swept Hull Compute Mesh Convex Decomposition Compute Mesh Oriented Box"))
class PCGKITCHENDYNMESH_API UPCGDynMeshHullSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** Replaces the triangles (or adds the hull's): the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshHull"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;

	// One class, four palette entries: one per Mode.
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** Which hull to compute. Also the node's title. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshHullMode Mode = EPCGUtilsDynMeshHullMode::ConvexHull;

	/**
	 * Convex Hull: Geometry Script's Convex Hull Options. Prefilter Vertices and Prefilter Grid Resolution thin the
	 * vertices on a grid before the hull is computed (never with a selection, and never below a resolution of 32, as
	 * in Geometry Script). Simplify To Face Count (0 = off) and Geometric Tolerance After Target simplify the hull.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshHullMode::ConvexHull", EditConditionHides))
	FGeometryScriptConvexHullOptions ConvexHullOptions;

	/**
	 * Swept Hull: the plane the vertices are projected onto, in the mesh's own coordinate space. The plane is the
	 * frame's XY plane; the outline is swept along its Z axis. Identity projects straight down the mesh's Z axis.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshHullMode::SweptHull", EditConditionHides))
	FTransform ProjectionFrame = FTransform::Identity;

	/**
	 * Swept Hull: Geometry Script's Swept Hull Options. Min Thickness (below 0 counts as 0) is the least length of the
	 * sweep; Simplify, Min Edge Length and Simplify Tolerance simplify the 2D outline. Prefilter Vertices and Prefilter
	 * Grid Resolution are part of the struct but the engine function does not read them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshHullMode::SweptHull", EditConditionHides))
	FGeometryScriptSweptHullOptions SweptHullOptions;

	/**
	 * Convex Decomposition: Geometry Script's Convex Decomposition Options. Num Hulls must be 1 or more. Simplify To
	 * Face Count simplifies each hull when it is above 4. Can be slow on dense meshes; the engine marks the function
	 * experimental, so its results may change between engine versions.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshHullMode::ConvexDecomposition", EditConditionHides))
	FGeometryScriptConvexDecompositionOptions ConvexDecompositionOptions;

	/**
	 * Oriented Box: Geometry Script's Fit Oriented Box Options. Min Box Dimension (below 0 counts as 0) is the least
	 * size of the box along each of its axes; Fit Method chooses the fast or the precise fit.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshHullMode::OrientedBox", EditConditionHides))
	FGeometryScriptFitOrientedBoxOptions OrientedBoxOptions;

	/**
	 * Off (default): the output mesh is the hull alone, as Geometry Script's Hull Mesh is. On: the hull is added to the
	 * input mesh as a separate island, and the input's triangles and IDs are kept.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bAppendToInput = false;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	/** Convex Hull and Oriented Box read vertices; Swept Hull and Convex Decomposition read triangles. */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/** All the work is in the operation, and it reads nothing but the mesh and its own settings. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGDynMeshHullElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};

/** Computes the hull on the invocation's own mesh; captured from the settings while the node executes. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshHullOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGUtilsDynMeshHullMode Mode = EPCGUtilsDynMeshHullMode::ConvexHull;
	FGeometryScriptConvexHullOptions ConvexHullOptions;
	FTransform ProjectionFrame = FTransform::Identity;
	FGeometryScriptSweptHullOptions SweptHullOptions;
	FGeometryScriptConvexDecompositionOptions ConvexDecompositionOptions;
	FGeometryScriptFitOrientedBoxOptions OrientedBoxOptions;
	bool bAppendToInput = false;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
