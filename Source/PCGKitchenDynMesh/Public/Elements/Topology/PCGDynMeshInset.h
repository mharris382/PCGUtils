// Copyright Max Harris

#pragma once

#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "GeometryScript/MeshModelingFunctions.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"

#include "PCGDynMeshInset.generated.h"

/**
 * Inset/outset with the inner face region available for the next operation.
 *
 * Distance is an input shorthand: a constant, or one value per input read from that input's @Data domain. The
 * Geometry Script options this node used to hold as one struct are flattened into individual settings; their
 * override pins keep the labels they had. Assets saved before FPCGUtilsCustomVersion::InputShorthands are
 * migrated in PostLoad.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh selection selector inset faces"))
class PCGKITCHENDYNMESH_API UPCGDynMeshInsetSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshInsetSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshInset"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif

	/**
	 * How far the border moves inward. Positive insets; negative outsets.
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a number (Integer32, Integer64, Float or
	 * Double). The @Data. prefix is optional on DynMesh data. The attribute is required on every input: an input
	 * without it, or with a non-numeric value, fails with an error and is skipped; the constant is never used as a
	 * fallback. Builder inputs are refused in @Data mode, because a Builder has no @Data until it is realized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDouble Distance;

	/** Project the inset border back onto the original surface. Inset only; ignored when outsetting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bReproject = true;

	/** Move only the border vertices, leaving the region's interior vertices in place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bBoundaryOnly = false;

	/** Smooths the interior of the region after the border moves. 0 leaves it as is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float Softness = 0.0f;

	/** Area correction applied while solving the interior. 1 keeps the default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float AreaScale = 1.0f;

	/** Inset the selection as one region, or each connected area / polygon separately. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EGeometryScriptPolyOperationArea AreaMode = EGeometryScriptPolyOperationArea::EntireSelection;

	/** PolyGroup assignment for the inner faces. Shared result grouping, when enabled, overrides this for the result region. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FGeometryScriptMeshEditPolygroupOptions GroupOptions;

	/** UV scale applied to the new border faces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float UVScale = 1.0f;

	/**
	 * Varies Distance per vertex: each inner vertex moves the fraction (Distance combined with its source vertex's value
	 * by Apply Mode) / Distance of the way from where it started to where the uniform inset put it (Multiply: the value).
	 * The inset runs at the full Distance and each inner vertex is then moved back toward its source along that chord.
	 * Weight 0 leaves the vertex on its source: the zero-width ring there is welded shut, so the result has no degenerate
	 * faces (an area whose weld fails is skipped, with a warning). Weights outside 0..1 extrapolate along the chord and can
	 * fold faces. Only the selected faces' vertices are evaluated. Off by default. A Painter source refuses Builders. See
	 * Docs/PCGUtilsDynMesh/VertexValueModifier.md.
	 */
	// Not exposed in the first Fab release (2026-12-12, too experimental): not shown and no override pins. The feature
	// is intact: a node saved with Vertex Scale on keeps applying it, and C++ can still set it. To expose it again,
	// restore UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable)).
	UPROPERTY()
	FPCGUtilsDynMeshVertexScaleModifier VertexScale;

	// No longer offered (2026-12-12): the named Selection Outputs give each region its own pin. The row only shows on a
	// node saved with another value than Cap / Inner Faces, so that graph keeps its result and can be set back.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay,
		meta=(EditCondition="ResultRegion != EPCGUtilsDynMeshFaceRegionResult::Faces", EditConditionHides))
	EPCGUtilsDynMeshFaceRegionResult ResultRegion = EPCGUtilsDynMeshFaceRegionResult::Faces;

	/** The inner faces: the selected faces after their border moved in (region value 1). What Iterations feeds back. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Inner"))
	FPCGUtilsDynMeshSelectorOutputSettings InnerOutput;

	/** The ring: the new faces between the old border and the inset one (region value 2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Ring"))
	FPCGUtilsDynMeshSelectorOutputSettings RingOutput;

	/** The inset border: the edges between the inner faces and the ring. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Inner Loop"))
	FPCGUtilsDynMeshSelectorOutputSettings InnerLoopOutput;

	/** The original border: the edges between the ring and the faces round it, plus the ring's open edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Outer Loop"))
	FPCGUtilsDynMeshSelectorOutputSettings OuterLoopOutput;

	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const override;
	virtual FName GetIterationFeedbackOutput() const override { return TEXT("Inner"); }
	virtual bool SupportsInlineTransform() const override { return true; }

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Face;
		return true;
	}

	/** A Builder carries no @Data until realized, so @Data-driven Distance only runs on realized meshes; a Vertex Scale Painter is refused by the base. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return Distance.IsConstant() && Super::SupportsDeferredBuilderProcessing(); }
	virtual FText GetBuilderInputRejectionReason() const override;

	/** Opts in to per-vertex Distance: the base adds the Painter pin, refuses Builders and resolves it. */
	virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const override { return &VertexScale; }

	virtual void PostLoad() override;

	/** Each island of the mesh is inset on its own, several at once; islands with nothing selected are skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshOptimizationSettings Optimizations = FPCGUtilsDynMeshOptimizationSettings::WithoutLimit();

	virtual const FPCGUtilsDynMeshOptimizationSettings* GetOptimizationSettings() const override { return &Optimizations; }

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* Context) const override;

private:
	/** The Geometry Script options struct this node held before Distance became a shorthand. Read once in PostLoad. */
	UPROPERTY()
	FGeometryScriptMeshInsetOutsetFacesOptions Options_DEPRECATED;
};
