// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshRevolve.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGDynMeshRevolveConstants
{
	/** Palette entries (preconfigured settings): the same node reading point paths or splines. */
	inline constexpr int32 PathAlias = 0;
	inline constexpr int32 SplineAlias = 1;
}

/** Where the revolution axis comes from. Every mode works in the space the mesh is made in (see Convert To Local Space). */
UENUM()
enum class EPCGUtilsDynMeshRevolveAxisMode : uint8
{
	/**
	 * The Z axis through the origin of the mesh space: the target actor's up axis through its pivot (or world Z through
	 * the world origin with Convert To Local Space off). A profile laid out at X > 0 in the actor's XZ plane becomes a
	 * vase centred on the actor. The Geometry Script revolve convention.
	 */
	LocalZ UMETA(DisplayName = "Local Z"),
	/** Splines only: the spline's own up axis (component Z) through its origin, so moving or turning the spline moves the axis. */
	SplineUp UMETA(DisplayName = "Spline Up"),
	/** From the first profile point to the last, as Modeling Mode's Revolve Spline sets it up. For a profile drawn from axis to axis. */
	FitEndpoints UMETA(DisplayName = "Fit Endpoints"),
	/** Axis Origin and Axis Direction, each a constant or a per-profile @Data value. */
	Explicit
};

/** How a spline is turned into profile points (Revolve Spline only). */
UENUM()
enum class EPCGUtilsDynMeshRevolveSplineSampling : uint8
{
	/** One profile point per spline point; curves between them become straight lines. */
	ControlPoints UMETA(DisplayName = "Control Points"),
	/** As many points as needed to stay within Error Tolerance of the curve. */
	MaxError UMETA(DisplayName = "Max Error"),
	/** Points evenly spaced along the curve, no further apart than Max Sample Distance. */
	UniformSpacing UMETA(DisplayName = "Uniform Spacing")
};

/** How the triangles of the new mesh are put into PolyGroups. End faces of a partial revolve are always their own groups. */
UENUM()
enum class EPCGUtilsDynMeshRevolvePolyGroups : uint8
{
	/** One PolyGroup for the whole swept surface. */
	PerShape UMETA(DisplayName = "Per Shape"),
	/** One PolyGroup per quad. */
	PerFace UMETA(DisplayName = "Per Face"),
	/** One PolyGroup per revolution step (a wedge running the profile's length). */
	PerStep UMETA(DisplayName = "Per Step"),
	/** One PolyGroup per profile segment (a ring running around the axis). */
	PerProfileSegment UMETA(DisplayName = "Per Profile Segment")
};

/** How each generated quad is split into two triangles. */
UENUM()
enum class EPCGUtilsDynMeshRevolveQuadSplit : uint8
{
	/** Along the shorter diagonal. */
	Compact,
	/** Always along the same diagonal. */
	Uniform
};

/** How the two end faces of a partial revolve are filled (they only exist for a closed profile revolved less than a full turn). */
UENUM()
enum class EPCGUtilsDynMeshRevolveEndFill : uint8
{
	/** Left open. */
	None,
	/** Constrained Delaunay: well-shaped triangles, any outline. */
	Delaunay,
	/** Ear clipping: any outline, may give thin triangles. */
	EarClipping UMETA(DisplayName = "Ear Clipping"),
	/** A fan from a centre vertex: fine for convex outlines, wrong for concave ones. */
	CenterFan UMETA(DisplayName = "Centre Fan")
};

