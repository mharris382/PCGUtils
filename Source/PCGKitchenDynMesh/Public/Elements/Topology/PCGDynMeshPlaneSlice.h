// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshProcessOperation.h"
#include "Elements/Query/PCGDynMeshProjectPoints.h"
#include "GeometryScript/MeshBooleanFunctions.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGDynMeshPlaneSlice.generated.h"

class UPCGData;
struct FPCGContext;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGDynMeshPlaneSliceConstants
{
	/** Points mode: every point is one slicing plane. */
	inline const FName SlicePointsInputPin = TEXT("Slice Points");
}

/** Where DynMesh | Plane Slice gets its planes from. */
UENUM()
enum class EPCGUtilsDynMeshPlaneSliceSource : uint8
{
	/** One plane: an explicit transform in Space, or placed from the bounds (Plane Placement). */
	SinglePlane UMETA(DisplayName = "Single Plane"),
	/** Several parallel planes along Plane Axis, by Count or by Spacing, placed from the bounds. */
	EvenlySpaced UMETA(DisplayName = "Evenly Spaced"),
	/** One plane per point on the Slice Points pin: the point's position and one axis of its rotation. */
	Points
};

/** Evenly Spaced: what fixes the number of planes. */
UENUM()
enum class EPCGUtilsDynMeshPlaneSliceDistribution : uint8
{
	/** Slice Count planes. */
	Count,
	/** One plane every Spacing. */
	Spacing
};

/** Which side of each plane DynMesh | Plane Slice keeps. The positive side is the one the plane normal points to. */
UENUM()
enum class EPCGUtilsDynMeshPlaneSliceKeep : uint8
{
	/** Both sides stay: the mesh is cut in two along the plane (Geometry Script's Apply Mesh Plane Slice). */
	Both,
	/** Only the side the normal points to stays (a plane cut with Flip Cut Side on). */
	PositiveSide UMETA(DisplayName = "Positive Side"),
	/** Only the side the normal points away from stays (a plane cut). */
	NegativeSide UMETA(DisplayName = "Negative Side")
};

/** Points mode: which Slice Points data slices which mesh input. */
UENUM()
enum class EPCGUtilsDynMeshPlaneSlicePointMatching : uint8
{
	/**
	 * Point data i slices mesh input i. There must be as many point data as mesh inputs. A point data with no points
	 * leaves its mesh unsliced.
	 */
	NToN UMETA(DisplayName = "N to N"),
	/** Exactly one point data, and it slices every mesh input. */
	NToOne UMETA(DisplayName = "N to 1")
};

/** One slicing plane: a point on it and its unit normal. */
struct FPCGUtilsDynMeshSlicePlane
{
	FVector Origin = FVector::ZeroVector;
	FVector Normal = FVector::UpVector;
};

