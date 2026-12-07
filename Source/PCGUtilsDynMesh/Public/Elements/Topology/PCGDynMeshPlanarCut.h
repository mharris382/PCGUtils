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
	 * Adds one Selector output carrying one Selector per enabled category (Cut, Fill), tagged with the category, for
	 * every result mesh at once. Filter by category tag before connecting to a process Selector input. Works on DynMeshes
	 * and in Builder chains alike: the node writes the regions to a named PolyGroup layer on the mesh (Selection Layer
	 * Name) and the Selectors read it, so they still pick the cut after a later Transform. Remesh and other nodes that
	 * regenerate PolyGroup layers lose it. Not overridable: it changes the node's pins.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs")
	bool bOutputSelectors = false;

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs are read from. Written while Output
	 * Selectors is on, on every result: 1 = a cap face (Fill), 2 = a kept face with an edge the cut left open, 0 = every
	 * other face. The Cut outline is read from it as the edges between a cap face and any other face, plus the open edges
	 * of faces marked 2. None generates a name from this node's path (PCGUtils.PlanarCut.<path>). Select | By PolyGroup
	 * with this name and Group IDs 1 selects the cap. Reusing a name replaces that region.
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
	 * Select the cut itself: the edges the plane left on the mesh (the outline of the cross section), their
	 * vertices, and the faces touching them. In the Edge domain this is exactly the cross-section outline, ready
	 * for Selection To Paths.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors", EditConditionHides))
	bool bCutSelector = true;

	/** Tag added to each cut selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="bOutputSelectors && bCutSelector", EditConditionHides))
	FName CutSelectorTag = TEXT("Cut");

	/**
	 * Select the cap: the faces that fill the cut, with their edges and vertices. Hidden, and not output, when
	 * Fill Holes is off, because the cut then has no cap.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowFillSelector()", EditConditionHides))
	bool bFillSelector = true;

	/** Tag added to each fill selector. None omits the category tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Selection Outputs", meta=(PCG_Overridable, EditCondition="ShowFillSelectorTag()", EditConditionHides))
	FName FillSelectorTag = TEXT("Fill");

	UFUNCTION()
	bool ShowFillSelector() const { return bOutputSelectors && Options.bFillHoles; }

	UFUNCTION()
	bool ShowFillSelectorTag() const { return ShowFillSelector() && bFillSelector; }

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
