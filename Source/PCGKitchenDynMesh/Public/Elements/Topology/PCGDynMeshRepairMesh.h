// Copyright Max Harris
#pragma once
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Geometry/PCGUtilsDynMeshRepair.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "GeometryScript/MeshRepairFunctions.h"
#include "PCGDynMeshRepairMesh.generated.h"

/**
 * Repair Mesh's cleanup steps (2026-12-18): Geometry Script's MeshRepairFunctions, each one a switch with that
 * function's options. All off by default. The steps that are on run after the patch repair, in the order declared
 * here, and always on the whole mesh. Tolerances, areas and volumes are mesh-local (centimetres for a normal mesh).
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshCleanupSteps
{
	GENERATED_BODY()

	/** Snap Mesh Open Boundaries: move vertices on open edges onto the nearest other open boundary within the tolerance. Adds no vertices. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bSnapOpenBoundaries = false;
	/** Tolerance (snap distance), Snap To Edges (off: only vertex to vertex) and Max Iterations. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bSnapOpenBoundaries", EditConditionHides))
	FGeometryScriptSnapBoundariesOptions SnapOptions;

	/** Resolve Mesh T-Junctions: where an open edge's vertex lies on another open edge, split that edge there and weld. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, DisplayName="Resolve T-Junctions"))
	bool bResolveTJunctions = false;
	/** Tolerance: how close a vertex must be to the edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, DisplayName="T-Junction Options", EditCondition="bResolveTJunctions", EditConditionHides))
	FGeometryScriptResolveTJunctionOptions TJunctionOptions;

	/** Weld Mesh Edges: merge coincident open boundary edges, closing cracks between parts that only touch. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bWeldEdges = false;
	/** Tolerance (both ends and the midpoint of two edges must be this close) and Only Unique Pairs (skip edges with more than one match). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bWeldEdges", EditConditionHides))
	FGeometryScriptWeldEdgesOptions WeldOptions;

	/** Split Mesh Bowties: duplicate a vertex that joins two fans of triangles that share nothing else. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bSplitBowties = false;
	/** Split bowtie vertices of the mesh itself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bSplitBowties", EditConditionHides))
	bool bMeshBowties = true;
	/** Split bowties in the UV, normal and color overlays. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bSplitBowties", EditConditionHides))
	bool bAttributeBowties = true;

	/**
	 * Repair Mesh Degenerate Geometry: collapse or delete triangles below Min Triangle Area or with an edge below Min Edge
	 * Length, over the whole mesh. Unlike the Degenerate Triangles check above it may move or remove boundary vertices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bRepairDegenerateGeometry = false;
	/** Mode (Delete Only, Repair Or Delete, Repair Or Skip), Min Triangle Area, Min Edge Length, Compact On Completion. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bRepairDegenerateGeometry", EditConditionHides))
	FGeometryScriptDegenerateTriangleOptions DegenerateOptions;

	/** Remove Small Components: delete connected islands below a volume, area or triangle count. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bRemoveSmallComponents = false;
	/** An island is removed when its volume is below Min Volume, or its area below Min Area, or it has fewer than Min Triangle Count triangles.
	 * Volume is signed: an open surface or an inside-out part can have a volume of 0 or less and is removed too, whatever its size, unless Min Volume is far below 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bRemoveSmallComponents", EditConditionHides))
	FGeometryScriptRemoveSmallComponentOptions SmallComponentOptions;

	/** Remove Hidden Triangles: delete triangles that can't be seen from outside the mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bRemoveHiddenTriangles = false;
	/** Method (Fast Winding Number or Raycast Occlusion Test), sampling, Shrink Selection, Winding Iso Value, Normal Offset, Compact Result. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, EditCondition="bRemoveHiddenTriangles", EditConditionHides))
	FGeometryScriptRemoveHiddenTrianglesOptions HiddenTriangleOptions;

	/** Remove Unused Vertices: delete vertices no triangle uses. Vertex IDs do not change. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bRemoveUnusedVertices = false;

	/** Compact Mesh: renumber vertices and triangles so the IDs have no gaps. Runs last; the Unresolved selection follows the new IDs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable))
	bool bCompactMesh = false;

	bool AnyEnabled() const
	{
		return bSnapOpenBoundaries || bResolveTJunctions || bWeldEdges || bSplitBowties || bRepairDegenerateGeometry
			|| bRemoveSmallComponents || bRemoveHiddenTriangles || bRemoveUnusedVertices || bCompactMesh;
	}
};

/** Local repair of invalid geometry; never commits a patch that creates a new boundary or intersection. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh Repair Mesh Clean Intersections Coplanar Overlap Degenerate Sliver Planar geometry"))
class PCGKITCHENDYNMESH_API UPCGDynMeshRepairMeshSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshRepairMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Checks", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshIssueChecks Checks;
	/** Maximum mesh-local distance from the patch plane, including interior vertices. @Data requires a number. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDoubleAbs PlanarityTolerance = FPCGUtilsInputShorthandDoubleAbs(0.1, TEXT("RepairPlanarityTolerance"));
	/** Try this many neighbouring rings to find a simple patch boundary. Never expands beyond the input selection. @Data requires an integer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandInteger32Abs MaximumExpansionRings = FPCGUtilsInputShorthandInteger32Abs(2, TEXT("RepairExpansionRings"));
	/** Maximum faces replaced by one repair. @Data requires a positive integer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandInteger32Abs MaximumPatchTriangles = FPCGUtilsInputShorthandInteger32Abs(256, TEXT("RepairMaximumPatchTriangles"));
	/** Refuse patches with internal UV, normal, tangent or color seams. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Preserve", meta=(PCG_Overridable))
	bool bPreserveAttributeSeams = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Preserve", meta=(PCG_Overridable))
	bool bPreserveMaterials = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Preserve", meta=(PCG_Overridable))
	bool bPreservePolygroups = true;
	/** Optional removal of redundant planar topology, using the existing planar dissolve algorithm. Can affect the whole input selection; off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Planar Cleanup", meta=(PCG_Overridable))
	bool bPlanarCleanup = false;
	/** Maximum angle in degrees for planar dissolve. @Data requires a number in [0,180]. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Planar Cleanup", meta=(PCG_Overridable, EditCondition="bPlanarCleanup", EditConditionHides))
	FPCGUtilsInputShorthandDoubleAbs PlanarAngle = FPCGUtilsInputShorthandDoubleAbs(0.1, TEXT("RepairPlanarAngle"));
	/**
	 * Geometry Script's mesh repair functions as optional steps, all off by default: Snap Open Boundaries, Resolve
	 * T-Junctions, Weld Edges, Split Bowties, Repair Degenerate Geometry, Remove Small Components, Remove Hidden Triangles,
	 * Remove Unused Vertices, Compact Mesh. They run after the patch repair, in that order, on the whole mesh: a Selection
	 * or Selector limits the patch repair only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cleanup", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshCleanupSteps Cleanup;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;
	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& Type) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext*) const override;
protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshRepairMeshOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	FPCGUtilsDynMeshIssueChecks Checks;
	FPCGUtilsInputShorthandDoubleAbs PlanarityTolerance, PlanarAngle;
	FPCGUtilsInputShorthandInteger32Abs MaximumExpansionRings, MaximumPatchTriangles;
	bool bPreserveAttributeSeams = true, bPreserveMaterials = true, bPreservePolygroups = true, bPlanarCleanup = false;
	FPCGUtilsDynMeshCleanupSteps Cleanup;
	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& Outcome) const override;
};