/**
 * Cuts a DynMesh along one or more planes and keeps both sides (Geometry Script's Apply Mesh Plane Slice), like
 * Blender's Bisect: optionally open a gap, cap the cut, keep only one side, or only insert edges along the plane.
 *
 * A Selection or Selector slices only that triangle region: it is extracted, sliced and welded back into the
 * untouched mesh, as DynMesh | Planar Cut does (the engine's plane cut has no triangle region of its own).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh Apply Mesh Plane Slice Bisect Cut Slab Section Iso Planar Points Bounds Fit"))
class PCGKITCHENDYNMESH_API UPCGDynMeshPlaneSliceSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPlaneSlice"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** Plane Source adds and removes the Slice Points pin; with Point Matching it decides whether Builders are taken. */
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	/** Convert To Local Space applies to the Slice Points (world space by default). Typed planes use Space instead. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	/** Where the planes come from: one plane, evenly spaced planes along an axis, or one plane per point (adds the Slice Points pin). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPlaneSliceSource PlaneSource = EPCGUtilsDynMeshPlaneSliceSource::SinglePlane;

	/**
	 * Single Plane. Explicit Transform: the plane is Slice Plane, typed in Space. Bounds Relative: the plane is placed
	 * from the bounds of the geometry being sliced, measured along Space's axes, so it follows the mesh when its size
	 * changes (the same mode name and meaning as DynMesh | Planar Cut and DynMesh | Mirror).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane", EditConditionHides))
	EPCGUtilsPlaneTransformMode PlanePlacement = EPCGUtilsPlaneTransformMode::Explicit;

	/** Plane origin and orientation in Space. The plane normal is the transform's local Z axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::Explicit", EditConditionHides))
	FTransform SlicePlane = FTransform::Identity;

	/**
	 * Coordinate frame of typed planes (Single Plane and Evenly Spaced). Builder Local falls back to DynMesh Local for
	 * concrete data. Bounds are measured as a box along this frame's axes: Builder Local, the Builder frame; DynMesh
	 * Local and Actor Local, the mesh's own axes; World, world axes. Not used in Points mode: points are in world space
	 * (see Convert To Local Space).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PlaneSource != EPCGUtilsDynMeshPlaneSliceSource::Points", EditConditionHides))
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;

	/**
	 * The plane normal, a Space axis: for a Bounds Relative single plane and for Evenly Spaced planes. Evenly Spaced
	 * planes start at the bounds face the axis points away from (Z: the bottom; -Z: the top) and step along it. The
	 * sign also decides which side is positive for Keep.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced || (PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative)", EditConditionHides))
	EPCGUtilsDynMeshProjectAlignAxis PlaneAxis = EPCGUtilsDynMeshProjectAlignAxis::Z;

	/**
	 * Bounds Relative: where the plane crosses the bounds along Plane Axis (its X, Y or Z, whatever the sign). Min, Center
	 * and Max are those faces of the box; Pivot is the Space origin; Custom is Plane Anchor Value along the box (0 min,
	 * 1 max).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	EPCGUtilsJustifyFrom PlaneAnchor = EPCGUtilsJustifyFrom::Center;

	/** Bounds Relative, Custom anchor: 0 is the box minimum on Plane Axis, 1 the maximum; values outside reach beyond it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative && PlaneAnchor == EPCGUtilsJustifyFrom::Custom", EditConditionHides))
	double PlaneAnchorValue = 0.5;

	/** Bounds Relative: moves the plane this far along its normal (Plane Axis, sign included) after anchoring. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bounds Placement",
		meta=(PCG_Overridable, Units="cm", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::SinglePlane && PlanePlacement == EPCGUtilsPlaneTransformMode::BoundsRelative", EditConditionHides))
	double PlaneOffset = 0.0;

	/** Evenly Spaced: Count gives Slice Count planes; Spacing gives one plane every Spacing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced", EditConditionHides))
	EPCGUtilsDynMeshPlaneSliceDistribution Distribution = EPCGUtilsDynMeshPlaneSliceDistribution::Count;

	/** Evenly Spaced, Count: the number of planes. 0 slices nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced && Distribution == EPCGUtilsDynMeshPlaneSliceDistribution::Count", EditConditionHides))
	int32 SliceCount = 3;

	/**
	 * Evenly Spaced: fits the planes to the bounds along Plane Axis (between Start Offset and End Offset). Count: the
	 * planes divide that extent into Slice Count + 1 equal slabs. Spacing: the spacing is adjusted to the nearest value
	 * that divides the extent exactly. Off: planes sit one Spacing apart, the first one Spacing in from the start, and
	 * the last slab is whatever is left.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, DisplayName="Fit Bounds", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced", EditConditionHides))
	bool bFitBounds = true;

	/** Evenly Spaced: distance between planes along Plane Axis, in Space units. Used by Spacing, and by Count with Fit Bounds off. Must be greater than zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, ClampMin="0.001", Units="cm", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced && (Distribution == EPCGUtilsDynMeshPlaneSliceDistribution::Spacing || !bFitBounds)", EditConditionHides))
	double Spacing = 100.0;

	/** Evenly Spaced: moves the start of the sliced extent in from the bounds face the planes start at (negative: beyond it). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, Units="cm", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced", EditConditionHides))
	double StartOffset = 0.0;

	/** Evenly Spaced: moves the end of the sliced extent in from the opposite bounds face (negative: beyond it). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Evenly Spaced",
		meta=(PCG_Overridable, Units="cm", EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::EvenlySpaced", EditConditionHides))
	double EndOffset = 0.0;

	/** Points: the axis of each point's rotation used as its plane normal. The point's position is the plane origin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points", EditConditionHides))
	EPCGUtilsDynMeshProjectAlignAxis PointNormalAxis = EPCGUtilsDynMeshProjectAlignAxis::Z;

	/**
	 * Points: which point data slices which mesh. N to N: point data i slices mesh input i (a count mismatch is an
	 * error; an empty point data leaves its mesh unsliced; Builder inputs are refused, as they have no input order).
	 * N to 1: exactly one point data slices every mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points",
		meta=(PCG_Overridable, EditCondition="PlaneSource == EPCGUtilsDynMeshPlaneSliceSource::Points", EditConditionHides))
	EPCGUtilsDynMeshPlaneSlicePointMatching PointMatching = EPCGUtilsDynMeshPlaneSlicePointMatching::NToN;

	/**
	 * Both: every plane cuts the mesh in two and both parts stay. Positive Side / Negative Side: every plane removes
	 * the other side, as DynMesh | Planar Cut does (the planes of a point data then clip the mesh to the region on
	 * that side of all of them). Gap Width is not used when one side is removed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPlaneSliceKeep Keep = EPCGUtilsDynMeshPlaneSliceKeep::Both;

	/**
	 * Keep Both only: just insert edges along each plane. The mesh stays connected: nothing is separated, no gap is
	 * opened and nothing is filled (Blender's Bisect with no options). Off: Geometry Script's slice, which separates
	 * the two sides.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Edges Only", EditCondition="Keep == EPCGUtilsDynMeshPlaneSliceKeep::Both", EditConditionHides))
	bool bEdgesOnly = false;

	/**
	 * Geometry Script's slice options, applied to every plane. Fill Holes caps each cut; Hole Fill Material ID sets the
	 * caps' material; Fill Spans also caps cuts that do not close into loops; Gap Width opens a gap by removing the
	 * mesh within that distance on each side of the plane (the gap is twice Gap Width, in mesh units); UV World
	 * Dimension scales cap UVs.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FGeometryScriptMeshPlaneSliceOptions Options;

	/**
	 * Writes each face's slab number to a PolyGroup layer: the number of planes the face's centre is on the positive
	 * side of. Parallel planes number the slabs 0, 1, 2... along the normal. Faces a Selector kept out of the slice are
	 * numbered the same way.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bWriteSlabPolyGroups = false;

	/**
	 * Name of the extended PolyGroup layer (int32 per face, written) that receives the slab numbers. Optional: only
	 * written with Write Slab PolyGroups on. Select | By PolyGroup with this name picks a slab. Must not be None.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="bWriteSlabPolyGroups", EditConditionHides))
	FName SlabPolyGroupLayerName = TEXT("Slab");

	/** Safety ceiling for the number of planes applied to one mesh, in every mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable, ClampMin="1"))
	int32 MaxSlices = 1000;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	/**
	 * The Points mode pairing rule, one message per failed invariant. NumPointData is the number of data on Slice
	 * Points, NumMeshInputs the number of DynMesh or Selection inputs on the main pin. False with OutError when the
	 * counts do not satisfy Matching. Public for tests.
	 */
	static bool ValidatePointMatching(EPCGUtilsDynMeshPlaneSlicePointMatching Matching, int32 NumPointData, int32 NumMeshInputs, FText& OutError);

	//~Begin UPCGUtilsDynMeshProcessBaseSettings interface
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;
	/** N to N pairs point data with mesh inputs by input order, which a Builder chain does not have. */
	virtual bool SupportsDeferredBuilderProcessing() const override;
	/** Points mode: the Slice Points data a deferred Builder was captured with. */
	virtual bool GatherDeferredBuilderDependencies(FPCGContext* InContext, TArray<const UPCGData*>& OutDependencies) const override;
	//~End UPCGUtilsDynMeshProcessBaseSettings interface

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshPlaneSliceElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};

