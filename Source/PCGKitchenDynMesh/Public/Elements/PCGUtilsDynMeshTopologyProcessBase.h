// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Curves/CurveFloat.h"
#include "Details/PCGUtilsFloatCurveInput.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Types/PCGUtilsDynMeshInlineTransform.h"
#include "PCGUtilsDynMeshTopologyProcessBase.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGUtilsDynMeshTopologyProcessConstants
{
	inline const FName ResultSelectorPin = TEXT("Result");
}

/** The region retained after a face operation separates and stitches a cap to its original boundary. */
UENUM()
enum class EPCGUtilsDynMeshFaceRegionResult : uint8
{
	Faces UMETA(DisplayName="Cap / Inner Faces"),
	Border UMETA(DisplayName="Side / Border Faces"),
	FacesAndBorder UMETA(DisplayName="Cap and Border Faces")
};

/** How an iterating node's main amount is spread over its passes. */
UENUM()
enum class EPCGUtilsDynMeshIterationAmount : uint8
{
	/** Each pass uses the amount (times that pass's weight). Four passes of a 10 cm inset move the border 40 cm. */
	PerIteration UMETA(DisplayName="Per Iteration"),
	/** The passes share the amount in proportion to their weights, so together they move it exactly once. Four passes of a 40 cm inset move 10 cm each (with Constant weights). */
	Total UMETA(DisplayName="Total")
};

/** How the weight of each pass is chosen. */
UENUM()
enum class EPCGUtilsDynMeshIterationVariation : uint8
{
	/** Every pass weighs 1. */
	Constant,
	/** Each pass weighs the previous pass times Multiplier: 1, M, M^2, ... */
	Multiplier,
	/** Pass i of N weighs Curve(i / (N - 1)): the first pass reads the curve at 0, the last at 1 (one pass reads 0). */
	Curve
};

/** Captured while the producing node executes; no mesh IDs or authoring UObjects are stored. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTopologyResultOptions
{
	/** Record result membership in the named extended layer PolygroupName (1 result, 0 other faces). */
	bool bAssignPolygroup = false;
	/** With bAssignPolygroup: also put every result face into one fresh default PolyGroup (the behaviour before 2026-12-07). */
	bool bMergeIntoOneDefaultGroup = false;
	FName PolygroupName = NAME_None;
};

/**
 * Iterations, region layer and inline transforms, captured from the node's settings while it executes (2026-12-08).
 * Defaults are one pass and nothing else: the operation then runs exactly as it did before.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTopologyIterationOptions
{
	/** Main-amount multiplier of each pass (its weight, divided by the weights' sum for Amount Is Total). One entry = one pass. */
	TArray<double> PassAmountScales = { 1.0 };
	/** Strength of the per-pass transform on each pass (the pass's weight, or 1 when the transform does not vary). */
	TArray<double> PassTransformStrengths = { 1.0 };
	/** Faces of the region values fed back into the next pass (the fed-back output's Faces terms). */
	TArray<int32> FeedbackValues;
	/** Applied to the fed-back faces after each pass. */
	FPCGUtilsDynMeshInlineTransform PassTransform;

	/** Write the region layer (Selection Outputs or the inline transform need it). */
	bool bStampRegions = false;
	/** Keep the region layer on the result (a Selection Output is enabled); otherwise it is removed after the inline transform. */
	bool bKeepRegionLayer = false;
	FName RegionLayerName = NAME_None;
	/** Region values of earlier passes are kept (Sides = sides of every pass) instead of being reset to 0 before each pass. */
	bool bRegionsCoverAllPasses = false;

	/** Write the pass layer: the pass (1 = first) that last made or moved each face, 0 for faces no pass touched. */
	bool bWritePassLayer = false;
	FName PassLayerName = NAME_None;

	/** Applied once after the last pass to the faces, edges or vertices InlineTarget selects on the region layer. */
	FPCGUtilsDynMeshInlineTransform InlineTransform;
	FPCGUtilsDynMeshLayerRule InlineTarget;

	/** For messages: "DynMesh | Inset Faces". */
	FString NodeLabel;
	/** Set when the settings cannot run (pass weights summing to 0 with Amount Is Total): Execute reports it and fails. */
	FText ConfigError;

	int32 NumPasses() const { return FMath::Max(1, PassAmountScales.Num()); }
};

