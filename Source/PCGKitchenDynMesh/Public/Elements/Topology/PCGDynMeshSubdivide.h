// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"

#include "PCGDynMeshSubdivide.generated.h"

/** How DynMesh | Subdivide splits faces. */
UENUM()
enum class EPCGUtilsDynMeshSubdivideMethod : uint8
{
	/**
	 * Splits every triangle into (Level + 1)^2 flat triangles (Level new vertices on each edge). Shape is unchanged.
	 * Geometry Script's Apply Uniform Tessellation. Runs in cooked games.
	 */
	Uniform,
	/**
	 * Uniform splitting, then curved (Point-Normal) triangles move the new vertices onto a smooth surface through the
	 * old ones. Geometry Script's Apply PN Tessellation. Runs in cooked games.
	 */
	PN UMETA(DisplayName="PN Triangles"),
	/**
	 * Splits only the selected triangles (Level new vertices on each edge, concentric rings inside: 6 triangles each at
	 * level 1, 13 at level 2) and fans the
	 * neighbouring triangles to meet the split edges, so no crack appears. Geometry Script's Apply Selective
	 * Tessellation. Runs in cooked games.
	 */
	Selective,
	/**
	 * Smooth subdivision of the PolyGroup cage (each PolyGroup is one polygon, usually a quad), through OpenSubdiv:
	 * every pass splits each polygon into quads and smooths. Modeling Mode's SubD tool. Editor only.
	 */
	CatmullClark UMETA(DisplayName="Catmull-Clark"),
	/** Smooth subdivision of the triangles themselves, through OpenSubdiv: every pass splits each triangle in four. Editor only. */
	Loop
};

/** What happens at open boundary corners (a vertex with one face) in Catmull-Clark and Loop. */
UENUM()
enum class EPCGUtilsDynMeshSubdivideBoundary : uint8
{
	/** Corners stay where they are (the boundary curve passes through them). Modeling Mode's default. */
	SharpCorners UMETA(DisplayName="Sharp Corners"),
	/** Corners are smoothed with the rest of the boundary, so a square patch gets rounded corners. */
	SmoothCorners UMETA(DisplayName="Smooth Corners")
};

/** How Catmull-Clark and Loop give the result its normals. */
UENUM()
enum class EPCGUtilsDynMeshSubdivideNormals : uint8
{
	/** The input normals are interpolated over the new faces (keeps hard edges as seams). Geometry Script's choice. */
	Interpolated,
	/** Normals are recomputed from the new surface. */
	Generated
};

