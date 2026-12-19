// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "PCGDynMeshExtrudeAlongPath.generated.h"

namespace PCGDynMeshExtrudeAlongPathConstants
{
	inline const FName PathsPin = TEXT("Paths");
	inline const FName ProfilePin = TEXT("Profile");
	inline const FName BuilderPin = TEXT("Builder");
	/** Named Selection Output pins (bound Selectors). Caps and Seams keep the labels of the old selection pins. */
	inline const FName CapsPin = TEXT("Caps");
	inline const FName SidesPin = TEXT("Sides");
	inline const FName CapRimPin = TEXT("Cap Rim");
	inline const FName SeamsPin = TEXT("Seams");
}

/**
 * Values Extrude Along Path writes to its region layer (one extended PolyGroup layer, written while a Selection Output is
 * enabled). Side faces alternate between two values by segment so the seam between two segments is an interface; on a
 * closed path with an odd segment count the last segment gets a third value, so its seam with the first one is too.
 */
namespace PCGDynMeshExtrudeAlongPathLayerValues
{
	inline constexpr int32 Cap = 1;
	inline constexpr int32 EvenSegment = 2;
	inline constexpr int32 OddSegment = 3;
	inline constexpr int32 ClosingSegment = 4;
}

/** What is swept along each path. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeAlongPathSource : uint8
{
	/** A 2D shape from the Profile pin, placed at every path point and bridged, like Blender's Curve to Mesh. */
	Profile,
	/** A mesh (the Builder pin, or Static Mesh) stretched over every path segment and welded into one surface. */
	Mesh
};

/** How Width and Height size the cross-section. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeAlongPathSizing : uint8
{
	/** The cross-section's bounds are scaled to Width x Height, about its origin. */
	FitToSize UMETA(DisplayName = "Fit To Width/Height"),
	/** The cross-section keeps its own size. Width and Height only give a Builder its bounds. */
	KeepSize UMETA(DisplayName = "Keep Mesh Size")
};

/** How each cross-section is turned. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeAlongPathOrientation : uint8
{
	/**
	 * The cross-section faces along the path; each point's up axis rolls it. Where the path runs nearly parallel to
	 * that up axis (a vertical path with points facing up) the roll is ill defined and the shape twists: use
	 * Minimum Twist there.
	 */
	FollowPath UMETA(DisplayName = "Follow Path"),
	/** Each point's rotation is used as it is: its X axis faces along the path. */
	PointRotation UMETA(DisplayName = "Point Rotation"),
	/**
	 * The cross-section faces along the path and turns as little as possible from one point to the next (parallel
	 * transport, Blender's Minimum twist), so it never flips, whichever way the path runs. Only the first point's up
	 * axis is used, to set the starting roll. On a closed path the roll left over at the seam is spread along the path.
	 */
	MinimumTwist UMETA(DisplayName = "Minimum Twist")
};

/** How the cross-section is placed where the path turns. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeAlongPathCornerMode : uint8
{
	/**
	 * The cross-section at a corner is square to the bisector and keeps its size, so a thick shape is narrower across
	 * the corner (by cos(turn / 2): 0.71 at 90 degrees). The behaviour before Mitre existed; graphs saved before it keep it.
	 */
	Legacy UMETA(DisplayName = "Legacy (No Mitre)"),
	/**
	 * The cross-section at a corner lies on the bisector plane and is stretched by 1 / cos(turn / 2) across the turn,
	 * so its width measured square to each leg equals the profile's: a picture-frame mitre. Clamped by Mitre Limit.
	 */
	Mitre
};