/** What one pass of a topology operation is asked to do. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTopologyPass
{
	/** 0 for the first pass. */
	int32 Index = 0;
	int32 Count = 1;
	/** Multiplies the operation's main amount (Inset distance, Extrude distance) for this pass. */
	double AmountScale = 1.0;
};

/** What one pass of a topology operation made. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTopologyPassResult
{
	/** The result faces, as Apply always reported them (Result pin and result layer). */
	TArray<int32> ResultTriangles;
	/** Region value 1: the cap of an extrude, the inner faces of an inset, the new faces of a bevel. */
	TArray<int32> PrimaryTriangles;
	/** Region value 2: an extrude's sides, an inset's ring. */
	TArray<int32> SecondaryTriangles;
};

/**
 * Topology algorithms report their result triangles explicitly. The common executor converts that region to
 * Selection data and optionally records a named extended membership layer (and, opted in, one fresh default group).
 * Result IDs may be old IDs whose geometry moved (an extruded cap), not just newly allocated triangles.
 *
 * Iterations (2026-12-08): the executor runs ApplyPass once per pass, in place on the same mesh, feeding each pass the
 * faces the previous pass reported with the fed-back region values. The realised node and the Builder decorator both run
 * this one Execute, so the two modes cannot drift apart.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTopologyOperation : public FPCGUtilsDynMeshProcessOperation
{
public:
	FPCGUtilsDynMeshTopologyResultOptions ResultOptions;
	FPCGUtilsDynMeshTopologyIterationOptions IterationOptions;

	/**
	 * For a derived SupportsIslandExecute: false when one of the options shared by every topology node spans the mesh.
	 * Vertex Scale (values addressed by the input's vertex IDs), one shared PolyGroup for every result face, or a pass
	 * or inline transform (their pivots come from the whole result).
	 */
	bool TopologyOptionsAllowIslands() const
	{
		return !IsVertexScaleEnabled() && !ResultOptions.bMergeIntoOneDefaultGroup &&
			IterationOptions.PassTransform.IsIdentity() && IterationOptions.InlineTransform.IsIdentity();
	}

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

protected:
	/** Mesh is private to the invocation. Null Selection means whole mesh; an empty selection is skipped by the base. */
	virtual bool Apply(UE::Geometry::FDynamicMesh3& Mesh,
		const UE::Geometry::FGeometrySelection* Selection, TArray<int32>& OutResultTriangles) const = 0;

	/**
	 * One pass. Nodes with regions or iterations override this and report their primary and secondary faces; the default
	 * runs Apply and reports only the result faces (the amount scale is ignored, which is right for a node that does not
	 * iterate).
	 */
	virtual bool ApplyPass(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
		const FPCGUtilsDynMeshTopologyPass& Pass, FPCGUtilsDynMeshTopologyPassResult& OutResult) const
	{
		return Apply(Mesh, Selection, OutResult.ResultTriangles);
	}

	/**
	 * Called before every pass after the first, with the faces that pass would operate on. Return false, with the reason
	 * (for example "the inset would collapse the inner faces"), to stop iterating before the mesh is touched; the mesh of
	 * the last pass is kept. Default: always runs.
	 */
	virtual bool CanRunPass(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>& Triangles,
		const FPCGUtilsDynMeshTopologyPass& Pass, FString& OutReason) const
	{
		return true;
	}
};