/**
 * Subdivides a DynMesh: Uniform, PN Triangles, Selective, Catmull-Clark or Loop.
 *
 * Selections: Selective splits exactly the selected triangles and fans their neighbours, so a partial selection never
 * cracks. The other methods split every edge of the faces they touch, so they apply to the whole mesh, or to a
 * selection made of whole parts (islands: no selected face shares an edge with an unselected one). A selection that
 * cuts through a surface is subdivided with Selective instead, with a warning naming the shared-edge count, never a
 * silent crack (2026-12-10; it was an error before). The subdivided faces are the result (Result pin, off by default).
 *
 * Catmull-Clark and Loop use OpenSubdiv through the editor-only ModelingComponentsEditorOnly module, so they run in
 * the editor only; in a cooked game they stop the node with one error. Uniform, PN Triangles and Selective run
 * everywhere and decorate Builders.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh subdivide subdivision tessellate tessellation smooth catmull clark loop pn triangles opensubdiv subd selective uniform split densify polygroup apply",
		PCGUtilsDoc="PCGUtilsDynMesh/Subdivide.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshSubdivideSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshSubdivideSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSubdivide"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/** Uniform (default), PN Triangles, Selective, Catmull-Clark or Loop. Catmull-Clark and Loop run in the editor only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSubdivideMethod Method = EPCGUtilsDynMeshSubdivideMethod::Uniform;

	/**
	 * How much to subdivide; at least 1. Uniform and PN Triangles: new vertices on each edge, so one triangle becomes
	 * (Level + 1)^2. Selective: new vertices on each edge, filled with concentric rings (a selected triangle becomes 6 at
	 * level 1, 13 at level 2). Catmull-Clark and Loop: passes, each splitting every face in four, at most 6 (Geometry
	 * Script's limit: memory grows 4x per pass).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1", UIMin="1", UIMax="6"))
	int32 Level = 1;

	/** PN Triangles: recompute normals from the curved surface (Geometry Script's PN option). Off keeps interpolated normals. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::PN", EditConditionHides))
	bool bRecomputeNormals = true;

	/**
	 * Catmull-Clark: the PolyGroup layer whose groups are the polygons of the cage (optional, a name of an extended
	 * PolyGroup layer, int32 per face). None (default) uses the default PolyGroups. A name that is not on the mesh is an
	 * error naming the layers it has. Each group must be one polygon: a single boundary loop with at least three corners.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="PolyGroup Layer", EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::CatmullClark", EditConditionHides))
	FName PolyGroupLayer = NAME_None;

	/**
	 * Catmull-Clark: smooth the result (on, default). Off splits the cage the same way but keeps every new vertex on the
	 * old polygons (OpenSubdiv's Bilinear scheme), for a quad-dense copy of a hard-surface shape.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::CatmullClark", EditConditionHides))
	bool bSmooth = true;

	/** Catmull-Clark and Loop: whether open boundary corners stay put (Sharp, default) or are smoothed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::CatmullClark || Method==EPCGUtilsDynMeshSubdivideMethod::Loop", EditConditionHides))
	EPCGUtilsDynMeshSubdivideBoundary Boundary = EPCGUtilsDynMeshSubdivideBoundary::SharpCorners;

	/** Catmull-Clark and Loop: interpolate the input normals (default) or recompute them from the result. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::CatmullClark || Method==EPCGUtilsDynMeshSubdivideMethod::Loop", EditConditionHides))
	EPCGUtilsDynMeshSubdivideNormals Normals = EPCGUtilsDynMeshSubdivideNormals::Interpolated;

	/**
	 * Catmull-Clark and Loop: give every output polygon its own default PolyGroup (Modeling Mode's New PolyGroups). Off
	 * (default) keeps each face in the group of the face it came from.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="New PolyGroups", EditCondition="Method==EPCGUtilsDynMeshSubdivideMethod::CatmullClark || Method==EPCGUtilsDynMeshSubdivideMethod::Loop", EditConditionHides))
	bool bNewPolyGroups = false;

	/** Faces: the selection says which triangles are subdivided. */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Face;
		return true;
	}

	/** True for the methods that need OpenSubdiv (Catmull-Clark, Loop). */
	bool UsesOpenSubdiv() const;

	/** True when this build can run Method (always, except Catmull-Clark and Loop outside the editor). */
	static bool IsMethodAvailable(EPCGUtilsDynMeshSubdivideMethod InMethod);

	/** Each island of the mesh is subdivided on its own, several at once; islands with nothing selected are skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshOptimizationSettings Optimizations = FPCGUtilsDynMeshOptimizationSettings::WithoutLimit();

	virtual const FPCGUtilsDynMeshOptimizationSettings* GetOptimizationSettings() const override { return &Optimizations; }

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* Context) const override;
};

namespace PCGUtilsDynMeshSubdivide
{
	struct FOptions
	{
		EPCGUtilsDynMeshSubdivideMethod Method = EPCGUtilsDynMeshSubdivideMethod::Uniform;
		int32 Level = 1;
		bool bRecomputeNormals = true;
		FName PolyGroupLayer = NAME_None;
		bool bSmooth = true;
		EPCGUtilsDynMeshSubdivideBoundary Boundary = EPCGUtilsDynMeshSubdivideBoundary::SharpCorners;
		EPCGUtilsDynMeshSubdivideNormals Normals = EPCGUtilsDynMeshSubdivideNormals::Interpolated;
		bool bNewPolyGroups = false;
	};

	/**
	 * Edges a partial selection shares with unselected faces when Options.Method is not Selective: more than 0 means Apply
	 * subdivides the selection with Selective instead, and the caller should warn (DescribeSelectiveFallback). 0 for the
	 * whole mesh, Selective, or a selection of whole parts.
	 */
	PCGKITCHENDYNMESH_API int32 CountSelectiveFallbackEdges(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles,
		const FOptions& Options);

	/** The warning for a Selective fallback: the method asked for, the shared-edge count, and how to avoid it. */
	PCGKITCHENDYNMESH_API FText DescribeSelectiveFallback(const FOptions& Options, int32 CrossingEdges);

	/**
	 * Checks that Options can run on Mesh with the given face selection (null = whole mesh), without changing it. False,
	 * with the exact reason in OutError, when: the Catmull-Clark PolyGroup layer is missing, or the mesh has no default
	 * PolyGroups; a group is not one polygon. A selection that cuts through a surface passes (Apply falls back to
	 * Selective; see CountSelectiveFallbackEdges).
	 */
	PCGKITCHENDYNMESH_API bool Validate(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles,
		const FOptions& Options, FText& OutError);

	/**
	 * Subdivides Mesh in place: all of it (SelectedTriangles null), or the selected triangles (Selective: exactly those,
	 * fanning the neighbours; others: the selected islands, re-appended, or Selective when the selection cuts through a
	 * surface). OutResultTriangles are the subdivided faces.
	 * Extended PolyGroup and weight layer names survive (OpenSubdiv's output drops them; they are put back by index).
	 * Call Validate first; false here means the engine operator itself failed (OutError says which).
	 */
	PCGKITCHENDYNMESH_API bool Apply(UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles,
		const FOptions& Options, TArray<int32>& OutResultTriangles, FText& OutError);
}
