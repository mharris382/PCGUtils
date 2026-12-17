#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Details/PCGUtilsComparison.h"
#include "Geometry/PCGUtilsDynMeshAmountClampTypes.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGBevelEdges.generated.h"

namespace PCGUtilsDynMeshAmountClamp { struct FResult; }

/**
 * Bevels all edges or the effective edge selection using Geometry Script's underlying bevel operation.
 * Newly created bevel faces form the result selection; the topology base handles result groups and Selectors.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh selection selector bevel edge chamfer"))
class PCGKITCHENDYNMESH_API UPCGBevelEdgesSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGBevelEdgesSettings();
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("BevelEdges"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

	/**
	 * Distance each beveled edge is inset from its initial position. Must not be negative.
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a number (Integer32, Integer64, Float or
	 * Double) of 0 or more. The @Data. prefix is optional on DynMesh data. The attribute is required on every
	 * input: an input without it, with a non-numeric value, or with a negative value fails with an error and is
	 * skipped; the constant is never used as a fallback. Builder inputs are refused in @Data mode, because a
	 * Builder has no @Data until it is realized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDoubleAbs BevelDistance;

	/** Automatically reduce Bevel Distance to preserve nearby face/edge clearance and reject new overlaps.
	 * Uses Clamp Mode after angle/selection filtering. A small clearance is retained at limiting geometry.
	 * Per Vertex omits only edges incident to unusable endpoints and rebuilds the remaining selection.
	 * If the remaining selection is empty or the backend cannot solve it, the mesh passes through unchanged.
	 * Disable to use the requested distance directly. Enabled by default, including on existing nodes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Clamping", meta=(PCG_Overridable))
	bool bClampOverlap = true;

	/** Per Vertex reduces only conflicting endpoints, without a region radius or taper propagation.
	 * Selection Island shares one amount per connected selected-edge island;
	 * Whole Mesh uses one amount for the complete selection. Unselected connectivity does not join islands.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Clamping", meta=(PCG_Overridable, EditCondition="bClampOverlap", EditConditionHides))
	EPCGUtilsDynMeshAmountClampMode ClampMode = EPCGUtilsDynMeshAmountClampMode::Regional;

	/** Smallest positive offset retained by Clamp Overlap, in mesh units. Per Vertex omits edges incident
	 * to endpoints that cannot retain this amount, then rebuilds the remaining bevel. It does not leave
	 * coincident bevel vertices or zero-area faces. @Data mode requires a non-negative numeric
	 * MinimumBevelDistance on each realized mesh; Builders require a constant while clamping is enabled.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Clamping", meta=(PCG_Overridable, EditCondition="bClampOverlap", EditConditionHides))
	FPCGUtilsInputShorthandDoubleAbs MinimumBevelDistance;

	/** Restrict the incoming edge selection to edges passing a comparison of their adjacent face normals, so flat
	 * triangulation edges are not beveled. Boundary edges and degenerate faces are excluded while enabled. Off preserves
	 * the incoming selection. On by default since 2026-12-11; nodes saved before then load with it off.
	 * Runs as a Select | By Face Angle Selector ANDed with the incoming selection and the Selector pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable))
	bool bFilterByFaceAngle = true;

	/** Same normal-agreement comparison and visual preview as Select By Normal, applied between adjacent faces.
	 * Default Less or Equal at 45 degrees with Unsigned Comparison keeps unsigned normal differences of at least
	 * 45 degrees (raw turns from 45 to 135 degrees). Opposite normals count as aligned.
	 * Attribute thresholds are required numeric @Data values on each input mesh; realize Builders first in that mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable,
		EditCondition="bFilterByFaceAngle", EditConditionHides, DisplayName="Face Normal Comparison"))
	FPCGUtilsDotComparison FaceAngleComparison;

	/**
	 * Remove selected edges too short to take the requested bevel, before Clamp Overlap runs, so a few short edges no
	 * longer make the clamp shrink the bevel at their corners (or across their island or the whole mesh in Selection
	 * Island / Whole Mesh). Length is measured along each run of selected edges, the span the bevel turns into one strip:
	 * a run continues through vertices where exactly two selected edges meet and stops where a corner forms (one or three
	 * or more selected edges, or a PolyGroup corner). A finely tessellated rim or an edge split in two therefore counts
	 * as one long edge, and closed loops are never removed. Applied after Filter By Face Angle and Vertex Scale. Off by
	 * default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable))
	bool bFilterByEdgeLength = false;

	/**
	 * A run is kept when its length is at least this factor times the bevel distance at its two ends (their mean, so each
	 * end's own Vertex Scale distance counts; Bevel Distance when Vertex Scale is off). Default 2: the bevel insets the run
	 * from both ends, so a run shorter than about twice the distance cannot hold it. Raise it for acute corners, whose
	 * bevel reaches further along the edge. 0 keeps every run. Must not be negative.
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a number (Integer32, Integer64, Float or
	 * Double) of 0 or more. The @Data. prefix is optional on DynMesh data. Required on every input while Filter By Edge
	 * Length is on: an input without it, with a non-numeric value, or with a negative value fails with an error and is
	 * skipped; the constant is never used as a fallback. Builder inputs are refused in @Data mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Filtering", meta=(PCG_Overridable,
		EditCondition="bFilterByEdgeLength", EditConditionHides, DisplayName="Minimum Length Factor"))
	FPCGUtilsInputShorthandDoubleAbs MinimumEdgeLengthFactor;

	/** Number of edge loops added along the bevel faces. 0 produces a single planar chamfer face per edge - eg for a golf ramp rather than a rounded decorative bevel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0"))
	int32 Subdivisions = 0;

	/** Roundness of the bevel. Ignored when Subdivisions is 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", ClampMax="1.0",
		EditCondition="Subdivisions>0", EditConditionHides))
	float RoundWeight = 1.0f;

	/** If the faces on either side of a beveled edge share a Material ID, the beveled face inherits it instead of using Set Material ID. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInferMaterialID = false;

	/** Material ID assigned to the new faces introduced by the bevel, unless Infer Material ID applies. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="!bInferMaterialID", EditConditionHides))
	int32 SetMaterialID = 0;

	/**
	 * Varies Bevel Distance per edge endpoint: the bevel geometry generated from each endpoint moves Bevel Distance
	 * combined (Apply Mode) with that vertex's value (Multiply: Distance x value), so a bevel can taper along an edge.
	 * Only the selected edges' endpoints are evaluated. An endpoint whose distance is 0 or less (weight 0) cannot be
	 * beveled: its incident selected edges are omitted, with a warning, as Clamp Overlap omits unusable endpoints. With
	 * Clamp Overlap on, Per Vertex reduces each endpoint from its own distance; Selection Island and Whole Mesh shrink
	 * the requested profile by one factor. Off by default. A Painter source refuses Builders. See
	 * Docs/PCGUtilsDynMesh/VertexValueModifier.md.
	 */
	// Not exposed in the first Fab release (2026-12-12, too experimental): not shown and no override pins. The feature
	// is intact: a node saved with Vertex Scale on keeps applying it, and C++ can still set it. To expose it again,
	// restore UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable)).
	UPROPERTY()
	FPCGUtilsDynMeshVertexScaleModifier VertexScale;

	/**
	 * Beveling is defined on edges. Declaring that here lets the shared resolver convert any incoming
	 * selection domain (and any Selector's evaluation domain) to edges, instead of erroring on a triangle
	 * selection - which is what the module's domain-agnostic pin contract requires, and what makes a
	 * Selector usable at all in deferred mode.
	 */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Edge;
		return true;
	}

	/** A Builder carries no @Data until realized; distance, enabled minimum and angle thresholds must be constants. */
	virtual bool SupportsDeferredBuilderProcessing() const override
	{ return BevelDistance.IsConstant() && (!bClampOverlap || MinimumBevelDistance.IsConstant()) && (!bFilterByEdgeLength || MinimumEdgeLengthFactor.IsConstant()) && (!bFilterByFaceAngle || FaceAngleComparison.ThresholdInput == EPCGUtilsPointInputValueType::Constant) && Super::SupportsDeferredBuilderProcessing(); }
	virtual FText GetBuilderInputRejectionReason() const override;

	/** Opts in to per-endpoint Bevel Distance: the base adds the Painter pin, refuses Builders and resolves it. */
	virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const override { return &VertexScale; }

	/**
	 * Bevel time grows much faster than the mesh, so a merged set of meshes is beveled one island at a time, in
	 * parallel, and an island that is too large cancels the operation instead of locking the editor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshOptimizationSettings Optimizations;

	virtual const FPCGUtilsDynMeshOptimizationSettings* GetOptimizationSettings() const override { return &Optimizations; }

	/** Every new face the bevel made: the strips along the edges and the corner patches (region values 1 and 2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Bevel Faces"))
	FPCGUtilsDynMeshSelectorOutputSettings BevelFacesOutput;

	/**
	 * The border of the bevel: the edges between the new faces and the rest, plus their open edges. Both rails together.
	 * Houdini PolyBevel calls these edges the offset group.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Bevel Border"))
	FPCGUtilsDynMeshSelectorOutputSettings BevelBorderOutput;

	/**
	 * The corner patches: the faces filling each vertex where three or more beveled edges meet, such as the triangles at
	 * a box's corners (region value 2). Houdini PolyBevel's point fillet group.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Point Fillet"))
	FPCGUtilsDynMeshSelectorOutputSettings PointFilletOutput;

	/**
	 * The strips along the beveled edges, including the faces that close a strip where it ends at a vertex with no other
	 * beveled edge (region value 1). Houdini PolyBevel's edge fillet group.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Edge Fillet"))
	FPCGUtilsDynMeshSelectorOutputSettings EdgeFilletOutput;

	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const override;
	virtual bool SupportsInlineTransform() const override { return true; }

	/** Filter By Face Angle, as a Select | By Face Angle Selector built from Face Normal Comparison. */
	virtual bool CreateInlineSelectors(FPCGContext* InContext,
		TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& OutSelectors) const override;

	//~Begin UObject interface
	/** Nodes saved before FPCGUtilsCustomVersion::BevelFaceAngleFilterOnByDefault load with Filter By Face Angle off. */
	virtual void Serialize(FArchive& Ar) override;
	//~End UObject interface

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* InContext) const override;
	virtual FName GetMainInputPinLabel() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGBevelEdgesElement : public FPCGUtilsDynMeshProcessBaseElement
{
};