/**
 * A process that produces an identifiable region of topology. Inherits input resolution, domain conversion,
 * mesh ownership and Builder composition from the process base. Derived nodes only supply an algorithm.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshTopologyProcessBaseSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
	UPCGUtilsDynMeshTopologyProcessBaseSettings();

	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	/**
	 * Record which faces are the result in a named extended PolyGroup layer (Result PolyGroup Name: 1 result, 0 other
	 * faces). The default PolyGroups are left as the operation made them (each new side strip its own group), so
	 * Select | PolyGroup Edges still finds every modelling edge. Turn on Result Faces Share One PolyGroup for the old
	 * behaviour of also merging the result into one default group.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay, meta=(PCG_Overridable, EditCondition="!bOutputResultSelector"))
	bool bAssignResultPolygroup = false;

	/**
	 * Show the Result pin and emit a reusable Selector for the faces this node made. On by default for nodes whose result
	 * is a meaningful new region (Extrude, Inset, Bevel, Extrude To Paths, Fill Holes); off by default where it is not
	 * (Subdivide: the result is the input's faces, subdivided). Nodes saved before 2026-12-09 keep what they had. The result layer it reads is written only while the
	 * Result pin is wired (or Result PolyGroup Name is set, or Assign Result PolyGroup is on), including on deferred
	 * Builders, so an unwired Result costs nothing; inspecting an unwired Result pin therefore shows nothing. Changes
	 * graph layout, so this option cannot be overridden during execution.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay)
	bool bOutputResultSelector = true;

	/**
	 * Whether this execution writes the result layer: Assign Result PolyGroup, or Result with its pin wired or an
	 * explicit Result PolyGroup Name (a name can be read by Select | PolyGroup without the wire).
	 */
	bool ShouldWriteResultLayer() const;

	virtual void ApplySelectorOutputLegacyLoadDefaults() override;
	virtual void ApplySelectorOutputOnByDefaultLoadDefaults() override;
	virtual uint32 GetOutputWiringCrc() const override;

	/**
	 * Also put every result face into one fresh default PolyGroup, replacing the groups the operation gave them. That
	 * was what Assign Result PolyGroup and Output Result Selector always did before 2026-12-07, and nodes saved before
	 * then with either on keep it. It merges, for example, an extrude's side strips into one group, so the edges
	 * between them stop being PolyGroup edges. Off (default): the named result layer alone records the result.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay, meta=(PCG_Overridable,
		DisplayName="Result Faces Share One PolyGroup", EditCondition="bAssignResultPolygroup || bOutputResultSelector"))
	bool bMergeResultIntoOneDefaultGroup = false;

	/** What PostLoad applies to a node saved before FPCGUtilsCustomVersion::ResultKeepsDefaultGroups. */
	void ApplyResultGroupLegacyLoadDefaults();

	virtual void PostLoad() override;

	/**
	 * Name of the extended PolyGroup layer (1 = result, 0 = other faces). None generates a unique name from this
	 * node's path. Explicitly reusing a name replaces that region. Unlike numeric default groups, names can be
	 * referenced before a Builder runs. Select by PolyGroup can retrieve this named layer with group ID 1.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay, meta=(PCG_Overridable,
		EditCondition="bAssignResultPolygroup || bOutputResultSelector"))
	FName ResultPolygroupName = NAME_None;

	// ---- Iterations (2026-12-08). Shown only on nodes that can iterate (GetIterationFeedbackOutput). ----

	/**
	 * How many times the operation runs. Pass 1 works on the Selector's faces (or the input selection); every later pass
	 * works on the faces the previous pass made, named by the fed-back output (Inset: Inner, Extrude: Cap). One (default)
	 * is the node as it always was. Four passes of a 10 cm inset equal four Inset nodes chained Result to Selector. A pass
	 * with nothing to work on (no faces left, or an inset that would collapse) stops the node with a warning and keeps the
	 * mesh of the last good pass.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, ClampMin="1", UIMin="1", UIMax="16", EditCondition="CanIterate()", EditConditionHides))
	int32 Iterations = 1;

	/**
	 * Per Iteration (default): each pass uses the node's amount (Inset Distance, Extrude Distance) times that pass's
	 * weight. Total: the passes share the amount in proportion to their weights, pass i using Amount * w_i / (w_1 + ... +
	 * w_N), so the passes together move exactly the amount, whatever the Variation. The weights must not sum to 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, DisplayName="Amount Is", EditCondition="CanIterate()", EditConditionHides))
	EPCGUtilsDynMeshIterationAmount IterationAmount = EPCGUtilsDynMeshIterationAmount::PerIteration;

	/**
	 * The weight w_i of each pass: Constant (default) 1; Multiplier 1, M, M^2, ...; Curve the curve read at the pass's place
	 * from 0 (first pass) to 1 (last). The weight scales the pass's amount (see Amount Is) and the strength of Pass
	 * Transform.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, DisplayName="Variation", EditCondition="CanIterate()", EditConditionHides))
	EPCGUtilsDynMeshIterationVariation IterationVariation = EPCGUtilsDynMeshIterationVariation::Constant;

	/** Variation Multiplier: each pass's weight is the previous pass's times this. 0.5 halves every step. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, DisplayName="Multiplier", EditCondition="ShowIterationMultiplier()", EditConditionHides))
	double IterationMultiplier = 0.5;

	/**
	 * Variation Curve: pass i of N (counting from 0) weighs Curve(i / (N - 1)), so time 0 is the first pass and time 1 the
	 * last (a single pass reads 0). With Amount Is Per Iteration the value is the pass's multiplier of the amount (a curve
	 * from 1 down to 0.25 makes later steps shallower); with Total only the shape matters, because the values are divided
	 * by their sum. Default: a flat line at 1 (a curve with no keys is that line too).
	 *
	 * Drawn here by default (Use Local Curve). Turn Use Local Curve off to use a Curve Float asset instead: Curve Asset has
	 * an override pin, IterationCurve, taking a Soft Object Path or String attribute, so a graph parameter or a node that
	 * makes curve assets can supply the curve. The asset's values are read when the node runs; a reference that finds no
	 * Curve Float fails the node with an error.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, DisplayName="Curve", EditCondition="ShowIterationCurve()", EditConditionHides))
	FPCGUtilsFloatCurveInput IterationCurve;

	/**
	 * Applied after every pass to the faces fed into the next one (the last pass's too). Its strength on pass i is that
	 * pass's weight w_i (not divided by the sum, even with Amount Is Total): offset and rotation angles times w_i, scale 1 +
	 * (Scale - 1) * w_i. A stepped dome: Inset, Iterations 4, Pass Transform Offset Z 10 cm along Normal.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(EditCondition="CanIterate()", EditConditionHides))
	FPCGUtilsDynMeshInlineTransform PassTransform;

	/**
	 * Write which pass made each face to the named PolyGroup layer Pass Layer Name (int32 per face): 1 for faces the first
	 * pass made or moved, 2 for the second, and so on, 0 for faces no pass touched. Select | By PolyGroup on that layer
	 * picks one pass; Select | PolyGroup Edges, Between Two Groups, the border between two passes. Optional; off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, EditCondition="CanIterate()", EditConditionHides))
	bool bWritePassLayer = false;

	/** Name of the pass layer (optional output, int32 per face; see Write Pass Layer). None uses PCGUtils.Pass.<node path>. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, EditCondition="ShowPassLayerName()", EditConditionHides))
	FName PassLayerName = NAME_None;

	/**
	 * The secondary Selection Outputs pick what every pass made (Sides, Ring: those of all passes; Base Rim, Outer Loop: the
	 * outermost loop), instead of only the last pass (default). The edges between two passes' sides are not region edges:
	 * select them with Write Pass Layer. The Result pin and the fed-back output always give the last pass.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Iterations", meta=(PCG_Overridable, DisplayName="Outputs Cover All Passes", EditCondition="CanIterate()", EditConditionHides))
	bool bSelectionOutputsCoverAllPasses = false;

	// ---- Inline transform (2026-12-08). Shown only on nodes that support it (SupportsInlineTransform). ----

	/**
	 * Moves, turns or scales part of the result after the operation (after the last pass), without a Transform node. Which
	 * part is Inline Transform Target. Off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(EditCondition="ShowInlineTransform()", EditConditionHides))
	FPCGUtilsDynMeshInlineTransform InlineTransform;

	/**
	 * What Inline Transform moves: Result (default, the Result pin's faces) or one of this node's Selection Outputs, by its
	 * pin name. The output does not need to be enabled. Faces and edges move their vertices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Inline Transform Target", GetOptions="GetInlineTransformTargetOptions", EditCondition="ShowInlineTransformTarget()", EditConditionHides))
	FName InlineTransformTarget = TEXT("Result");

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs and Inline Transform Target read, written
	 * while an output is enabled: 1 = the primary faces (Cap, Inner, Bevel Faces), 2 = the secondary faces (Sides, Ring), 0
	 * = every other face. None uses PCGUtils.Regions.<node path>. Kept on the result only while an output is enabled.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay, meta=(PCG_Overridable, DisplayName="Region Layer Name", EditCondition="ShowRegionLayerName()", EditConditionHides))
	FName RegionLayerName = NAME_None;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	FName GetResultPolygroupName() const;
	/** Every topology operation can be deferred, except while an opted-in Vertex Scale reads a Painter. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return !UsesVertexScalePainter(); }
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* Context) const final override;

	/**
	 * The Id of the Selection Output whose faces each pass feeds into the next (Inset: Inner, Extrude: Cap). None
	 * (default): the node does not iterate and the Iterations settings are hidden. The output's Faces terms name the region
	 * values fed back.
	 */
	virtual FName GetIterationFeedbackOutput() const { return NAME_None; }
	/** Show Inline Transform. Default off; nodes whose regions make it meaningful opt in. */
	virtual bool SupportsInlineTransform() const { return false; }

	UFUNCTION()
	bool CanIterate() const { return !GetIterationFeedbackOutput().IsNone(); }
	UFUNCTION()
	bool ShowIterationMultiplier() const { return CanIterate() && IterationVariation == EPCGUtilsDynMeshIterationVariation::Multiplier; }
	UFUNCTION()
	bool ShowIterationCurve() const { return CanIterate() && IterationVariation == EPCGUtilsDynMeshIterationVariation::Curve; }
	UFUNCTION()
	bool ShowPassLayerName() const { return CanIterate() && bWritePassLayer; }
	UFUNCTION()
	bool ShowInlineTransform() const { return SupportsInlineTransform(); }
	UFUNCTION()
	bool ShowInlineTransformTarget() const { return SupportsInlineTransform() && InlineTransform.bEnabled; }
	UFUNCTION()
	bool ShowRegionLayerName() const;
	UFUNCTION()
	TArray<FString> GetInlineTransformTargetOptions() const;

	/** The passes this execution runs (Iterations, or 1 on a node that cannot iterate). */
	int32 GetEffectiveIterations() const { return CanIterate() ? FMath::Max(1, Iterations) : 1; }
	/**
	 * Weight w_i of every pass (Variation), before Amount Is. With Variation Curve it resolves the curve (see
	 * FPCGUtilsFloatCurveInput::Resolve; bAllowLoad loads an asset that is not in memory) and fails, with the exact
	 * reason, when the Curve Asset finds no Curve Float.
	 */
	bool ComputePassWeights(TArray<double>& OutWeights, FText& OutError, bool bAllowLoad = true) const;
	/** As above; empty when the curve cannot be resolved. */
	TArray<double> ComputePassWeights() const;
	/** The curve input is read by this execution: the node iterates, with Variation Curve. */
	bool UsesIterationCurve() const { return CanIterate() && IterationVariation == EPCGUtilsDynMeshIterationVariation::Curve; }

