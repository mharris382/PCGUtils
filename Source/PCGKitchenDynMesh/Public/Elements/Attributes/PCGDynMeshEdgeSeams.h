// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "GeometryScript/MeshNormalsFunctions.h"
#include "Selections/GeometrySelection.h"

#include "PCGDynMeshEdgeSeams.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }
class UDynamicMesh;

/** Which overlay's seams the node edits. */
UENUM()
enum class EPCGDynMeshEdgeSeamTarget : uint8
{
	/** The normal overlay: a seam is a hard (sharp) shading edge; no seam means the faces share a smooth normal. */
	SharpEdges UMETA(DisplayName="Sharp Edges"),
	/** One UV channel: a seam is where the UV islands may separate. */
	UVSeams UMETA(DisplayName="UV Seams"),
	/** The normal overlay as a whole (2026-12-18): one of Geometry Script's normals functions, chosen by Normals Mode. */
	Normals
};

/** Normals target: which of Geometry Script's MeshNormalsFunctions the node runs. */
UENUM()
enum class EPCGDynMeshNormalsMode : uint8
{
	/** Recompute Normals: new values for the normals the mesh has, keeping its sharp edges. With a selection, Recompute Normals For Mesh Selection. */
	Recompute,
	/** Flip Normals: reverse the triangles and negate their normals. With a selection, Flip Triangle Selection Normals. */
	Flip,
	/** Auto Repair Normals: make each connected part consistently oriented, then facing outward. Whole mesh only. */
	AutoRepair UMETA(DisplayName="Auto Repair"),
	/** Set Mesh To Per Vertex Normals: one smooth normal per vertex, no sharp edges. Whole mesh only. */
	PerVertex UMETA(DisplayName="Per Vertex"),
	/** Set Mesh To Facet Normals: every triangle flat shaded. Whole mesh only. */
	PerFace UMETA(DisplayName="Per Face"),
	/** Compute Split Normals: sharp edges by opening angle and/or PolyGroup border, then recompute. Whole mesh only. */
	ComputeSplit UMETA(DisplayName="Compute Split"),
	/** Discard Tangents: remove the tangent and bitangent overlays. Whole mesh only. */
	DiscardTangents UMETA(DisplayName="Discard Tangents")
};

/** Whether the node makes seams or removes them. */
UENUM()
enum class EPCGDynMeshEdgeSeamOperation : uint8
{
	/** Split the overlay along the edges (Sharp Edges: hard shading). */
	Set,
	/** Weld the overlay across the edges (Sharp Edges: smooth shading, normals recomputed). */
	Clear
};