/** What one Bevel Edges run would tell the user; summed over the islands of an input and logged once. */
struct FPCGUtilsDynMeshBevelReport final : public FPCGUtilsDynMeshIslandReport
{
	/** Runs added up: 1 for a whole mesh, the number of islands processed otherwise. */
	int32 Runs = 0;
	int32 ZeroWeightEdges = 0;
	int32 ShortEdges = 0;
	int32 LengthTestedEdges = 0;
	/** Runs whose mesh was left unchanged because no safe amount was found. */
	int32 UnresolvedRuns = 0;
	FString FailureReason;
	int32 SkippedEdges = 0;
	double MinimumEdgeLengthFactor = 0.0;
	double BevelDistance = 0.0;
	double MinimumBevelDistance = 0.0;
	virtual void Merge(const FPCGUtilsDynMeshIslandReport& Other) override;
};

/**
 * ApplyMeshBevelEdgeSelection scopes its own effect, so no Mesh Target region extraction or weld is needed -
 * the operation bevels the mesh it was handed, which is already private to the caller.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshBevelEdgesOperation final : public FPCGUtilsDynMeshTopologyOperation
{
public:
	/** Per-input source of the distance; in @Data mode Execute resolves it into BevelDistance on a local copy. */
	FPCGUtilsInputShorthandDoubleAbs BevelDistanceInput;
	double BevelDistance = 1.0;
	FPCGUtilsInputShorthandDoubleAbs MinimumBevelDistanceInput;
	double MinimumBevelDistance = 0.001;
	bool bClampOverlap = true;
	EPCGUtilsDynMeshAmountClampMode ClampMode = EPCGUtilsDynMeshAmountClampMode::Regional;
	// Filter By Face Angle is not here: it is the node's inline Selector, so the selection this operation receives is
	// already filtered (UPCGBevelEdgesSettings::CreateInlineSelectors).
	bool bFilterByEdgeLength = false;
	/** Per-input source of the factor; in @Data mode Execute resolves it into MinimumEdgeLengthFactor on a local copy. */
	FPCGUtilsInputShorthandDoubleAbs MinimumEdgeLengthFactorInput;
	double MinimumEdgeLengthFactor = 2.0;
	int32 Subdivisions = 0;
	float RoundWeight = 1.0f;
	bool bInferMaterialID = false;
	int32 SetMaterialID = 0;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

	/**
	 * A bevel only touches the faces around its edges, so islands can be beveled apart. Not when something spans the
	 * mesh: Whole Mesh overlap clamping (one amount for the whole selection), Vertex Scale (values addressed by the
	 * input's vertex IDs), one shared PolyGroup for every result face, or a pass or inline transform (their pivots
	 * come from the whole result).
	 */
	virtual void LogIslandReport(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& Report) const override;

	virtual bool SupportsIslandExecute() const override
	{
		return !(bClampOverlap && ClampMode == EPCGUtilsDynMeshAmountClampMode::WholeMesh) && TopologyOptionsAllowIslands();
	}