/**
 * Revolves a profile around an axis (a lathe), one DynMesh per profile. The PCG form of Modeling Mode's Revolve Path and
 * Revolve Spline tools, and the same engine code (FCurveSweepOp, set up as URevolveProperties does).
 *
 * Two palette entries, one node:
 *   - DynMesh | Revolve Path: the In pin takes paths (point data, points in path order; @Data IsClosed marks a loop).
 *   - DynMesh | Revolve Spline: the In pin takes splines, sampled by Spline Sampling.
 *
 * An open profile with Close Path To Axis on gets its two ends joined to the axis, so the result is a closed solid with a
 * top and a bottom (a goblet, a baluster). Profile points within Axis Weld Tolerance of the axis share one vertex.
 *
 * Creation node: it has no DynMesh input, so there is no selection to honour and no Selector pin.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), Category = "PCGUtils|DynMesh|Creation",
	meta = (Keywords = "DynMesh mesh revolve lathe turn spin profile path spline vase goblet glass stemware cup bowl bottle baluster banister spindle column create polygon spiral append",
		PCGUtilsDoc = "PCGUtilsDynMesh/Revolve.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshRevolveSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
	UPCGDynMeshRevolveSettings();

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	/** Profiles are world space; the mesh is made in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual FString GetAdditionalTitleInformation() const override;

	// ── Input ─────────────────────────────────────────────────────────────────

	/**
	 * Off: the In pin takes paths (point data). On: it takes splines. Set by the palette entry (Revolve Path or Revolve
	 * Spline). Not overridable, because it changes the In pin's type.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bInputSplines = false;

	/**
	 * Optional, paths only. Name of a @Data Boolean attribute marking a path as a closed loop (the IsClosed convention of
	 * the module's path nodes). A path without it is open. Splines report their own closed state.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, EditCondition = "!bInputSplines", EditConditionHides))
	FName ClosedAttributeName = TEXT("IsClosed");

	/** Splines only. How the spline becomes profile points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, EditCondition = "bInputSplines", EditConditionHides))
	EPCGUtilsDynMeshRevolveSplineSampling SplineSampling = EPCGUtilsDynMeshRevolveSplineSampling::MaxError;

	/** Splines with Max Error sampling: how far (world units) the profile may stray from the curve. Must be greater than 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, ClampMin = "0.001", EditCondition = "bInputSplines && SplineSampling == EPCGUtilsDynMeshRevolveSplineSampling::MaxError", EditConditionHides))
	double ErrorTolerance = 1.0;

	/** Splines with Uniform Spacing: the largest distance (world units) between two profile points. Must be greater than 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, ClampMin = "0.01", EditCondition = "bInputSplines && SplineSampling == EPCGUtilsDynMeshRevolveSplineSampling::UniformSpacing", EditConditionHides))
	double MaxSampleDistance = 10.0;

	// ── Axis ──────────────────────────────────────────────────────────────────

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Axis", meta = (PCG_Overridable))
	EPCGUtilsDynMeshRevolveAxisMode AxisMode = EPCGUtilsDynMeshRevolveAxisMode::LocalZ;

	/**
	 * Explicit mode: a point on the axis, in the profile's space (world, converted like the profile). In @Data mode, a
	 * required Vector @Data attribute on each profile (default @Data.RevolveAxisOrigin).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Axis",
		meta = (PCG_Overridable, EditCondition = "AxisMode == EPCGUtilsDynMeshRevolveAxisMode::Explicit", EditConditionHides))
	FPCGUtilsInputShorthandVector AxisOrigin;

	/**
	 * Explicit mode: the axis direction, in the profile's space. Need not be normalized; must not be zero. In @Data mode,
	 * a required Vector @Data attribute on each profile (default @Data.RevolveAxisDirection).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Axis",
		meta = (PCG_Overridable, EditCondition = "AxisMode == EPCGUtilsDynMeshRevolveAxisMode::Explicit", EditConditionHides))
	FPCGUtilsInputShorthandVector AxisDirection;

	// ── Revolve ───────────────────────────────────────────────────────────────

	/**
	 * How far round the axis to revolve, in degrees; must be greater than 0. 360 is a full turn. More than 360 only makes
	 * sense with a Height Offset (a spring); without one it is treated as 360, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve", meta = (PCG_Overridable, UIMin = "0", UIMax = "360"))
	double Degrees = 360.0;

	/** Turns the profile round the axis by this many degrees before revolving: where a partial revolve starts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve", meta = (PCG_Overridable, UIMin = "-360", UIMax = "360"))
	double DegreesOffset = 0.0;

	/** On: Steps sets the number of steps. Off: as many steps as keep each one within Max Degrees Per Step. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve", meta = (PCG_Overridable))
	bool bExplicitSteps = false;

	/** Number of steps round the revolve when Explicit Steps is on; at least 1. With Path At Midpoint, 4 gives a square section. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve",
		meta = (PCG_Overridable, ClampMin = "1", UIMax = "128", EditCondition = "bExplicitSteps", EditConditionHides))
	int32 Steps = 24;

	/** When Explicit Steps is off: the largest angle one step may cover, in degrees. Must be greater than 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve",
		meta = (PCG_Overridable, ClampMin = "0.1", UIMax = "120", EditCondition = "!bExplicitSteps", EditConditionHides))
	double MaxDegreesPerStep = 15.0;

	/** Distance moved along the axis per degree of revolve. Non-zero makes a spiral or spring; points are then not welded on the axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve", meta = (PCG_Overridable, UIMin = "-10", UIMax = "10"))
	double HeightOffsetPerDegree = 0.0;

	/** Revolve clockwise (looking down the axis) instead of counter-clockwise. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Revolve", meta = (PCG_Overridable))
	bool bReverseDirection = false;

	// ── Shape ─────────────────────────────────────────────────────────────────

	/**
	 * Open profiles: add a point on the axis level with each end, so the revolved shape is closed top and bottom (a
	 * solid goblet or baluster rather than a shell). An end already on the axis is welded there either way.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Shape", meta = (PCG_Overridable))
	bool bClosePathToAxis = true;

	/**
	 * Places the profile in the middle of the first step instead of on its edge, pushed out so the flat faces between
	 * steps touch it. With few steps this gives flat-sided columns: 4 steps square, 6 hexagonal, 8 octagonal.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Shape", meta = (PCG_Overridable))
	bool bPathAtMidpoint = false;

	/** Profile points this close to the axis (world units) are moved onto it and share one vertex. Must be 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Shape", meta = (PCG_Overridable, ClampMin = "0.0"))
	double AxisWeldTolerance = 0.1;

	/** Turns the mesh inside out. Profiles are oriented automatically, so this is only needed to view a shape from inside. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Shape", meta = (PCG_Overridable))
	bool bFlipMesh = false;

	/** Fill for the two end faces of a closed profile revolved less than a full turn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Shape", meta = (PCG_Overridable))
	EPCGUtilsDynMeshRevolveEndFill EndFill = EPCGUtilsDynMeshRevolveEndFill::Delaunay;

	// ── Surface ───────────────────────────────────────────────────────────────

	/** On: faces that meet at more than Sharp Normals Angle keep split normals. Off: normals are smooth everywhere. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable))
	bool bSharpNormals = false;

	/** Degrees, 0 to 90. Faces whose normals differ by more than this keep split normals. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface",
		meta = (PCG_Overridable, ClampMin = "0.0", ClampMax = "90.0", EditCondition = "bSharpNormals", EditConditionHides))
	double SharpNormalsAngle = 30.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable, DisplayName = "PolyGroups"))
	EPCGUtilsDynMeshRevolvePolyGroups PolyGroupMode = EPCGUtilsDynMeshRevolvePolyGroups::PerFace;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable))
	EPCGUtilsDynMeshRevolveQuadSplit QuadSplit = EPCGUtilsDynMeshRevolveQuadSplit::Compact;

	/** Material ID given to every triangle. Must be 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable, ClampMin = "0"))
	int32 MaterialID = 0;

	/** UVs are multiplied by this. With World Space UVs on, 1 UV unit spans 100 world units times this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable))
	double UVScale = 1.0;

	/** On: UVs keep the same scale on meshes of different sizes. Off: each mesh's UVs span 0 to 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable, DisplayName = "World Space UVs"))
	bool bWorldSpaceUVs = false;

	/** Flips V (the direction along the profile). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Surface", meta = (PCG_Overridable, DisplayName = "Flip V"))
	bool bFlipV = false;

	// ── Output ────────────────────────────────────────────────────────────────

	/** Copy every @Data attribute of the profile onto its mesh. Tags are always carried. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bCopyDataAttributes = true;

	/** Stamp each mesh with a new mesh ID and an operation count of 0 (see Mesh identity in the DynMesh docs). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay, meta = (PCG_Overridable))
	bool bWriteMeshID = true;

	/** The two @Data attributes the mesh identity is kept in. They are not copied from the profile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay,
		meta = (PCG_Overridable, ShowOnlyInnerProperties, EditCondition = "bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

	/**
	 * Don't log this node's warnings: a profile that crosses its axis, Degrees above 360 without a Height Offset, Close
	 * Path To Axis on a closed profile. The mesh is built the same either way. Errors are still logged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay, meta = (PCG_Overridable))
	bool bSuppressWarnings = false;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshRevolveElement : public IPCGDynamicMeshBaseElement
{
public:
	/** Resolving the target actor needs the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/** The revolve itself, separate from PCG data so it can be tested on its own. Positions are in one shared space. */
