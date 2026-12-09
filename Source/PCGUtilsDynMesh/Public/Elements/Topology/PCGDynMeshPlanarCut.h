// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/PrimitiveBuilder/PCGUtilsPrimitiveFittingDetails.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "GeometryScript/MeshBooleanFunctions.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGDynMeshPlanarCut.generated.h"

/** Removes one side of a DynMesh or selected region with an infinite plane. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh Planar Plane Cut Trim Slice Bounds Alignment Padding"))
class PCGUTILSDYNMESH_API UPCGDynMeshPlanarCutSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPlanarCut"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsPlaneTransformMode TransformMode = EPCGUtilsPlaneTransformMode::Explicit;

	/** Cutting frame in DynMesh local space. Its Z axis is the plane normal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="TransformMode == EPCGUtilsPlaneTransformMode::Explicit", EditConditionHides))
	FTransform PlaneTransform = FTransform::Identity;

	/** Places the plane origin relative to the target's padded local bounds; Local Transform sets final offset/orientation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="TransformMode == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides, ShowOnlyInnerProperties))
	FPCGUtilsBoundsRelativeTransformDetails BoundsPlacement;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptMeshPlaneCutOptions Options;

	/**
	 * Named Selection Outputs (2026-12-08): each enabled output adds its own pin carrying one bound Selector for every
	 * result (DynMesh or Builder). The node writes a region layer on the result (Selection Layer Name) and each Selector
	 * is a rule over it, so it still picks the cut after a later Transform. Remesh and other nodes that regenerate
	 * PolyGroup layers lose it.
	 */
	/** The cut itself: the edges the plane left on the mesh (the cross-section outline). Natively edges, ready for Selection To Paths; vertices are their ends, faces those either side. Exact: the old Cut selector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Cut"))
	FPCGUtilsDynMeshSelectorOutputSettings CutOutput;

	/** The cap: the faces that fill the cut. Natively faces. Exact: the old Fill selector. Only offered with Fill Holes on (otherwise there is no cap). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Fill", EditCondition="IsFillAvailable()"))
	FPCGUtilsDynMeshSelectorOutputSettings FillOutput;

	/** The kept side: every face that is not cap (including faces the Selector kept out of the cut). Natively faces. Exact. The removed side cannot be selected: it no longer exists. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(DisplayName="Kept Faces"))
	FPCGUtilsDynMeshSelectorOutputSettings KeptFacesOutput;

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs read, written on every result while an
	 * output is enabled (or the legacy combined pin is on): 1 = a cap face (Fill), 2 = a kept face with an edge the cut
	 * left open, 0 = every other face. The Cut outline is read from it as the edges between a cap face and any other face,
	 * plus the open edges of faces marked 2. None generates a name from this node's path (PCGUtils.PlanarCut.<path>).
	 * Select | By PolyGroup with this name and Group IDs 1 selects the cap. Reusing a name replaces that region.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowSelectionLayerName()", EditConditionHides))
	FName SelectionLayerName = NAME_None;

	/**
	 * Only on nodes made before 2026-12-08 with Output Selectors on: one Selector pin carrying one tagged Selector per
	 * enabled category (Cut, Fill) for every result. Untick to move to the named outputs: the Cut and Fill outputs this pin
	 * had enabled are turned on with the same tags, each on its own gold pin. Reconnect the wires that used the Selector
	 * pin (filtered by tag) to the matching named pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Combined Selector Pin (Legacy)", EditCondition="bOutputSelectors", EditConditionHides, HideEditConditionToggle))
	bool bOutputSelectors = false;

	/**
	 * Only on nodes saved with Output Selectors on before 2026-12-07. On DynMesh inputs the combined pin's Selectors keep
	 * the element IDs of each result (they select nothing after a move, and route only to that result), and the pin is the
	 * plain Selector type, not the bound (gold) one. Builder inputs always use the layer. Untick for the layer-backed
	 * Selectors on a gold pin, or untick Combined Selector Pin (Legacy) for the named outputs.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Snapshot Selection Outputs (Legacy)", EditCondition="bLegacySnapshotSelectors", EditConditionHides, HideEditConditionToggle))
	bool bLegacySnapshotSelectors = false;

	/** The layer name in effect: Selection Layer Name, or the automatic name. */
	FName GetSelectionLayerName() const;

	/** Legacy combined pin: include the Cut Selector. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Cut (Legacy)", EditCondition="bOutputSelectors", EditConditionHides))
	bool bCutSelector = true;

	/** Legacy combined pin: tag of the Cut Selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Cut Tag (Legacy)", EditCondition="bOutputSelectors && bCutSelector", EditConditionHides))
	FName CutSelectorTag = TEXT("Cut");

	/** Legacy combined pin: include the Fill Selector (Fill Holes on only). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Fill (Legacy)", EditCondition="ShowFillSelector()", EditConditionHides))
	bool bFillSelector = true;

	/** Legacy combined pin: tag of the Fill Selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated", meta=(PCG_Overridable, DisplayName="Combined Pin: Fill Tag (Legacy)", EditCondition="ShowFillSelectorTag()", EditConditionHides))
	FName FillSelectorTag = TEXT("Fill");

	UFUNCTION()
	bool ShowFillSelector() const { return bOutputSelectors && Options.bFillHoles; }

	UFUNCTION()
	bool ShowFillSelectorTag() const { return ShowFillSelector() && bFillSelector; }

	UFUNCTION()
	bool IsFillAvailable() const { return Options.bFillHoles; }

	UFUNCTION()
	bool ShowSelectionLayerName() const { return bOutputSelectors || HasEnabledSelectorOutputs(); }

	/** The rules the named outputs and the legacy layer-backed combined pin use (public for tests). */
	static FPCGUtilsDynMeshLayerRule MakeCutRule();
	static FPCGUtilsDynMeshLayerRule MakeFillRule();

	//~Begin UPCGUtilsDynMeshProcessBaseSettings interface
	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const override;
	virtual FName GetSelectorOutputLayerName() const override { return GetSelectionLayerName(); }
	//~End UPCGUtilsDynMeshProcessBaseSettings interface

#if WITH_EDITOR
	/** Unticking Combined Selector Pin (Legacy) moves its enabled categories to the named outputs. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mesh Stats", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* Context) const override;
	/** Selection Outputs are read from a layer the operation writes, so they work in Builders too. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;
	virtual void PostLoad() override;

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual void EmitAdditionalOutputs(FPCGContext* Context) const override;
	virtual FPCGElementPtr CreateElement() const override;
	virtual void AddProcessOperationToCrc(FArchiveCrc32& Ar) const override;
};

class PCGUTILSDYNMESH_API FPCGDynMeshPlanarCutElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};
