// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshOperandProcessBase.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"

#include "PCGDynMeshBoolean.generated.h"

namespace PCGDynMeshBooleanConstants
{
	/** Output pins used only while bSeparateOperandContributions is set; they replace the single "Out" pin. */
	inline const FName OutputContributionPinA = TEXT("Out A");
	inline const FName OutputContributionPinB = TEXT("Out B");
}

/**
 * Which InA a Union adds each InB to, when InA holds two or more meshes. A Union adds InB's geometry to its result, so
 * each InB goes into at most one InA (unless Union Into Every Overlapping InA is on): the same geometry never ends up in
 * two outputs. With a single InA every InB is unioned into it, overlapping or not.
 */
UENUM(BlueprintType)
enum class EPCGDynMeshBooleanUnionMatching : uint8
{
	/**
	 * Each InB goes to the first InA, in InA's input order, whose bounding box overlaps the InB's bounding box (touching
	 * counts). Boxes are compared as the meshes are, in their shared coordinate space. An InB that overlaps no InA is
	 * not used, and one warning lists those InB indices.
	 */
	FirstOverlapping UMETA(DisplayName="First Overlapping"),
	/** InA[i] takes InB[i]. InA and InB must hold the same number of meshes; otherwise the node errors with both counts. */
	ByIndex UMETA(DisplayName="By Index"),
};

/** Internal mesh-bound result selector. IDs describe ReferenceMesh and unchanged descendants only. */
UCLASS()
class PCGUTILSDYNMESH_API UPCGDynMeshBooleanSelectionFactoryData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TObjectPtr<const UPCGDynamicMeshData> ReferenceMesh;
	/** Output identity is independent of an intermediate immutable geometry snapshot in ReferenceMesh. */
	UPROPERTY()
	TObjectPtr<const UPCGDynamicMeshData> RouteMesh;
	UPROPERTY()
	TSet<int32> VertexIDs;
	UPROPERTY()
	TSet<int32> EdgeIDs;
	/** Exact rim retained even when only the effected category is emitted. */
	UPROPERTY()
	TSet<int32> RimEdgeIDs;
	UPROPERTY()
	TSet<int32> TriangleIDs;
	UPROPERTY()
	bool bOverlapping = false;
	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;

	/**
	 * When a node's output holds two or more of these selectors of one category (one per result mesh), replaces them
	 * with a single routed selector per category, so the Selector pin carries one datum per category whatever the
	 * number of meshes. A single result's selector is left as it is.
	 */
	static void BundleByCategory(FPCGContext* Context);
protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Whole-solid boolean. Partial mesh selections are intentionally unsupported. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology", HideCategories=("Selection Input"), meta=(Keywords="DynMesh mesh boolean union subtract intersect csg"))
class PCGUTILSDYNMESH_API UPCGDynMeshBooleanSettings : public UPCGUtilsDynMeshOperandProcessBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshBoolean"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* Context) const override;

	/** Contribution partitions require concrete Boolean geometry. Selection Outputs read a layer, so they work in Builders. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return !bSeparateOperandContributions; }
	virtual void PostLoad() override;

	virtual FString GetAdditionalTitleInformation() const override;
	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable))
	EGeometryScriptBooleanOperation BooleanOperation = EGeometryScriptBooleanOperation::Intersection;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable))
	FGeometryScriptMeshBooleanOptions BooleanOperationOptions;

	/**
	 * Union only, with two or more meshes on InA: which InA each InB is added to (see the values). The node always emits
	 * one result per InA mesh. Every other operation applies every InB to every InA in InB's input order: Subtract gives
	 * A - B1 - B2, Intersection gives A and B1 and B2 (what is inside A and inside every B), the Trim and New PolyGroup
	 * operations cut by each InB in turn.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable, EditCondition="ShowUnionMatching()", EditConditionHides))
	EPCGDynMeshBooleanUnionMatching UnionMatching = EPCGDynMeshBooleanUnionMatching::FirstOverlapping;

	/**
	 * First Overlapping only: union each InB into every InA its bounding box overlaps, not just the first, so one InB's
	 * geometry can appear in several results. An InB that overlaps no InA is still not used. Off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, AdvancedDisplay, meta=(PCG_Overridable,
		DisplayName="Union Into Every Overlapping InA", EditCondition="ShowUnionIntoEveryOverlapping()", EditConditionHides))
	bool bUnionIntoEveryOverlappingInput = false;

	/**
	 * Only on nodes saved before 2026-12-09: Mode (the engine Boolean Operation pairing) decides which InB applies to
	 * which InA, as it did when they were saved, except where that duplicated InA. Kept: Each A With Each B with equal
	 * counts of two or more (InA[i] with InB[i]), Each A With Each B Sequentially, Each A With Every B (one result per
	 * pair). Changed to the current rules: Each A With Each B with one InA and several InB (it emitted InA once per InB)
	 * and a Union with several InA and one InB (it added that InB to every InA). Untick for the current rules.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Pairing Mode (Legacy)", EditCondition="bLegacyPairing", EditConditionHides, HideEditConditionToggle))
	bool bLegacyPairing = false;

	UFUNCTION()
	bool ShowUnionMatching() const { return !bLegacyPairing && BooleanOperation == EGeometryScriptBooleanOperation::Union; }

	UFUNCTION()
	bool ShowUnionIntoEveryOverlapping() const { return ShowUnionMatching() && UnionMatching == EPCGDynMeshBooleanUnionMatching::FirstOverlapping; }

	//~Begin UPCGUtilsDynMeshOperandProcessBaseSettings interface
	virtual bool UsesPairingMode() const override { return bLegacyPairing; }
	virtual bool PlanOperandApplications(FPCGContext* Context, const TArray<FPCGTaggedData>& Inputs,
		const TArray<FPCGTaggedData>& Operands, TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan) const override;
	//~End UPCGUtilsDynMeshOperandProcessBaseSettings interface

	/** Nodes saved before FPCGUtilsCustomVersion::BooleanOperandMatching load with Pairing Mode (Legacy) on. */
	virtual void Serialize(FArchive& Ar) override;

	/**
	 * Replace the single combined "Out" with "Out A" and "Out B", partitioning the one boolean result by which
	 * operand each triangle came from. "Out A" is the part of the result originating from InA (for Subtract, the
	 * surviving InA shell); "Out B" is the part originating from InB, including generated cut/cavity surfaces.
	 * Every result triangle - source triangles, subtraction walls, and post-boolean hole-fill triangles - is
	 * assigned to exactly one output. Provenance comes from the boolean itself, never from PolyGroups.
	 *
	 * This is a structural change to the node's pins, so it is not a runtime override. It requires concrete
	 * DynMesh inputs: Builder inputs are unsupported while it is enabled. Single-mesh operations (Trim*, New
	 * PolyGroup*) and a missing InB put the whole result on "Out A" and leave "Out B" empty.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings)
	bool bSeparateOperandContributions = false;

	/** Group surviving operand faces (including subtraction cut faces) in one fresh default-layer PolyGroup per operand. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable,
		EditCondition="!bSeparateOperandContributions && (BooleanOperation == EGeometryScriptBooleanOperation::Union || BooleanOperation == EGeometryScriptBooleanOperation::Subtract)", EditConditionHides))
	bool bAssignOperandPolygroup = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable,
		EditCondition="!bSeparateOperandContributions && bAssignOperandPolygroup && (BooleanOperation == EGeometryScriptBooleanOperation::Union || BooleanOperation == EGeometryScriptBooleanOperation::Subtract)", EditConditionHides))
	int32 OperandPolygroup = 0;

	/** Self-union each operand on a private copy before the boolean. Upstream meshes are never modified. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable))
	bool bSelfUnionOperand = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Settings, meta=(PCG_Overridable, EditCondition="bSelfUnionOperand", EditConditionHides))
	FGeometryScriptMeshSelfUnionOptions OperandSelfUnionOptions;

	/**
	 * Named Selection Outputs (2026-12-08). Each enabled output adds its own pin carrying one bound Selector for every
	 * result (DynMesh or Builder). The Boolean writes a region layer on its result (Selection Layer Name) and each
	 * Selector is a rule over that layer, so it still selects the same elements after a Transform. Remesh and other nodes
	 * that regenerate PolyGroup layers lose it; a weld keeps one face's value where faces merge. A sequential fold adds
	 * to the layer, so every operand's regions are kept.
	 */
	/** The intersection rim: edges where faces of different origin meet (InA, InB, hole fill, new group) plus the edges the Boolean left open. Edges only inserted to re-triangulate cut faces are not part of it. Natively edges; vertices are the rim's ends (see Include Adjacent Vertices); faces are those either side. Exact: the old Overlapping selector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Overlapping"))
	FPCGUtilsDynMeshSelectorOutputSettings OverlappingOutput;

	/** The geometry the operation added: faces from InB (Subtract: the cavity walls), hole fills, a New PolyGroup operation's new faces, plus the rim's edges and vertices (not the faces beyond it). Include Split Faces adds InA's re-triangulated faces. Natively faces. Exact: the old Effected selector. Not offered when the operation adds nothing (a Trim without Fill Holes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Effected", EditCondition="IsEffectedSelectorRelevant()"))
	FPCGUtilsDynMeshSelectorOutputSettings EffectedOutput;

	/** Every face that came from InA: untouched, cut and re-triangulated, or left with an open cut edge. Natively faces. Exact. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="InA Faces"))
	FPCGUtilsDynMeshSelectorOutputSettings InAFacesOutput;

	/** Every face that came from InB (Subtract: the cavity walls). Natively faces. Exact. Not offered for single-mesh operations (Trim, New PolyGroup), which keep no InB faces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="InB Faces", EditCondition="!IsSingleMeshOperation()"))
	FPCGUtilsDynMeshSelectorOutputSettings InBFacesOutput;

	/** The faces that fill holes the Boolean opened (Fill Holes in the options). Natively faces. Exact; empty when nothing was filled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Hole Fill"))
	FPCGUtilsDynMeshSelectorOutputSettings HoleFillOutput;

	/** The faces of the groups a New PolyGroup Inside / Outside operation made. Natively faces. Exact. Only offered for those operations. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="New Groups", EditCondition="IsNewGroupOperation()"))
	FPCGUtilsDynMeshSelectorOutputSettings NewGroupsOutput;

	/** InA's faces the Boolean cut and re-triangulated (their surface is unchanged, only their triangles). Natively faces. Exact. Enabling it records them in the layer whether or not Include Split Faces is on; Effected still takes them only with Include Split Faces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Split Faces"))
	FPCGUtilsDynMeshSelectorOutputSettings SplitFacesOutput;

	/** The edges the Boolean left open as a cut boundary (no Fill Holes, or a Trim). Natively edges. Exact. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Open Cut Edges"))
	FPCGUtilsDynMeshSelectorOutputSettings OpenCutEdgesOutput;

	/** The seam between InA's faces and InB's faces only (the part of the rim not touching hole fills or new groups). Natively edges. Exact. Not offered for single-mesh operations. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Seam", EditCondition="!IsSingleMeshOperation()"))
	FPCGUtilsDynMeshSelectorOutputSettings SeamOutput;

	/**
	 * Overlapping (and the legacy combined pin's Overlapping): in the Vertex domain also the off-rim corners of the
	 * faces touching the rim. Off selects only vertices on the rim. Edge selections keep the exact rim either way.
	 * Realize Selection must use the Vertex domain to preserve this choice when converting to points.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable,
		EditCondition="ShowIncludeAdjacentVertices()", EditConditionHides))
	bool bIncludeAdjacentVertices = false;

	/**
	 * Effected (and the legacy combined pin's Effected): also take in InA's faces that were cut and re-triangulated.
	 * Their surface is unchanged; only their triangles are. Off by default, because the extra vertices and edges get in
	 * the way of processing what the Boolean actually made.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowIncludeSplitFaces()", EditConditionHides))
	bool bIncludeSplitFaces = false;

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs read, written on every result while an
	 * output is enabled (or the legacy combined pin is on): 1 = a face from InB (cavity walls for Subtract), 2 = a face from
	 * InA with an edge the Boolean left open, 3 = a hole-fill face, 4 = a face of a new PolyGroup (New PolyGroup
	 * operations), 5 = a cut face of InA (written with Include Split Faces or the Split Faces output), 0 = every other face.
	 * None generates a name from this node's path (PCGUtils.Boolean.<path>). Select | By PolyGroup with this name and
	 * Group IDs 1 selects InB's faces. Reusing a name replaces that region.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowSelectionLayerName()", EditConditionHides))
	FName SelectionLayerName = NAME_None;

	/**
	 * Only on nodes made before 2026-12-08 with Output Selectors on: one Selector pin carrying one tagged Selector per
	 * enabled region (Overlapping, Effected) for every result. Untick to move to the named outputs: the Overlapping and
	 * Effected outputs this pin had enabled are turned on with the same tags, each on its own gold pin. Reconnect the
	 * wires that used the Selector pin (filtered by tag) to the matching named pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Combined Selector Pin (Legacy)", EditCondition="bOutputSelectors", EditConditionHides, HideEditConditionToggle))
	bool bOutputSelectors = false;

	/**
	 * Only on nodes saved with Output Selectors on before 2026-12-07. On DynMesh inputs the combined pin's Selectors keep
	 * the element IDs of each result (they select nothing after a move, and route only to that result), the pin is the
	 * plain Selector type, not the bound (gold) one. Builder inputs always use the layer. Untick for the layer-backed
	 * Selectors on a gold pin, or untick Combined Selector Pin (Legacy) for the named outputs.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Snapshot Selection Outputs (Legacy)", EditCondition="bLegacySnapshotSelectors", EditConditionHides, HideEditConditionToggle))
	bool bLegacySnapshotSelectors = false;

	/** Legacy combined pin: include the Overlapping Selector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Overlapping (Legacy)", EditCondition="bOutputSelectors", EditConditionHides))
	bool bOverlappingSelector = true;

	/** Legacy combined pin: tag of the Overlapping Selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Overlapping Tag (Legacy)", EditCondition="bOutputSelectors && bOverlappingSelector", EditConditionHides))
	FName OverlappingSelectorTag = TEXT("Overlapping");

	/** Legacy combined pin: include the Effected Selector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Effected (Legacy)", EditCondition="ShowEffectedSelector()", EditConditionHides))
	bool bEffectedSelector = true;

	/** Legacy combined pin: tag of the Effected Selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Effected Tag (Legacy)", EditCondition="ShowEffectedSelectorOptions()", EditConditionHides))
	FName EffectedSelectorTag = TEXT("Effected");

	/** The layer name in effect: Selection Layer Name, or the automatic name. */
	FName GetSelectionLayerName() const;

	/** False when the current operation and options add no geometry for the Effected selector to hold. */
	UFUNCTION()
	bool IsEffectedSelectorRelevant() const;

	/** Trim and New PolyGroup operations work on InA alone: no InB faces survive. */
	UFUNCTION()
	bool IsSingleMeshOperation() const;

	UFUNCTION()
	bool IsNewGroupOperation() const;

	UFUNCTION()
	bool ShowEffectedSelector() const { return bOutputSelectors && IsEffectedSelectorRelevant(); }

	UFUNCTION()
	bool ShowEffectedSelectorOptions() const { return ShowEffectedSelector() && bEffectedSelector; }

	UFUNCTION()
	bool ShowIncludeAdjacentVertices() const { return (bOutputSelectors && bOverlappingSelector) || OverlappingOutput.bEnabled; }

	UFUNCTION()
	bool ShowIncludeSplitFaces() const { return ShowEffectedSelectorOptions() || (EffectedOutput.bEnabled && IsEffectedSelectorRelevant()); }

	UFUNCTION()
	bool ShowSelectionLayerName() const { return bOutputSelectors || HasEnabledSelectorOutputs(); }

	/** The rules the named outputs and the legacy layer-backed combined pin use (public for tests). */
	FPCGUtilsDynMeshLayerRule MakeOverlappingRule() const;
	FPCGUtilsDynMeshLayerRule MakeEffectedRule() const;

	//~Begin UPCGUtilsDynMeshProcessBaseSettings interface
	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const override;
	virtual FName GetSelectorOutputLayerName() const override { return GetSelectionLayerName(); }
	//~End UPCGUtilsDynMeshProcessBaseSettings interface

#if WITH_EDITOR
	/** Unticking Combined Selector Pin (Legacy) moves its enabled regions to the named outputs. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	/** Pairing Mode (Legacy) adds or removes the Mode override pin. */
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

protected:
	virtual FName GetMainOutputPinLabel() const override
	{
		return bSeparateOperandContributions
			? PCGDynMeshBooleanConstants::OutputContributionPinA
			: Super::GetMainOutputPinLabel();
	}
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual void EmitAdditionalOutputs(FPCGContext* Context) const override;
	virtual void AddProcessOperationToCrc(FArchiveCrc32& Ar) const override;
#if WITH_EDITOR
	/** Mode is an override pin only while Pairing Mode (Legacy) is on: the current rules ignore it. */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
};
