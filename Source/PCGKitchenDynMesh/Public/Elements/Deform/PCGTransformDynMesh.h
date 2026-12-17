// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Types/PCGUtilsDynMeshInlineTransform.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGTransformDynMesh.generated.h"

/**
 * The frame a mesh transform is expressed in, as DynMesh | Mirror, DynMesh | Array and the Modifier nodes use it.
 * DynMesh | Transform used it until 2026-12-14; it now has Pivot and Orientation, and only reads this from nodes saved
 * before then (FPCGUtilsDynMeshTransformOperation::SetLegacySpace has the mapping).
 */
UENUM()
enum class EPCGUtilsDynMeshTransformSpace : uint8
{
	/**
	 * The mesh's own coordinates, which for DynMesh data means target-actor-local space (the module default).
	 * A scale here pushes vertices away from the actor origin.
	 */
	ActorLocal,

	/** World coordinates. The mesh is converted to world, transformed, and converted back. */
	World,

	/**
	 * The mesh's own bounding-box centre. A scale here grows the mesh where it stands instead of pushing it
	 * away from the actor origin.
	 */
	DynMeshLocal,

	/**
	 * The frame the Builder recorded when it placed its content - a primitive's own pivot after fitting and
	 * alignment. This is the one that lets a column be two Box Builders rather than four: transform and scale
	 * each one about its own placement to get a wider slab at the top and bottom.
	 *
	 * Only concrete in deferred (Builder) mode. Immediate DynMesh data carries no such record, so this falls
	 * back to DynMesh Local - the mesh's own bounds centre - which is the closest honest equivalent.
	 */
	BuilderLocal
};

/**
 * The reusable Transform algorithm, independent of PCG element execution.
 *
 * This one object services both execution modes: the immediate executor runs it against realized DynMesh data,
 * and a deferred Builder decorator stores it and runs it per seed when the chain is materialized. It captures
 * every setting it needs at construction and never reaches back into a PCG context for them. Offset, Rotation and
 * Scale are captured as shorthands and read per mesh when it runs: a constant is its own value, an @Data shorthand is
 * read from that mesh's @Data (which a Builder does not have, so the node refuses Builders in @Data mode).
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	FPCGUtilsDynMeshTransformOperation();

	FPCGUtilsInputShorthandVector Offset;
	FPCGUtilsInputShorthandRotator Rotation;
	FPCGUtilsInputShorthandVector Scale;

	/** Where rotation and scale are centred, and which way the axes point: the shared inline-transform settings. */
	EPCGUtilsDynMeshTransformPivot Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;
	FVector PivotAnchor = FVector(0.5);
	EPCGUtilsDynMeshTransformOrientation Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;
	EPCGUtilsDynMeshTangentReference TangentReference = EPCGUtilsDynMeshTangentReference::Up;

	/**
	 * Fold offset, rotation, scale and the frame into one FTransform even where that is not exact (a non-uniform scale
	 * in a turned frame), as the node did while it had Space. See UPCGTransformDynMeshSettings::bLegacySingleTransform.
	 */
	bool bLegacySingleTransform = false;

	/** Whole-mesh application only; Geometry Script's selection overload has no equivalent option. */
	bool bFixOrientationForNegativeScale = true;

	/** Recompute normals on triangles touching a moved vertex. Whole-mesh transforms handle normals natively. */
	bool bRecomputeSelectionNormals = true;

	/** Sets Offset, Rotation and Scale to the constants that make up Transform. */
	void SetConstantTransform(const FTransform& Transform);

	/**
	 * Sets Pivot, Pivot Anchor, Orientation and bLegacySingleTransform to what Space meant before 2026-12-14:
	 * Actor Local = Actor Local Origin + Actor Local; DynMesh Local = DynMesh Bounds (anchor 0.5) + Actor Local;
	 * World = World Origin + World, as one transform; Builder Local = Builder Local Origin + Builder Local, as one transform.
	 */
	void SetLegacySpace(EPCGUtilsDynMeshTransformSpace Space);

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

	/**
	 * Transform blended from identity by Weight: translation and scale lerped (from zero and one), rotation slerped from
	 * identity along its shortest arc. 0 is identity, 1 is Transform; other weights extrapolate (no clamp), so a weight of
	 * 2 moves, turns and scales twice as far, and a negative weight goes the other way.
	 */
	static FTransform BlendFromIdentity(const FTransform& Transform, double Weight);
};