#if WITH_EDITOR
	/** Regenerate when the Curve Float asset in use is edited (asset mode, not overridden; an overridden one is tracked per execution). */
	virtual void GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const override;
	virtual bool CanDynamicallyTrackKeys() const override { return true; }
#endif
	/** The region layer name in effect: Region Layer Name, or the automatic name. */
	FName GetRegionLayerName() const;
	/** The pass layer name in effect: Pass Layer Name, or the automatic name. */
	FName GetPassLayerName() const;
	/** The region layer is written (an output is enabled, or Inline Transform targets an output). */
	bool NeedsRegionLayer() const;

	virtual FName GetSelectorOutputLayerName() const override { return GetRegionLayerName(); }

protected:
	/** Appends one Selection Output declaration (the shape PlanarCut and Boolean declare by hand). */
	static void AddSelectorOutput(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs, const TCHAR* Id, const TCHAR* Label,
		FText Tooltip, const FPCGUtilsDynMeshSelectorOutputSettings& Settings, FPCGUtilsDynMeshLayerRule Rule, bool bAvailable = true);

	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* Context) const PURE_VIRTUAL(
		UPCGUtilsDynMeshTopologyProcessBaseSettings::CreateTopologyOperation, return nullptr;);
#if WITH_EDITOR
	virtual void ApplyDeprecationBeforeUpdatePins(
		UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
		TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif
	virtual void AddProcessOperationToCrc(FArchiveCrc32& Ar) const override;
	virtual void EmitAdditionalOutputs(FPCGContext* Context) const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};
