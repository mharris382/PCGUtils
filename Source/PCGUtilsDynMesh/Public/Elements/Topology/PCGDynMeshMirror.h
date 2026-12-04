// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/PrimitiveBuilder/PCGUtilsPrimitiveFittingDetails.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/Query/PCGDynMeshProjectPoints.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "GeometryScript/MeshBooleanFunctions.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshMirror.generated.h"

/** Which geometry's bounds place a Bounds Relative mirror plane when a Selection or Selector narrows the mirror. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshMirrorBoundsSource : uint8
{
	/** The triangles being mirrored: the selected region, or the whole mesh when nothing narrows it. */
	MirroredRegion UMETA(DisplayName = "Mirrored Region"),
	/** The whole input mesh, even when only a selected region is mirrored. */
	WholeMesh UMETA(DisplayName = "Whole Mesh")
};

/** What a Bounds Relative mirror plane is measured from. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshMirrorBoundsReference : uint8
{
	/** The geometry being mirrored (see Bounds Source). */
	Self UMETA(DisplayName = "Self"),
	/**
	 * The one data on the Mirror Object pin, like Blender's Mirror Object: a DynMesh (its bounds, measured in Space), a
	 * point (its transform is the frame, its Bounds Min/Max the box) or, for Builder inputs, a Builder (realised for the
	 * same seed; in Builder Local its own placed frame).
	 */
	MirrorObject UMETA(DisplayName = "Mirror Object")
};

namespace PCGDynMeshMirrorConstants
{
	inline const FName MirrorObjectPin = TEXT("Mirror Object");
}