/** The slice as a reusable operation. Public so tests can run it without a graph. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshPlaneSliceOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	/** False when the settings failed validation while the node ran (already logged): every input passes through unchanged. */
	bool bIsValid = true;
	EPCGUtilsDynMeshPlaneSliceSource PlaneSource = EPCGUtilsDynMeshPlaneSliceSource::SinglePlane;
	EPCGUtilsPlaneTransformMode PlanePlacement = EPCGUtilsPlaneTransformMode::Explicit;
	FTransform SlicePlane = FTransform::Identity;
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	EPCGUtilsDynMeshProjectAlignAxis PlaneAxis = EPCGUtilsDynMeshProjectAlignAxis::Z;
	EPCGUtilsJustifyFrom PlaneAnchor = EPCGUtilsJustifyFrom::Center;
	double PlaneAnchorValue = 0.5;
	double PlaneOffset = 0.0;
	EPCGUtilsDynMeshPlaneSliceDistribution Distribution = EPCGUtilsDynMeshPlaneSliceDistribution::Count;
	int32 SliceCount = 3;
	bool bFitBounds = true;
	double Spacing = 100.0;
	double StartOffset = 0.0;
	double EndOffset = 0.0;
	EPCGUtilsDynMeshPlaneSlicePointMatching PointMatching = EPCGUtilsDynMeshPlaneSlicePointMatching::NToN;
	EPCGUtilsDynMeshPlaneSliceKeep Keep = EPCGUtilsDynMeshPlaneSliceKeep::Both;
	bool bEdgesOnly = false;
	FGeometryScriptMeshPlaneSliceOptions Options;
	bool bWriteSlabPolyGroups = false;
	FName SlabPolyGroupLayerName = NAME_None;
	int32 MaxSlices = 1000;
	/** Points mode: bring the point planes from world space into the mesh's space through its target actor. */
	bool bConvertWorldToLocal = true;

	/**
	 * Points mode: one plane list per data on Slice Points, in pin order, each plane in the points' own (world) space
	 * with the chosen rotation axis as its normal. N to N reads the list at the invocation's input index; N to 1 reads
	 * list 0. Resolved while the node runs, before any input is processed, so parallel inputs only read it.
	 */
	TArray<TArray<FPCGUtilsDynMeshSlicePlane>> PointPlaneSets;

	/**
	 * The planes for one mesh, in mesh coordinates and in the order they are applied. BoundsMesh is the geometry being
	 * sliced (the selected region, or the whole mesh). False, with the reason logged, when they cannot be resolved; the
	 * input is then left unchanged.
	 */
	bool ResolvePlanes(const FPCGUtilsDynMeshProcessInvocation& Invocation, const UE::Geometry::FDynamicMesh3& BoundsMesh,
		TArray<FPCGUtilsDynMeshSlicePlane>& OutPlanes) const;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
