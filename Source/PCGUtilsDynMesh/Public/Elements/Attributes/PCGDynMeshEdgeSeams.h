// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Selections/GeometrySelection.h"

#include "PCGDynMeshEdgeSeams.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }

/** Which overlay's seams the node edits. */
UENUM(BlueprintType)
enum class EPCGDynMeshEdgeSeamTarget : uint8
{
	/** The normal overlay: a seam is a hard (sharp) shading edge; no seam means the faces share a smooth normal. */
	SharpEdges UMETA(DisplayName="Sharp Edges"),
	/** One UV channel: a seam is where the UV islands may separate. */
	UVSeams UMETA(DisplayName="UV Seams")
};

/** Whether the node makes seams or removes them. */
UENUM(BlueprintType)
enum class EPCGDynMeshEdgeSeamOperation : uint8
{
	/** Split the overlay along the edges (Sharp Edges: hard shading). */
	Set,
	/** Weld the overlay across the edges (Sharp Edges: smooth shading, normals recomputed). */
	Clear
};

/**
 * DynMesh | Set Sharp Edges, Clear Sharp Edges, Set UV Seams, Clear UV Seams: one node, four palette entries.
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
	meta=(Keywords="DynMesh sharp edge edges smooth shading hard soft normals normal seam seams split weld uv shade flat auto smooth crease",
		PCGUtilsDoc="PCGUtilsDynMesh/SharpEdgesAndUVSeams.md"))
class PCGUTILSDYNMESH_API UPCGDynMeshEdgeSeamsSettings : public UPCGUtilsDynMeshProcessBaseSettings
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
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshEdgeSeamOperation Operation = EPCGDynMeshEdgeSeamOperation::Set;

	/** UV Seams only: the UV channel to edit (0 is the first). A channel the mesh does not have is an error naming both. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="UV Channel", ClampMin="0", EditCondition="Target == EPCGDynMeshEdgeSeamTarget::UVSeams", EditConditionHides))
	int32 UVChannel = 0;

	/**
	 * Only edit edges by how sharply their two faces meet (Blender's Auto Smooth angle). Clear welds only edges whose faces
	 * meet at less than Angle Threshold; Set splits only edges whose faces meet at Angle Threshold or more. Open edges (one
	 * face) are never changed. With it on, Clear Sharp Edges and no Selector turns a faceted round wall smooth while its
	 * rims stay sharp.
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
class PCGUTILSDYNMESH_API FPCGDynMeshEdgeSeamsElement : public FPCGUtilsDynMeshProcessBaseElement
{
};

class PCGUTILSDYNMESH_API FPCGUtilsDynMeshEdgeSeamsOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGDynMeshEdgeSeamTarget Target = EPCGDynMeshEdgeSeamTarget::SharpEdges;
	EPCGDynMeshEdgeSeamOperation Operation = EPCGDynMeshEdgeSeamOperation::Set;
	int32 UVChannel = 0;
	bool bUseAngleThreshold = false;
	double AngleThreshold = 30.0;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};

namespace PCGDynMeshEdgeSeams
{
	/**
	 * The mesh edges the node edits for Selection (null: every edge), before the angle filter. Edge selections as they are;
	 * faces: Set every edge of them, Clear only edges with both faces selected; vertices: edges with both ends selected.
	 */
	PCGUTILSDYNMESH_API TSet<int32> ResolveEdges(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
		EPCGDynMeshEdgeSeamOperation Operation);

	/** Degrees between the normals of an edge's two faces; negative for an open edge. */
	PCGUTILSDYNMESH_API double EdgeFaceAngle(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID);
}