/**
 * Mirrors a DynMesh across a plane, matching Geometry Script/Blender mirror-modifier semantics.
 *
 * The operation is topology-changing. A Selection or Selector is supported by extracting that triangle region,
 * mirroring it, and welding it back into the untouched source. Builder input is deferred and evaluated per seed.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh selection selector mirror symmetry reflect builder modifier"))
class PCGUTILSDYNMESH_API UPCGDynMeshMirrorSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshMirror"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	/**
	 * Explicit Transform: the plane is Mirror Plane, typed in Space. Bounds Relative: the plane is placed from the bounds
	 * of the geometry being mirrored, measured along Space's axes, so it follows the mesh when its size changes (the
	 * same mode name and meaning as DynMesh | Planar Cut).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsPlaneTransformMode PlanePlacement = EPCGUtilsPlaneTransformMode::Explicit;

	/** Plane origin and orientation. The plane normal is the transform's local Z axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::Explicit", EditConditionHides))
	FTransform MirrorPlane = FTransform::Identity;

	/**
	 * Coordinate frame in which the plane is expressed. Builder Local falls back to DynMesh Local for concrete data.
	 * Bounds Relative measures the bounds box along this frame's axes: Builder Local, the builder frame (a rotated
	 * Builder mirrors across its own faces); DynMesh Local and Actor Local, the mesh's own coordinates (its axis-aligned
	 * bounds); World, world axes (the world-aligned box round the mesh placed by its actor).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;

	/**
	 * Bounds Relative: the plane normal, a Space axis. The plane cut keeps the side the normal points away from (Flip
	 * Cut Side keeps the other), so to mirror across the bottom and keep what is above it use Z with Flip Cut Side on,
	 * or -Z with it off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	EPCGUtilsDynMeshProjectAlignAxis PlaneAxis = EPCGUtilsDynMeshProjectAlignAxis::Z;

	/**
	 * Bounds Relative: what the box is measured from. Self (default): the geometry being mirrored. Mirror Object: the
	 * one data on the Mirror Object pin. A DynMesh is measured in Space like Self. A point is its own frame (Space is not
	 * used): its transform's axes, its Bounds Min/Max the box, converted from world to the mesh's space through the
	 * target actor; a zero-size point is a plane through its position, like a Blender empty. A Builder (Builder inputs
	 * only) is realised for the same seed; in Builder Local the frame is the reference Builder's own placed frame, so its
	 * local axes define the plane, as Blender's Mirror Object does. One reference serves every input.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	EPCGUtilsDynMeshMirrorBoundsReference BoundsReference = EPCGUtilsDynMeshMirrorBoundsReference::Self;

	/**
	 * Bounds Relative: where the plane crosses the bounds along Plane Axis (its X, Y or Z, whatever the sign). Min, Center
	 * and Max are those faces of the box; Pivot is the Space origin; Custom is Anchor Value along the box (0 min, 1 max).
	 * A box with no thickness on that axis puts every anchor but Pivot at its one coordinate.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	EPCGUtilsJustifyFrom PlaneAnchor = EPCGUtilsJustifyFrom::Min;

	/** Bounds Relative, Custom anchor: 0 is the box minimum on Plane Axis, 1 the maximum; values outside reach beyond it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative && PlaneAnchor == EPCGUtilsJustifyFrom::Custom", EditConditionHides))
	double PlaneAnchorValue = 0.5;

	/** Bounds Relative: moves the plane this far along its normal (Plane Axis, sign included) after anchoring. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	double PlaneOffset = 0.0;

	/**
	 * Bounds Relative with a Selection or Selector: measure the triangles being mirrored (default) or the whole mesh.
	 * Without a selection both are the whole mesh. Not used with Bounds Reference Mirror Object.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative && BoundsReference == EPCGUtilsDynMeshMirrorBoundsReference::Self", EditConditionHides))
	EPCGUtilsDynMeshMirrorBoundsSource BoundsSource = EPCGUtilsDynMeshMirrorBoundsSource::MirroredRegion;

	/** Geometry Script mirror behavior, including optional plane cut, side choice, and seam welding. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptMeshMirrorOptions Options;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Mesh Stats", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }
	virtual const UPCGUtilsDynMeshBuilderFactoryData* GetDeferredReferenceBuilder(FPCGContext* InContext) const override;
	virtual bool IsPinUsedByNodeExecution(const UPCGPin* InPin) const override;

	/** True when the plane is measured from the Mirror Object pin (Bounds Relative with Bounds Reference Mirror Object). */
	bool UsesMirrorObject() const;

	/**
	 * Checks the Mirror Object pin against the main inputs; each failed rule is its own message. Returns false (with
	 * OutError) when the node must pass its inputs on unchanged.
	 */
	bool ValidateMirrorObject(FPCGContext* InContext, FText& OutError) const;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSDYNMESH_API FPCGDynMeshMirrorElement : public FPCGUtilsDynMeshProcessBaseElement
{
protected:
	/** Validates the Mirror Object pin first; on failure every input is passed on unchanged. */
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

class PCGUTILSDYNMESH_API FPCGUtilsDynMeshMirrorOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGUtilsPlaneTransformMode PlanePlacement = EPCGUtilsPlaneTransformMode::Explicit;
	FTransform MirrorPlane = FTransform::Identity;
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	EPCGUtilsDynMeshProjectAlignAxis PlaneAxis = EPCGUtilsDynMeshProjectAlignAxis::Z;
	EPCGUtilsJustifyFrom PlaneAnchor = EPCGUtilsJustifyFrom::Min;
	double PlaneAnchorValue = 0.5;
	double PlaneOffset = 0.0;
	EPCGUtilsDynMeshMirrorBoundsSource BoundsSource = EPCGUtilsDynMeshMirrorBoundsSource::MirroredRegion;
	FGeometryScriptMeshMirrorOptions Options;

	/** Bounds Reference, and what the Mirror Object pin held, captured by value while the node ran. */
	EPCGUtilsDynMeshMirrorBoundsReference BoundsReference = EPCGUtilsDynMeshMirrorBoundsReference::Self;
	enum class EReferenceKind : uint8 { None, Mesh, Point, Builder };
	EReferenceKind ReferenceKind = EReferenceKind::None;
	/** Mesh reference: its vertex positions (DynMesh data coordinates, the same space as the mirrored mesh). */
	TSharedPtr<const TArray<FVector>> ReferenceVertices;
	/** Point reference: the point's world transform and its local bounds. */
	FTransform ReferencePointTransform = FTransform::Identity;
	FBox ReferencePointBounds = FBox(FVector::ZeroVector, FVector::ZeroVector);

	/**
	 * The Mirror Object plane in the mirrored mesh's coordinates. SpaceFrame maps Space to mesh coordinates. False with
	 * an error logged when the reference cannot give a plane.
	 */
	bool ComputeMirrorObjectPlane(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FTransform& SpaceFrame, FTransform& OutPlane) const;

	/**
	 * The Bounds Relative plane in Space coordinates for a box measured in Space coordinates. An invalid (empty) box puts
	 * the plane through the Space origin.
	 */
	FTransform ComputeBoundsPlane(const FBox& SpaceBounds) const;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