/**
 * Moves, turns and scales a DynMesh, or just the vertices covered by a DynMesh Selection / Selector.
 *
 * Offset, Rotation and Scale are separate settings, each a constant or a value read per input from @Data. They are
 * applied about Pivot along Orientation, the same pivot and orientation settings the Inline Transform has.
 *
 * Topology preserving, so an active Builder selection stays valid across this node and is deliberately
 * preserved rather than cleared. Connecting a DynMesh Builder to the input makes this node defer: it emits a
 * Builder describing the transform instead of touching any geometry.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Deform", meta=(Keywords="DynMesh mesh selection selector transform move offset rotate scale pivot orientation"))
class PCGKITCHENDYNMESH_API UPCGTransformDynMeshSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGTransformDynMeshSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("TransformDynMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

	/**
	 * Movement along the Orientation axes, in mesh units. Default constant (0, 0, 0).
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a Vector, or a number (Integer32, Integer64,
	 * Float or Double) used on all three axes (default attribute 'TransformOffset'). The attribute is required on every
	 * input in that mode: an input without it, or with another type, fails with an error and is skipped; the constant is
	 * never a fallback. Builder inputs are refused in @Data mode, because a Builder has no @Data until it is realized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandVector Offset;

	/**
	 * Rotation about the Pivot: Roll about X, Pitch about Y, Yaw about Z of the Orientation frame, in degrees, applied
	 * after Scale and before Offset. Default constant (0, 0, 0).
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a Rotator (default attribute
	 * 'TransformRotation'). Required on every input in that mode; the constant is never a fallback. Builder inputs are
	 * refused in @Data mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandRotator Rotation;

	/**
	 * Scale about the Pivot along the Orientation axes. 1 leaves an axis as it is; negative mirrors it. Default constant
	 * (1, 1, 1).
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a Vector, or a number (Integer32, Integer64,
	 * Float or Double) used on all three axes (default attribute 'TransformScale'). Required on every input in that mode;
	 * the constant is never a fallback. Builder inputs are refused in @Data mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandVector Scale;

	/**
	 * Where Rotation and Scale are centred. Actor Local Origin by default, so a Scale pushes the mesh away from the actor
	 * origin; DynMesh Bounds or Builder Local Origin scale it where it stands. With a selection, Median Point, Selection
	 * Bounds and Individual Origins are measured from the selected vertices; without one, from the whole mesh (Individual
	 * Origins: each connected island about its own bounds).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshTransformPivot Pivot = EPCGUtilsDynMeshTransformPivot::ActorOrigin;

	/**
	 * For Selection Bounds, Individual Origins and DynMesh Bounds: where in the box the pivot sits, per Orientation axis, 0
	 * at the minimum and 1 at the maximum. 0.5 on every axis (default) is the centre; (0.5, 0.5, 0) is the middle of the
	 * bottom. Values outside 0..1 place the pivot outside the box.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="Pivot == EPCGUtilsDynMeshTransformPivot::SelectionBounds || Pivot == EPCGUtilsDynMeshTransformPivot::IndividualOrigins || Pivot == EPCGUtilsDynMeshTransformPivot::MeshBounds", EditConditionHides))
	FVector PivotAnchor = FVector(0.5);

	/**
	 * Which way X, Y and Z point for Offset, Rotation, Scale and the bounds Pivot Anchor is measured in. Actor Local by
	 * default. Builder Local turns with each seed in a Builder chain. Normal and Individual Normals need faces to read a
	 * normal from: where there is none (a closed mesh with no selection) the node warns and uses Actor Local axes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshTransformOrientation Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;

	/** Normal orientations: which way X (sideways) points. Up (default), Forward, or Radial (outward from the mesh centre). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="Orientation == EPCGUtilsDynMeshTransformOrientation::Normal || Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals", EditConditionHides))
	EPCGUtilsDynMeshTangentReference TangentReference = EPCGUtilsDynMeshTangentReference::Up;

	/**
	 * Flips triangle orientation when the Scale mirrors the mesh (an odd number of negative axes), so the mesh does not
	 * end up inside out. Whole-mesh transforms only.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bFixOrientationForNegativeScale = true;

	/**
	 * When only part of the mesh is transformed, recompute normals for the triangles touching a moved vertex,
	 * leaving the rest of the mesh's shading untouched. Has no effect on a whole-mesh transform, which already
	 * carries normals through natively.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bRecomputeSelectionNormals = true;

	/**
	 * Only on nodes saved before 2026-12-14 with Space set to World or Builder Local. Offset, Rotation, Scale and the frame
	 * are folded into one transform, as the node did then. The result differs from the current one only in a turned or
	 * unevenly scaled frame (a rotated actor for World, a rotated or unevenly scaled seed for Builder Local): there a
	 * non-uniform Scale acts along the mesh's own axes instead of the Orientation axes. Untick to scale exactly along
	 * Orientation. New nodes never have it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Single Transform (Legacy)", EditCondition="bLegacySingleTransform", EditConditionHides, HideEditConditionToggle))
	bool bLegacySingleTransform = false;

	/**
	 * Varies how much of the transform each vertex gets. Each moved vertex is transformed by Offset, Rotation and Scale
	 * blended from identity by its weight (offset and scale lerped, rotation slerped, about the same Pivot): 0 leaves it
	 * where it is, 1 gives the full transform. The weight is an amount of 1 combined by Apply Mode with the vertex's value
	 * (Multiply: the value itself), with no clamp, so 2 extrapolates. Only moved (selected) vertices are evaluated. Off
	 * by default. With it on, normals of the touched triangles are recomputed and Fix Orientation For Negative Scale is
	 * not applied (orientation can differ per vertex). A Painter source refuses Builder inputs. See
	 * Docs/PCGUtilsDynMesh/VertexValueModifier.md.
	 */
	// Not exposed in the first Fab release (2026-12-12, too experimental): not shown and no override pins. The feature
	// is intact: a node saved with Vertex Scale on keeps applying it, and C++ can still set it. To expose it again,
	// restore UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable)).
	UPROPERTY()
	FPCGUtilsDynMeshVertexScaleModifier VertexScale;

	/** The single transform this node held before 2026-12-14. Read once in PostLoad; never saved again. */
	UPROPERTY()
	FTransform Transform_DEPRECATED;

	/** The frame Transform was in before 2026-12-14. Read once in PostLoad; never saved again. */
	UPROPERTY()
	EPCGUtilsDynMeshTransformSpace Space_DEPRECATED = EPCGUtilsDynMeshTransformSpace::ActorLocal;

	virtual void PostLoad() override;

	/**
	 * What PostLoad applies to a node saved before FPCGUtilsCustomVersion::TransformDynMeshShorthands: InTransform becomes
	 * the Offset, Rotation and Scale constants (all three set to Constant), and InSpace becomes the Pivot, Orientation and
	 * Single Transform (Legacy) that give the same result (FPCGUtilsDynMeshTransformOperation::SetLegacySpace).
	 */
	void ApplyLegacyTransformLoad(const FTransform& InTransform, EPCGUtilsDynMeshTransformSpace InSpace);

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(
		FPCGContext* InContext) const override;

	/**
	 * Fully implemented through CreateProcessOperation, so it is safe to expose the Builder contract; except while Vertex
	 * Scale reads a Painter, which a Builder chain does not keep, or while Offset, Rotation or Scale is read from @Data,
	 * which a Builder does not have until it is realized.
	 */
	virtual bool SupportsDeferredBuilderProcessing() const override
	{
		return !UsesVertexScalePainter() && Offset.IsConstant() && Rotation.IsConstant() && Scale.IsConstant();
	}
	virtual FText GetBuilderInputRejectionReason() const override;

	/** Opts in to a per-vertex blend weight: the base adds the Painter pin, refuses Builders and resolves it. */
	virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const override { return &VertexScale; }

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor verbatim: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGTransformDynMeshElement : public FPCGUtilsDynMeshProcessBaseElement
{
};
