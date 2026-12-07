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
	 * Adds one Selector output carrying one Selector per enabled region (Overlapping, Effected), tagged with the category,
	 * for every result mesh at once. Filter by category tag before connecting to a process Selector input. Works on
	 * DynMeshes and in Builder chains alike: the Boolean writes the regions to a named PolyGroup layer on the result
	 * (Selection Layer Name) and the Selectors read it, so they still pick the rim after a later Transform. Remesh and
	 * other nodes that regenerate PolyGroup layers lose it; a weld keeps one face's value where faces merge.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs")
	bool bOutputSelectors = false;

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs are read from, written on every result
	 * while Output Selectors is on: 1 = a face from InB (cavity walls for Subtract), 2 = a face from InA with an edge the
	 * Boolean left open, 3 = a hole-fill face, 4 = a face of a new PolyGroup (New PolyGroup operations), 5 = a cut face of
	 * InA (Include Split Faces), 0 = every other face. Overlapping is read as the edges between faces of different origin
	 * (InA, InB, fill, new group) plus the open edges of faces marked 2; Effected as faces 1, 3, 4 and 5. A sequential fold
	 * adds to the layer, so the regions of every operand are kept. None generates a name from this node's path
	 * (PCGUtils.Boolean.<path>). Select | By PolyGroup with this name and Group IDs 1 selects InB's faces. Reusing a name
	 * replaces that region.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors", EditConditionHides))
	FName SelectionLayerName = NAME_None;

	/**
	 * Only on nodes saved with Output Selectors on before 2026-12-07. On DynMesh inputs the Selectors keep the element IDs
	 * of each result (they select nothing after a move, and route only to that result), and no layer is written. Builder
	 * inputs always use the layer. Untick for the layer-backed Selectors.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Snapshot Selection Outputs (Legacy)", EditCondition="bLegacySnapshotSelectors", EditConditionHides, HideEditConditionToggle))
	bool bLegacySnapshotSelectors = false;

	/** The layer name in effect: Selection Layer Name, or the automatic name. */
	FName GetSelectionLayerName() const;

	/**
	 * Select the intersection rim: the edges where the two operands meet, their vertices, and incident faces.
	 * Edges the Boolean only inserted to re-triangulate the cut faces are not part of it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors", EditConditionHides))
	bool bOverlappingSelector = true;

	/** In vertex selections, also include off-rim corners of triangles touching the intersection rim.
	 * Off selects only vertices on the rim. Edge selections keep the exact rim in either case.
	 * Realize Selection must use the Vertex domain to preserve this choice when converting to points.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable,
		EditCondition="bOutputSelectors && bOverlappingSelector", EditConditionHides))
	bool bIncludeAdjacentVertices = false;

	/** Tag added to each overlapping selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors && bOverlappingSelector", EditConditionHides))
	FName OverlappingSelectorTag = TEXT("Overlapping");

	/**
	 * Select the geometry the operation added: faces that came from InB (for Subtract, the cavity walls), hole-fill
	 * faces, the faces of a New PolyGroup operation's new groups, and the rim. Deleted geometry cannot be selected.
	 * Hidden, and not output, when the operation adds nothing: a Trim that does not fill holes, where it would only
	 * repeat the Overlapping selector.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowEffectedSelector()", EditConditionHides))
	bool bEffectedSelector = true;

	/**
	 * Also put InA's faces that were cut and re-triangulated in the Effected selector. Their surface is unchanged;
	 * only their triangles are. Off by default, because the extra vertices and edges get in the way of processing
	 * what the Boolean actually made.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowEffectedSelectorOptions()", EditConditionHides))
	bool bIncludeSplitFaces = false;

	/** Tag added to each effected selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowEffectedSelectorOptions()", EditConditionHides))
	FName EffectedSelectorTag = TEXT("Effected");

	/** False when the current operation and options add no geometry for the Effected selector to hold. */
	bool IsEffectedSelectorRelevant() const;

	UFUNCTION()
	bool ShowEffectedSelector() const { return bOutputSelectors && IsEffectedSelectorRelevant(); }

	UFUNCTION()
	bool ShowEffectedSelectorOptions() const { return ShowEffectedSelector() && bEffectedSelector; }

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
};