/**
 * DynMesh | Set Sharp Edges, Clear Sharp Edges, Set UV Seams, Clear UV Seams: one node, four palette entries. The
 * Normals target (2026-12-18) adds Geometry Script's whole-overlay normals functions as further entries: Recompute
 * Normals, Flip Normals, Auto Repair Normals, Set Per Vertex Normals, Set Per Face Normals, Compute Split Normals and
 * Discard Tangents.
 *
 * Splits or welds the normal overlay (sharp edges) or one UV channel (UV seams) along edges. Built on the engine's own
 * overlay seam editing (FDynamicMeshEditor::CreateSeamsAtEdges / RemoveSeamsAtEdges, the code behind Geometry Script's
 * Set UV Seams Along Selected Edges); normals at the changed edges are recomputed with FMeshNormals.
 *
 * Which edges: an edge selection as it is; a face selection as Blender's Shade Flat / Shade Smooth treat faces (Set: every
 * edge of the faces, Clear: only edges between two selected faces, so the region's border keeps its seams); a vertex
 * selection as the edges whose two ends are both selected; no selection, every edge. The optional Angle Threshold then
 * keeps only edges whose faces meet at less than it (Clear) or at least it (Set).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh sharp edge edges smooth shading hard soft normals normal seam seams split weld uv shade flat auto smooth crease selected compute set along",
		PCGUtilsDoc="PCGUtilsDynMesh/SharpEdgesAndUVSeams.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshEdgeSeamsSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshEdgeSeamsSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** Sharp Edges edits the normal overlay (shading); UV Seams edits one UV channel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshEdgeSeamTarget Target = EPCGDynMeshEdgeSeamTarget::SharpEdges;

	/** Set splits the overlay along the edges; Clear welds it across them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target != EPCGDynMeshEdgeSeamTarget::Normals", EditConditionHides))
	EPCGDynMeshEdgeSeamOperation Operation = EPCGDynMeshEdgeSeamOperation::Set;

	/**
	 * Normals target only: the Geometry Script normals function to run. Recompute and Flip follow a Selection or
	 * Selector; the other modes always process the whole mesh (a Selection or Selector is ignored with a warning).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target == EPCGDynMeshEdgeSeamTarget::Normals", EditConditionHides))
	EPCGDynMeshNormalsMode NormalsMode = EPCGDynMeshNormalsMode::Recompute;

	/** Recompute and Compute Split: Geometry Script's Calculate Normals options (weight each face by its corner angle and/or its area). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target == EPCGDynMeshEdgeSeamTarget::Normals && (NormalsMode == EPCGDynMeshNormalsMode::Recompute || NormalsMode == EPCGDynMeshNormalsMode::ComputeSplit)", EditConditionHides))
	FGeometryScriptCalculateNormalsOptions CalculateOptions;

	/**
	 * Compute Split: Geometry Script's Split Normals options. Split By Opening Angle makes an edge sharp when its faces meet
	 * at more than Opening Angle Deg; Split By Face Group makes the borders of the PolyGroups in Group Layer sharp.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target == EPCGDynMeshEdgeSeamTarget::Normals && NormalsMode == EPCGDynMeshNormalsMode::ComputeSplit", EditConditionHides))
	FGeometryScriptSplitNormalsOptions SplitOptions;

	/** Flip: reverse the winding of the triangles (which side is the front). On by default, as Flip Normals does. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target == EPCGDynMeshEdgeSeamTarget::Normals && NormalsMode == EPCGDynMeshNormalsMode::Flip", EditConditionHides))
	bool bFlipTriangleOrientation = true;

	/** Flip: negate the normals of the triangles. On by default, as Flip Normals does. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target == EPCGDynMeshEdgeSeamTarget::Normals && NormalsMode == EPCGDynMeshNormalsMode::Flip", EditConditionHides))
	bool bFlipNormalDirection = true;

	/** UV Seams only: the UV channel to edit (0 is the first). A channel the mesh does not have is an error naming both. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="UV Channel", ClampMin="0", EditCondition="Target == EPCGDynMeshEdgeSeamTarget::UVSeams", EditConditionHides))
	int32 UVChannel = 0;

	/**
	 * Only edit edges by how sharply their two faces meet (Blender's Auto Smooth angle). Clear welds only edges whose faces
	 * meet at less than Angle Threshold; Set splits only edges whose faces meet at Angle Threshold or more. Open edges (one
	 * face) are never changed. With it on, Clear Sharp Edges and no Selector turns a faceted round wall smooth while its
	 * rims stay sharp. Sharp Edges and UV Seams only: the Normals target does not read it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bUseAngleThreshold = false;

	/** Degrees between the two face normals: 0 flat, 90 a right-angled corner. Must be within 0 to 180. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="180", Units="Degrees", EditCondition="bUseAngleThreshold"))
	double AngleThreshold = 30.0;

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/** Only overlay topology and normal values change: a Builder can be decorated and the triangulation is untouched. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGDynMeshEdgeSeamsElement : public FPCGUtilsDynMeshProcessBaseElement
{
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshEdgeSeamsOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGDynMeshEdgeSeamTarget Target = EPCGDynMeshEdgeSeamTarget::SharpEdges;
	EPCGDynMeshEdgeSeamOperation Operation = EPCGDynMeshEdgeSeamOperation::Set;
	int32 UVChannel = 0;
	bool bUseAngleThreshold = false;
	double AngleThreshold = 30.0;
	EPCGDynMeshNormalsMode NormalsMode = EPCGDynMeshNormalsMode::Recompute;
	FGeometryScriptCalculateNormalsOptions CalculateOptions;
	FGeometryScriptSplitNormalsOptions SplitOptions;
	bool bFlipTriangleOrientation = true;
	bool bFlipNormalDirection = true;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

private:
	/** The Normals target: runs the Geometry Script function NormalsMode names on the working mesh. */
	bool ExecuteNormalsMode(const FPCGUtilsDynMeshProcessInvocation& Invocation, UDynamicMesh* DynamicMesh) const;
};

namespace PCGDynMeshEdgeSeams
{
	/**
	 * The mesh edges the node edits for Selection (null: every edge), before the angle filter. Edge selections as they are;
	 * faces: Set every edge of them, Clear only edges with both faces selected; vertices: edges with both ends selected.
	 */
	PCGKITCHENDYNMESH_API TSet<int32> ResolveEdges(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
		EPCGDynMeshEdgeSeamOperation Operation);

	/** Degrees between the normals of an edge's two faces; negative for an open edge. */
	PCGKITCHENDYNMESH_API double EdgeFaceAngle(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID);
}
