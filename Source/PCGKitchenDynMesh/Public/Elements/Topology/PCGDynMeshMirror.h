// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/Query/PCGDynMeshProjectPoints.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Topology/PCGUtilsDynMeshMirrorObject.h"
#include "GeometryScript/MeshBooleanFunctions.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshMirror.generated.h"

/** Which geometry's bounds place a Bounds Relative mirror plane when a Selection or Selector narrows the mirror. */
UENUM()
enum class EPCGUtilsDynMeshMirrorBoundsSource : uint8
{
	/** The triangles being mirrored: the selected region, or the whole mesh when nothing narrows it. */
	MirroredRegion UMETA(DisplayName = "Mirrored Region"),
	/** The whole input mesh, even when only a selected region is mirrored. */
	WholeMesh UMETA(DisplayName = "Whole Mesh")
};

// PCGDynMeshMirrorConstants::MirrorObjectPin is declared in PCGUtilsDynMeshMirrorObject.h, with the pin's checks.

/**
 * Mirrors a DynMesh across a plane, matching Geometry Script/Blender mirror-modifier semantics.
 *
 * The operation is topology-changing. A Selection or Selector is supported by extracting that triangle region,
 * mirroring it, and welding it back into the untouched source. Builder input is deferred and evaluated per seed.
 *
 * This is the Mirror for meshes in a graph, with an override pin on every setting; the Mirror modifier (Modifier | Mirror,
 * or a component's modifier stack) is the stackable form. Both cut and mirror through PCGUtilsDynMeshMirrorOp.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh selection selector mirror symmetry reflect builder modifier apply"))
class PCGKITCHENDYNMESH_API UPCGDynMeshMirrorSettings : public UPCGUtilsDynMeshProcessBaseSettings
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
	 * same mode name and meaning as DynMesh | Planar Cut). With something connected to the Mirror Object pin, that
	 * object is the space and the bounds for both modes: Mirror Plane is typed in its frame, and Bounds Relative uses
	 * its bounds (Blender's Mirror Object: mirror this part about that part).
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
	 * bounds); World, world axes (the world-aligned box round the mesh placed by its actor). Not used while a point or
	 * a Builder is connected to Mirror Object: its own frame is the space. A DynMesh Mirror Object has no frame of its
	 * own, so it takes its axes from this setting.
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
	 * Without a selection both are the whole mesh. Not used while something is connected to Mirror Object.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	EPCGUtilsDynMeshMirrorBoundsSource BoundsSource = EPCGUtilsDynMeshMirrorBoundsSource::MirroredRegion;

	/** Geometry Script mirror behavior, including optional plane cut, side choice, and seam welding. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptMeshMirrorOptions Options;

	/**
	 * Also mirror across the plane whose normal is the mirror plane's local X axis, through the plane's origin. Off by
	 * default. The planes are applied X, then Y, then Z, each to the result of the one before (and each with the cut and
	 * weld options), so two axes give four copies and three give eight. In Bounds Relative the plane's X and Y are the two
	 * axes of the bounds frame other than Plane Axis, through the bounds centre.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Axes", meta=(PCG_Overridable, DisplayName="Mirror Across X"))
	bool bMirrorAcrossX = false;

	/** Also mirror across the plane whose normal is the mirror plane's local Y axis, through the plane's origin. Off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Axes", meta=(PCG_Overridable, DisplayName="Mirror Across Y"))
	bool bMirrorAcrossY = false;

	/** Mirror across the mirror plane itself (its normal is its local Z axis). On by default: the one plane this node always had. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Axes", meta=(PCG_Overridable, DisplayName="Mirror Across Z"))
	bool bMirrorAcrossZ = true;

	/**
	 * With the plane cut on: keep the side of each plane that holds the centre of the mesh's bounds, whichever way the
	 * normal points (the Mirror modifier's Clip). Flip Cut Side is not used while this is on. Off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Axes", meta=(PCG_Overridable))
	bool bAutoCutSide = false;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }
	virtual const UPCGUtilsDynMeshBuilderFactoryData* GetDeferredReferenceBuilder(FPCGContext* InContext) const override;

	/**
	 * Checks the Mirror Object pin against the main inputs (FPCGUtilsDynMeshMirrorObject::Validate); each failed rule is
	 * its own message. Returns false (with OutError) when the node must pass its inputs on unchanged.
	 */
	bool ValidateMirrorObject(FPCGContext* InContext, FText& OutError) const;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshMirrorElement : public FPCGUtilsDynMeshProcessBaseElement
{
protected:
	/** Validates the Mirror Object pin first; on failure every input is passed on unchanged. */
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/**
 * The Mirror Object pin's capture (ReferenceKind, ReferenceVertices, ...) is the shared FPCGUtilsDynMeshMirrorObject,
 * which Modifier | Mirror reads the same pin with.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshMirrorOperation final : public FPCGUtilsDynMeshProcessOperation, public FPCGUtilsDynMeshMirrorObject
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
	/** The plane frame's local axes to mirror across, applied X, Y, Z. Z alone is the one plane of the engine mirror. */
	bool bMirrorAcrossX = false;
	bool bMirrorAcrossY = false;
	bool bMirrorAcrossZ = true;
	/** Cut keeps the side holding the bounds centre; Options.bFlipCutSide is not read. */
	bool bAutoCutSide = false;

	/**
	 * The Mirror Object plane in the mirrored mesh's coordinates: Mirror Plane typed in the object's frame (Explicit), or
	 * placed on the object's bounds (Bounds Relative). SpaceFrame maps Space to mesh coordinates and gives the axes for a
	 * reference with no frame of its own. False with an error logged when the reference cannot give a plane.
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