protected:
	virtual bool Apply(UE::Geometry::FDynamicMesh3& Mesh,
		const UE::Geometry::FGeometrySelection* Selection, TArray<int32>& OutResultTriangles) const override;
	/** Every new face is a result face; edge strips are region value 1 (primary), corner patches value 2 (secondary). */
	virtual bool ApplyPass(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
		const FPCGUtilsDynMeshTopologyPass& Pass, FPCGUtilsDynMeshTopologyPassResult& OutResult) const override;

private:
	/** Apply, also reporting which of OutResultTriangles are corner patches (the rest are edge strips). */
	bool ApplyBevel(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
		TArray<int32>& OutResultTriangles, TArray<int32>& OutCornerTriangles) const;
	/** Only on Execute's copy: selected edges removed by Filter By Edge Length, and how many edges the filter saw. */
	int32* InvocationShortEdges = nullptr;
	int32* InvocationLengthTestedEdges = nullptr;
	/** Only set on Execute's stack-local operation copy, never on the shared captured operation. */
	PCGUtilsDynMeshAmountClamp::FResult* InvocationClampResult = nullptr;
	/** Only on Execute's copy, with Vertex Scale: the invocation its values are evaluated for. */
	const FPCGUtilsDynMeshProcessInvocation* VertexScaleInvocation = nullptr;
	/** Only on Execute's copy: selected edges omitted because an endpoint's scaled distance was 0 or less. */
	int32* InvocationZeroWeightEdges = nullptr;
};
