// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGSplineStruct.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "Types/PCGUtilsDynMeshInlineTransform.h"
#include "PCGDynMeshArray.generated.h"

namespace PCGDynMeshArrayConstants
{
	inline const FName PointsInputPin = TEXT("Points");
	inline const FName SplineInputPin = TEXT("Spline");
	inline const FName BoundsInputPin = TEXT("Bounds");
}

UENUM()
enum class EPCGUtilsDynMeshArrayMode : uint8
{
	/** Blender-style fixed count using Relative Offset and the cumulative Copy Transform. Count includes the source copy. */
	Count,
	/** Adds one copy at every supplied point transform, like an object-offset placement list. */
	Points,
	/** Adds regularly spaced, tangent-oriented copies along one PCG spline. */
	Spline,
	/** Adds as many translated copies as fit inside one oriented point bound. */
	FitBounds
};

/** A value snapshot of one oriented PCG point bound; safe to retain in a deferred Builder operation. */
struct FPCGUtilsDynMeshArrayBounds
{
	bool bIsSet = false;
	FTransform WorldTransform = FTransform::Identity;
	FVector LocalMin = FVector::ZeroVector;
	FVector LocalMax = FVector::ZeroVector;
};

/**
 * Blender-style Array modifier for DynMesh and deferred Builder pipelines.
 *
 * Every added copy preserves mesh overlays, material IDs, PolyGroups, weight layers, and the source material
 * list. Selection input arrays only the selected triangle region and welds the combined result back afterward.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh selection selector array duplicate repeat copies builder modifier points spline curve bounds fit"))
class PCGKITCHENDYNMESH_API UPCGDynMeshArraySettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	UPCGDynMeshArraySettings();

	virtual void PostLoad() override;

	/**
	 * Load fix for nodes saved before FPCGUtilsCustomVersion::ArrayInlineTransform. Their Constant Offset (a translation
	 * in Space) moves into Copy Transform's Offset with the Orientation matching Space, so the mesh is the same, and
	 * Constant Offset is cleared. Skipped when Constant Offset is zero or Copy Transform's Offset is already set (authored
	 * since, eg a node pasted into an older package), and when the node's Constant Offset or Space override pin is wired: an override of
	 * Constant Offset replaced the saved value, and an overridden Space would no longer match the Orientation, so such
	 * nodes keep using Constant Offset, which still works. Public for tests. Returns true when anything changed.
	 */
	bool ApplyLegacyConstantOffsetLoad(bool bConstantOffsetOverrideWired, bool bSpaceOverrideWired);

	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshArray"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshArrayMode Mode = EPCGUtilsDynMeshArrayMode::Count;

	/** Total number of copies in Count mode, including the unchanged source copy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="1", EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Count", EditConditionHides))
	int32 Count = 2;

	/**
	 * Translation per copy as a component-wise multiple of the bounds size measured in Space, matching Blender Relative
	 * Offset: (0, 0, 1) puts each copy on top of the one before. While Copy Transform does not scale, the size is the
	 * source's. While it scales (Count mode), each step is measured on the copy before it, so copies stay end to end as
	 * they shrink or grow: the new copy's Min corner (Max for a negative offset) lands Relative Offset x the previous
	 * copy's size from the previous copy's corner. Added to Copy Transform's Offset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Count || Mode==EPCGUtilsDynMeshArrayMode::FitBounds", EditConditionHides))
	FVector RelativeOffset = FVector(1.0, 0.0, 0.0);

	/**
	 * Move, turn and scale applied once per copy, cumulatively: copy k (copy 0 is the unchanged source) is copy k - 1
	 * scaled, then turned, about Pivot along Orientation, then moved by Offset along Orientation, then moved by Relative
	 * Offset. So everything compounds: with Scale 0.8 the second copy is 0.8 of the first, which is 0.8 of the source, and
	 * a Rotation of 15 turns each copy 15 more than the one before.
	 *
	 * Pivot defaults to Selection Bounds at anchor 0.5: the centre of each copy's own bounding box (the transform runs on
	 * that copy alone, so Median Point, Selection Bounds, DynMesh Bounds and Individual Origins all measure the copy being
	 * made, never the whole result). An upward Offset with a Scale below 1 therefore gives concentric, shrinking copies
	 * stacked along the axis, evenly spaced. Anchor (0.5, 0.5, 0) scales each copy about its own bottom instead. A fixed
	 * pivot (Builder Local Origin, Actor Local Origin, World Origin) gives Blender's Object Offset spiral, where the spacing
	 * shrinks and turns too. Orientation defaults to Builder Local, as Space does.
	 *
	 * Fit Bounds mode uses only Offset (with Relative Offset) for its step; Rotation and Scale are ignored there with a
	 * warning. A copy that turns or scales has its normals recomputed; tangents are not updated. A negative Scale product
	 * mirrors the copy and keeps its faces pointing outward.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Count || Mode==EPCGUtilsDynMeshArrayMode::FitBounds", EditConditionHides))
	FPCGUtilsDynMeshInlineTransform CopyTransform;

	/**
	 * Legacy translation per copy in Unreal units, expressed in Space, added to Relative Offset and Copy Transform's Offset.
	 * Use Copy Transform's Offset instead. Nodes saved before Copy Transform existed have this value moved there when they
	 * load, unless its override pin (ConstantOffset) is wired; it keeps working so such overrides still apply.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(DisplayName="Constant Offset (Legacy)", EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Count || Mode==EPCGUtilsDynMeshArrayMode::FitBounds", EditConditionHides))
	FVector ConstantOffset = FVector::ZeroVector;

	/**
	 * Coordinate frame for Relative Offset (and the legacy Constant Offset) in Count and Fit Bounds, and for the source
	 * pivot used by Point and Spline placement. Copy Transform has its own Orientation and Pivot.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;

	/** Retains the source at its current transform in addition to Point or Spline placements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Points || Mode==EPCGUtilsDynMeshArrayMode::Spline", EditConditionHides))
	bool bKeepOriginal = false;

	/** Distance between spline copies. Must be greater than zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0.001", Units="cm", EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Spline", EditConditionHides))
	double SplineSpacing = 100.0;

	/** Redistributes the spline copies so the first and last land exactly at the spline endpoints. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Spline", EditConditionHides))
	bool bFitSplineSpacing = false;

	/** Applies spline scale to placed copies. Rotation/roll always orient each copy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::Spline", EditConditionHides))
	bool bUseSplineScale = false;

	/** In Bounds mode, enlarges the computed step so the last copy touches the opposite usable bound exactly. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshArrayMode::FitBounds", EditConditionHides))
	bool bFitBoundsPerfectly = false;

	/** Safety ceiling for generated copies in every mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="1"))
	int32 MaxCopies = 10000;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshArrayElement : public FPCGUtilsDynMeshProcessBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshArrayOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	bool bIsValid = true;
	EPCGUtilsDynMeshArrayMode Mode = EPCGUtilsDynMeshArrayMode::Count;
	int32 Count = 2;
	FVector ConstantOffset = FVector::ZeroVector;
	FVector RelativeOffset = FVector(1.0, 0.0, 0.0);
	/** Count and Fit Bounds: the per-copy transform (see UPCGDynMeshArraySettings::CopyTransform). Disabled = identity. */
	FPCGUtilsDynMeshInlineTransform CopyTransform;
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	bool bKeepOriginal = false;
	double SplineSpacing = 100.0;
	bool bFitSplineSpacing = false;
	bool bUseSplineScale = false;
	bool bFitBoundsPerfectly = false;
	int32 MaxCopies = 10000;
	TArray<FTransform> PointWorldTransforms;
	FPCGSplineStruct Spline;
	FPCGUtilsDynMeshArrayBounds Bounds;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