/**
 * Sweeps a shape along each path, one DynMesh per path. Two sources:
 *   - Profile: a 2D profile (point data in the YZ plane) placed at every path point and bridged with quads, like
 *     Blender's Curve to Mesh.
 *   - Mesh: one copy of a mesh per path segment. Its bounds along the forward axis become the segment's length, its
 *     middle vertices bend with the segment's tangents, faces between segments are removed and neighbouring copies
 *     are welded. The mesh comes from the Builder pin, or from Static Mesh.
 *
 * Width and Height size the cross-section; each path point's scale (Y, Z) multiplies them there.
 *
 * Side convention: the cross-section's +Y is the path's right. For a path running along +X with Z up, a profile point
 * at Y = +10 lands at world Y = +10, which is the right of travel seen from above in Unreal (left-handed: +Y is to the
 * right of +X). Profile Z is the path's up.
 *
 * Creation node: it has no DynMesh input, so there is no selection to honour and no Selector pin.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), Category = "PCGUtils|DynMesh|Creation",
	meta = (Keywords = "DynMesh mesh curve to mesh sweep extrude spline splines path paths profile tube pipe rail wall stretch bend builder static create polyline simple swept polygon append",
		PCGUtilsDoc = "PCGUtilsDynMesh/ExtrudeAlongPath.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshExtrudeAlongPathSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
	UPCGDynMeshExtrudeAlongPathSettings();

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshExtrudeAlongPath"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	/** Paths are world space; the mesh is made in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	virtual bool IsPinUsedByNodeExecution(const UPCGPin* InPin) const override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;

	/** What a node saved before Corner Mode existed loads as: Legacy, so its output does not change. Called by PostLoad. */
	void ApplyLegacyLoadDefaults();

	/** Turns the old Caps / Seams selection toggles into the matching named Selection Outputs. Called by PostLoad. */
	void MigrateSelectionPins();

	// ── Source ────────────────────────────────────────────────────────────────

	/** Profile sweeps the shape on the Profile pin. Mesh stretches the Builder pin's mesh, or Static Mesh, over each segment. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsDynMeshExtrudeAlongPathSource Source = EPCGUtilsDynMeshExtrudeAlongPathSource::Profile;

	/**
	 * Mesh source, used when the Builder pin is not connected. In @Data mode, a required @Data attribute on each path
	 * (Soft Object Path or String naming a Static Mesh asset, default @Data.Mesh); a missing attribute fails that path,
	 * the constant is not a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh", EditConditionHides))
	FPCGUtilsInputShorthandStaticMesh StaticMesh;

	/**
	 * The mesh axis that runs along the path. Its bounds min sits at a segment's start and its bounds max at the end.
	 * X: X runs along the path, Y is right, Z is up. Y: Y runs along the path, -X is right, Z is up. Z: Z runs along
	 * the path, Y is right, -X is up.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh", EditConditionHides))
	EPCGUtilsAxis ForwardAxis = EPCGUtilsAxis::X;

	// ── Size ──────────────────────────────────────────────────────────────────

	/**
	 * Cross-section size along the path's right axis (Y). In @Data mode, a required numeric @Data attribute on each
	 * path (default @Data.Width). Must be greater than 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FPCGUtilsInputShorthandDoubleAbs Width;

	/**
	 * Cross-section size along the path's up axis (Z). In @Data mode, a required numeric @Data attribute on each path
	 * (default @Data.Height). Must be greater than 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FPCGUtilsInputShorthandDoubleAbs Height;

	/**
	 * Fit To Width/Height scales the cross-section's bounds to Width x Height. Keep Mesh Size leaves the profile or
	 * mesh at the size it was made; Width and Height are then only the bounds a Builder is realized with. Point
	 * scale still applies in both.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsDynMeshExtrudeAlongPathSizing Sizing = EPCGUtilsDynMeshExtrudeAlongPathSizing::FitToSize;

	/** Each path point's scale multiplies the cross-section there: scale Y the width, scale Z the height. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bUsePointScale = true;

	// ── Shape ─────────────────────────────────────────────────────────────────

	/**
	 * On: the path between two points follows the cubic curve of their tangents, and middle vertices bend with it
	 * like a spline mesh. Off: straight segments.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bUseTangents = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsDynMeshExtrudeAlongPathOrientation Orientation = EPCGUtilsDynMeshExtrudeAlongPathOrientation::FollowPath;

	/**
	 * Close the two ends of an open path. Profile: needs a closed profile. Mesh: keeps the mesh's own front faces on
	 * the first segment and its back faces on the last. A closed path has no ends.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bCapEnds = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bFlipNormals = false;

	/** Edges sharper than this (degrees) keep split normals: profile edges, and welded seams of a mesh sweep. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0.0", ClampMax = "180.0"))
	double HardEdgeAngle = 60.0;

	// ── Corners ───────────────────────────────────────────────────────────────

	/**
	 * Mitre (default for new nodes): at a corner the cross-section lies on the bisector plane and is stretched by
	 * 1 / cos(turn / 2), so the swept shape keeps its width on both legs (a closed path's seam point is mitred too).
	 * Legacy: square to the bisector and unstretched, so thick shapes thin at corners; nodes saved before this setting
	 * existed load as Legacy. Mitre applies with Orientation Follow Path; Point Rotation uses each point's rotation as it is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Corners", meta = (PCG_Overridable))
	EPCGUtilsDynMeshExtrudeAlongPathCornerMode CornerMode = EPCGUtilsDynMeshExtrudeAlongPathCornerMode::Mitre;

	/**
	 * Largest stretch a mitred corner may get, as the ratio 1 / cos(turn / 2) (the same measure as an SVG stroke's
	 * miter limit: 1.414 at 90 degrees, 2 at 120, 4 at about 151). A sharper corner is stretched by this much only, so it
	 * is thinner than the legs there, and the node warns. Must be 1 or more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Corners",
		meta = (PCG_Overridable, ClampMin = "1.0", EditCondition = "CornerMode == EPCGUtilsDynMeshExtrudeAlongPathCornerMode::Mitre", EditConditionHides))
	double MitreLimit = 4.0;

	/**
	 * Degrees, 0 to 180. With Use Tangents on and tangents derived from the points (point data without Read Point
	 * Tangents), a point where the path turns by at least this much is a corner: the path runs straight into and out of
	 * it instead of curving round it, and it is mitred. Smaller turns stay curved, so a sampled arc stays smooth.
	 * Spline tangents and read tangents are used as given (a broken tangent is a corner whatever the angle). With Use
	 * Tangents off every point is a corner. 180 turns sharpening off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Corners",
		meta = (PCG_Overridable, ClampMin = "0.0", ClampMax = "180.0", EditCondition = "CornerMode == EPCGUtilsDynMeshExtrudeAlongPathCornerMode::Mitre", EditConditionHides))
	double SharpAngleThreshold = 60.0;

	// ── Path ──────────────────────────────────────────────────────────────────

	/**
	 * Optional @Data Boolean attribute on a point-data path marking it closed (the IsClosed convention of the module's
	 * path nodes). A path without it is open. A spline reports its own closed state.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path", meta = (PCG_Overridable))
	FName PathClosedAttributeName = TEXT("IsClosed");

	/** Point-data paths: read each point's tangents from two point attributes instead of deriving them from the neighbours. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path", meta = (PCG_Overridable))
	bool bReadPointTangents = false;

	/** Required Vector point attribute (world space) when Read Point Tangents is on: the tangent arriving at the point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path",
		meta = (PCG_Overridable, EditCondition = "bReadPointTangents", EditConditionHides))
	FName ArriveTangentAttributeName = TEXT("ArriveTangent");

	/** Required Vector point attribute (world space) when Read Point Tangents is on: the tangent leaving the point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path",
		meta = (PCG_Overridable, EditCondition = "bReadPointTangents", EditConditionHides))
	FName LeaveTangentAttributeName = TEXT("LeaveTangent");


	// ── Profile ───────────────────────────────────────────────────────────────

	/**
	 * Optional @Data Boolean attribute on the profile marking it open or closed. A profile without it is closed. The
	 * profile is read from its points' local Y and Z positions.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Profile",
		meta = (PCG_Overridable, EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile", EditConditionHides))
	FName ProfileClosedAttributeName = TEXT("IsClosed");

	/** Extra rings inside each segment. With Use Tangents on, more rings follow a curved segment more closely. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Profile",
		meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile", EditConditionHides))
	int32 RingsPerSegment = 0;

	/** UV units per world unit: U runs around the profile, V along the path, both by distance. Caps are planar. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Profile",
		meta = (PCG_Overridable, EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile", EditConditionHides))
	double UVScale = 0.01;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Profile",
		meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile", EditConditionHides))
	int32 MaterialID = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Profile",
		meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Profile", EditConditionHides))
	int32 CapMaterialID = 0;

	// ── Mesh ──────────────────────────────────────────────────────────────────

	/**
	 * How close to the mesh's bounds min / max plane (forward axis) a vertex must be to count as front / back, and how
	 * close two seam vertices must be to be welded as a pair. Mesh units.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh",
		meta = (PCG_Overridable, ClampMin = "0.0", EditCondition = "Source == EPCGUtilsDynMeshExtrudeAlongPathSource::Mesh", EditConditionHides))
	double PlaneTolerance = 0.1;


	// ── Output ────────────────────────────────────────────────────────────────

	/**
	 * Point-data paths and profiles: each point's $Color becomes vertex colour. A path point's colour tints the
	 * cross-section there and blends along the segment to the next point; a profile point's colour tints its line
	 * along the sweep. They multiply each other and any vertex colour the Builder or Static Mesh already has. Points
	 * that are all white (the default) change nothing and add no colour layer. Splines have no point colour.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable, DisplayName = "Point Color To Vertex Color"))
	bool bApplyPointColors = true;

	/** Copy every @Data attribute of the path onto its mesh. Tags are always carried. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bCopyDataAttributes = true;

	// ── Selections ────────────────────────────────────────────────────────────

	/** The end caps of an open path (region value 1). Faces natively. Nothing on a closed path or without Cap Ends. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Selections", meta = (DisplayName = "Caps"))
	FPCGUtilsDynMeshSelectorOutputSettings CapsOutput;

	/** Every swept face that is not a cap (region values 2, 3 and 4). Faces natively. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Selections", meta = (DisplayName = "Sides"))
	FPCGUtilsDynMeshSelectorOutputSettings SidesOutput;

	/** The edges where the caps meet the sides. Edges natively. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Selections", meta = (DisplayName = "Cap Rim"))
	FPCGUtilsDynMeshSelectorOutputSettings CapRimOutput;

	/**
	 * The rings where two segments meet: the welded seams of a mesh sweep, the rings at the path points of a profile
	 * sweep (not the extra Rings Per Segment). Edges natively; set the row's domain to vertices for the ring vertices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Selections", meta = (DisplayName = "Seams"))
	FPCGUtilsDynMeshSelectorOutputSettings SeamsOutput;

	/**
	 * Name of the extended PolyGroup layer (int32 per face) the Selection Outputs read, written on each mesh while an
	 * output is enabled: 1 = cap, 2 / 3 = side faces of even / odd segments, 4 = the last segment of a closed path with
	 * an odd segment count. Optional: None uses PCGUtils.Regions.<node path>.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Selections", AdvancedDisplay, meta = (PCG_Overridable, DisplayName = "Region Layer Name"))
	FName RegionLayerName = NAME_None;

	/** Every Selection Output this node offers, enabled or not. */
	void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const;
	/** The declared outputs that are enabled: the ones with a pin. */
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> GetEnabledSelectorOutputs() const;
	/** The layer the Selection Outputs read: Region Layer Name, or the automatic per-node name. */
	FName GetRegionLayerName() const;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertWorldToActorLocal = true;

	/** Before the named outputs (2026-12-15): a Caps face selection pin. Loaded into CapsOutput by PostLoad. */
	UPROPERTY()
	bool bOutputCaps = false;

	/** Before the named outputs (2026-12-15): a Seams vertex selection pin. Loaded into SeamsOutput by PostLoad. */
	UPROPERTY()
	bool bOutputSeams = false;

	/** Stamp each mesh with a new mesh ID and an operation count of 0 (see Mesh identity in the DynMesh docs). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay, meta = (PCG_Overridable))
	bool bWriteMeshID = true;

	/**
	 * Don't log this node's warnings: clamped mitre corners, seams merged by nearest position, and Cap Ends on an
	 * open profile. The mesh is built the same either way. Errors (a path or profile that can't be used) are still logged.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay, meta = (PCG_Overridable))
	bool bSuppressWarnings = false;

	/**
	 * Off on new nodes, and shown only while it is on. On: the whole Builder chain runs again for every segment, with the first
	 * shape fitted before the nodes after it run, so a bevel keeps its width. Off: each Builder is one finished mesh that is
	 * fitted as a whole. Nodes saved before 2026-12-18 load with this on and keep their result; untick it to switch.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Rerun Builder Chain (Legacy)", EditCondition="bRerunBuilderChain", EditConditionHides, HideEditConditionToggle))
	bool bRerunBuilderChain = false;

	/** The two @Data attributes the mesh identity is kept in. They are not copied from the path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Advanced", AdvancedDisplay,
		meta = (PCG_Overridable, ShowOnlyInnerProperties, EditCondition = "bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshExtrudeAlongPathElement : public IPCGDynamicMeshBaseElement
{
public:
	/** Loading static meshes, realizing Builders and resolving the target actor need the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