namespace PCGUtilsDynMeshRevolve
{
	struct FOptions
	{
		FVector AxisOrigin = FVector::ZeroVector;
		/** Normalized. */
		FVector AxisDirection = FVector::UpVector;
		double Degrees = 360.0;
		double DegreesOffset = 0.0;
		/** At least 1. */
		int32 Steps = 24;
		double HeightOffsetPerDegree = 0.0;
		bool bReverseDirection = false;
		bool bClosePathToAxis = true;
		bool bPathAtMidpoint = false;
		double AxisWeldTolerance = 0.1;
		bool bFlipMesh = false;
		EPCGUtilsDynMeshRevolveEndFill EndFill = EPCGUtilsDynMeshRevolveEndFill::Delaunay;
		bool bSharpNormals = false;
		double SharpNormalsAngle = 30.0;
		EPCGUtilsDynMeshRevolvePolyGroups PolyGroupMode = EPCGUtilsDynMeshRevolvePolyGroups::PerFace;
		EPCGUtilsDynMeshRevolveQuadSplit QuadSplit = EPCGUtilsDynMeshRevolveQuadSplit::Compact;
		int32 MaterialID = 0;
		double UVScale = 1.0;
		bool bWorldSpaceUVs = false;
		bool bFlipV = false;
	};

	/** What the revolve found, for the node's warnings and for tests. */
	struct FResult
	{
		/** Profile points (after closing to the axis) welded onto the axis. */
		int32 WeldedPoints = 0;
		/** True when the profile has points on both sides of the axis (the result passes through itself). */
		bool bCrossesAxis = false;
	};

	/**
	 * Revolves Profile (open or closed) around the axis into OutMesh. False with the exact reason in OutError when the
	 * profile has too few points or every point lies on the axis.
	 */
	PCGKITCHENDYNMESH_API bool Revolve(TConstArrayView<FVector> Profile, bool bProfileClosed, const FOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FResult& OutResult, FText& OutError);

	/** The number of steps the node uses: Steps when explicit, else enough that none covers more than MaxDegreesPerStep. */
	PCGKITCHENDYNMESH_API int32 ResolveSteps(bool bExplicitSteps, int32 Steps, double Degrees, double MaxDegreesPerStep);
}
