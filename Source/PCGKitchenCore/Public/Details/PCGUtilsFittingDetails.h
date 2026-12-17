// Copyright Max Harris
// Fitting/alignment structures adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Serialization/ArchiveCrc32.h"

#include "PCGUtilsFittingDetails.generated.h"

UENUM(BlueprintType)
enum class EPCGUtilsAxisOrder : uint8
{
	XYZ = 0 UMETA(DisplayName = "X > Y > Z", ToolTip="(0) X > Y > Z", ActionIcon="AxisOrder_XYZ"),
	YZX = 1 UMETA(DisplayName = "Y > Z > X", ToolTip="(1) Y > Z > X", ActionIcon="AxisOrder_YZX"),
	ZXY = 2 UMETA(DisplayName = "Z > X > Y", ToolTip="(2) Z > X > Y", ActionIcon="AxisOrder_ZXY"),
	YXZ = 3 UMETA(DisplayName = "Y > X > Z", ToolTip="(3) Y > X > Z", ActionIcon="AxisOrder_YXZ"),
	ZYX = 4 UMETA(DisplayName = "Z > Y > X", ToolTip="(4) Z > Y > X", ActionIcon="AxisOrder_ZYX"),
	XZY = 5 UMETA(DisplayName = "X > Z > Y", ToolTip="(5) X > Z > Y", ActionIcon="AxisOrder_XZY")
};

UENUM(BlueprintType)
enum class EPCGUtilsMakeRotAxis : uint8
{
	X  = 0 UMETA(DisplayName = "X", ToolTip="(0) Main direction used for X (Forward)", ActionIcon="RotOrder_X"),
	XY = 1 UMETA(DisplayName = "X > Y", ToolTip="(1) Main direction used for X (Forward), second axis for Y (Right)", ActionIcon="RotOrder_XY"),
	XZ = 2 UMETA(DisplayName = "X > Z", ToolTip="(2) Main direction used for X (Forward), second axis for Z (Up)", ActionIcon="RotOrder_XZ"),
	Y  = 3 UMETA(DisplayName = "Y", ToolTip="(3) Main direction used for Y (Right)", ActionIcon="RotOrder_Y"),
	YX = 4 UMETA(DisplayName = "Y > X", ToolTip="(4) Main direction used for Y (Right), second axis for X (Forward)", ActionIcon="RotOrder_YX"),
	YZ = 5 UMETA(DisplayName = "Y > Z", ToolTip="(5) Main direction used for Y (Right), second axis for Z (Up)", ActionIcon="RotOrder_YZ"),
	Z  = 6 UMETA(DisplayName = "Z", ToolTip="(6) Main direction used for Z (Up)", ActionIcon="RotOrder_Z"),
	ZX = 7 UMETA(DisplayName = "Z > X", ToolTip="(7) Main direction used for Z (Up), second axis for X (Forward)", ActionIcon="RotOrder_ZX"),
	ZY = 8 UMETA(DisplayName = "Z > Y", ToolTip="(8) Main direction used for Z (Up), second axis for Y (Right)", ActionIcon="RotOrder_ZY")
};

/** Axis controls ported from PCGEx. The resolved rotation and inverse-remapped bounds describe the same volume. */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsFittingOrientation
{
	GENERATED_BODY()
	/** Primitive X/Y/Z take these target axes in order. Odd permutations correct the unused axis sign. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orientation", meta=(PCG_Overridable, InlineEnum))
	EPCGUtilsAxisOrder AxisOrder = EPCGUtilsAxisOrder::XYZ;
	/** Axes to preserve when constructing rotation after permutation. Two axes keep roll deterministic. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Orientation", meta=(PCG_Overridable, InlineEnum))
	EPCGUtilsMakeRotAxis RotationConstruction = EPCGUtilsMakeRotAxis::XY;
	FQuat GetRotation() const;
	bool Validate(FString& Error) const;
	/** Remaps rotation, signed scale and asymmetric bounds without changing the physical target volume. */
	void RemapTarget(FTransform& Frame, FBox& Bounds) const;
};
/** Whether a plane uses an authored transform or resolves a frame from its target geometry bounds. */
UENUM(BlueprintType)
enum class EPCGUtilsPlaneTransformMode : uint8
{
	Explicit UMETA(DisplayName="Explicit Transform"),
	BoundsRelative UMETA(DisplayName="Bounds Relative")
};

// The ActionIcon UMETA on each enumerator drives the inline icon-button row rendered by
// FPCGUtilsInlineEnumCustomization (PCGUtilsEditor). Icon set ported, with the enums, from
// PCGExtendedToolkit. Keep the values in sync with FPCGUtilsEditorStyle::RegisterActionIcons.

UENUM(BlueprintType)
enum class EPCGUtilsFitMode : uint8
{
	/** No scaling; the primitive keeps its native size (after LocalTransform). */
	None UMETA(DisplayName = "None", ActionIcon = "STF_None"),
	/** The same scale factor is applied to all three axes. */
	Uniform UMETA(DisplayName = "Uniform", ActionIcon = "STF_Uniform"),
	/** Each axis picks its own scale-to-fit strategy. */
	Individual UMETA(DisplayName = "Individual", ActionIcon = "STF_Individual")
};

UENUM(BlueprintType)
enum class EPCGUtilsScaleToFit : uint8
{
	/** Do not scale this axis. */
	None UMETA(DisplayName = "None", ActionIcon = "Fit_None"),
	/** Stretch to exactly fill the target bounds on this axis. */
	Fill UMETA(DisplayName = "Fill", ActionIcon = "Fit_Fill"),
	/** Use the smallest of the three per-axis fill ratios (keeps the primitive from overflowing any axis). */
	Min UMETA(DisplayName = "Min", ActionIcon = "Fit_Min"),
	/** Use the largest of the three per-axis fill ratios (guarantees the primitive fills at least one axis). */
	Max UMETA(DisplayName = "Max", ActionIcon = "Fit_Max"),
	/** Use the average of the three per-axis fill ratios. */
	Avg UMETA(DisplayName = "Average", ActionIcon = "Fit_Average")
};

UENUM(BlueprintType)
enum class EPCGUtilsJustifyFrom : uint8
{
	/** The min corner of the primitive's own bounds. */
	Min UMETA(DisplayName = "Min", ActionIcon = "From_Min"),
	/** The center of the primitive's own bounds. */
	Center UMETA(DisplayName = "Center", ActionIcon = "From_Center"),
	/** The max corner of the primitive's own bounds. */
	Max UMETA(DisplayName = "Max", ActionIcon = "From_Max"),
	/** The primitive's own local origin, unmoved. */
	Pivot UMETA(DisplayName = "Pivot", ActionIcon = "From_Pivot"),
	/** A fixed 0-1 fraction along the primitive's own bounds (0 = min, 0.5 = center, 1 = max). */
	Custom UMETA(DisplayName = "Custom", ActionIcon = "From_Custom")
};

UENUM(BlueprintType)
enum class EPCGUtilsJustifyTo : uint8
{
	/** Mirrors whichever anchor 'From' selected, onto the target bounds. */
	Same UMETA(DisplayName = "Same", ActionIcon = "To_Same"),
	/** The min corner of the target bounds. */
	Min UMETA(DisplayName = "Min", ActionIcon = "To_Min"),
	/** The center of the target bounds. */
	Center UMETA(DisplayName = "Center", ActionIcon = "To_Center"),
	/** The max corner of the target bounds. */
	Max UMETA(DisplayName = "Max", ActionIcon = "To_Max"),
	/** The seed's own local origin. */
	Pivot UMETA(DisplayName = "Pivot", ActionIcon = "To_Pivot"),
	/** A fixed 0-1 fraction along the target bounds (0 = min, 0.5 = center, 1 = max). */
	Custom UMETA(DisplayName = "Custom", ActionIcon = "To_Custom")
};

namespace PCGUtilsFitting
{
	/** Applies Builder's independent min/max inset semantics and clamps each axis before the bounds invert. */
	PCGKITCHENCORE_API void ApplyPadding(FBox& InOutBounds, const FVector& PaddingMin, const FVector& PaddingMax);

	/**
	 * Per-axis scale-to-fit factor resolution, shared by the uniform and per-axis-individual modes so the
	 * math has a single source of truth. MinMaxFit packs the three uniform options: X = Min, Y = Max, Z = Avg.
	 */
	PCGKITCHENCORE_API void ScaleToFitAxis(
		EPCGUtilsScaleToFit Fit, int32 Axis, const FVector& TargetScale, const FVector& TargetSize,
		const FVector& CandidateSize, const FVector& MinMaxFit, FVector& OutScale);

	/** Full three-axis scale-to-fit pass. No-op when Mode == None: OutScale is left untouched. */
	PCGKITCHENCORE_API void ScaleToFitAxes(
		EPCGUtilsFitMode Mode, EPCGUtilsScaleToFit UniformFit,
		EPCGUtilsScaleToFit FitX, EPCGUtilsScaleToFit FitY, EPCGUtilsScaleToFit FitZ,
		const FVector& TargetSize, const FVector& TargetScale, const FBox& InBounds, FVector& OutScale);

	/**
	 * Per-axis justification translation. FromValue/ToValue are normalized positions (0 = bounds min,
	 * 0.5 = center, 1 = bounds max), consumed only by the Custom modes (and by To == Same when From == Custom).
	 */
	PCGKITCHENCORE_API void JustifyAxis(
		EPCGUtilsJustifyFrom From, EPCGUtilsJustifyTo To, double FromValue, double ToValue, int32 Axis,
		const FVector& InCenter, const FVector& InSize, const FVector& OutCenter, const FVector& OutSize,
		FVector& OutTranslation);
}

USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsScaleToFitDetails
{
	GENERATED_BODY()

	/** How scaling is applied to fit within the seed's (padded) bounds. None keeps the authored size. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable))
	EPCGUtilsFitMode ScaleToFitMode = EPCGUtilsFitMode::None;

	/** Uniform scaling strategy. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
		meta = (PCG_Overridable, EditCondition = "ScaleToFitMode == EPCGUtilsFitMode::Uniform", EditConditionHides))
	EPCGUtilsScaleToFit ScaleToFit = EPCGUtilsScaleToFit::Min;

	/** Scaling strategy for the X axis when using Individual mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
		meta = (PCG_Overridable, EditCondition = "ScaleToFitMode == EPCGUtilsFitMode::Individual", EditConditionHides))
	EPCGUtilsScaleToFit ScaleToFitX = EPCGUtilsScaleToFit::None;

	/** Scaling strategy for the Y axis when using Individual mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
		meta = (PCG_Overridable, EditCondition = "ScaleToFitMode == EPCGUtilsFitMode::Individual", EditConditionHides))
	EPCGUtilsScaleToFit ScaleToFitY = EPCGUtilsScaleToFit::None;

	/** Scaling strategy for the Z axis when using Individual mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting",
		meta = (PCG_Overridable, EditCondition = "ScaleToFitMode == EPCGUtilsFitMode::Individual", EditConditionHides))
	EPCGUtilsScaleToFit ScaleToFitZ = EPCGUtilsScaleToFit::None;

	/** Resolves the fit scale factor for InBounds against a target of TargetSize*TargetScale. */
	void Process(const FVector& TargetSize, const FVector& TargetScale, const FBox& InBounds, FVector& OutScale) const;

	/** True when this axis is sized from the target bounds: neither the mode nor the axis' own strategy is None. */
	bool IsAxisFitted(int32 Axis) const;
};

USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsSingleJustifyDetails
{
	GENERATED_BODY()

	/** Reference point on the primitive being positioned. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable))
	EPCGUtilsJustifyFrom From = EPCGUtilsJustifyFrom::Center;

	/** Fixed 'From' position (0 = bounds min, 0.5 = center, 1 = bounds max). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment",
		meta = (PCG_Overridable, DisplayName = " |- From Value", EditCondition = "From == EPCGUtilsJustifyFrom::Custom", EditConditionHides))
	double FromValue = 0.5;

	/** Target point in the seed's bounds to align to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable))
	EPCGUtilsJustifyTo To = EPCGUtilsJustifyTo::Same;

	/** Fixed 'To' position (0 = bounds min, 0.5 = center, 1 = bounds max). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment",
		meta = (PCG_Overridable, DisplayName = " |- To Value", EditCondition = "To == EPCGUtilsJustifyTo::Custom", EditConditionHides))
	double ToValue = 0.5;

	void JustifyAxis(int32 Axis, const FVector& InCenter, const FVector& InSize, const FVector& OutCenter, const FVector& OutSize, FVector& OutTranslation) const;
};

USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsJustificationDetails
{
	GENERATED_BODY()

	/** Enable justification on the X axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bDoJustifyX = true;

	/** X axis justification settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, EditCondition = "bDoJustifyX"))
	FPCGUtilsSingleJustifyDetails JustifyX;

	/** Enable justification on the Y axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bDoJustifyY = true;

	/** Y axis justification settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, EditCondition = "bDoJustifyY"))
	FPCGUtilsSingleJustifyDetails JustifyY;

	/** Enable justification on the Z axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, InlineEditConditionToggle))
	bool bDoJustifyZ = true;

	/** Z axis justification settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Alignment", meta = (PCG_Overridable, EditCondition = "bDoJustifyZ"))
	FPCGUtilsSingleJustifyDetails JustifyZ;

	/** Resolves the translation that moves FittedBounds' justification anchor onto TargetBounds' anchor. */
	void Process(const FBox& TargetBounds, const FBox& FittedBounds, FVector& OutTranslation) const;
};

/**
 * Combines scale-to-fit, justification, padding, and a local pre-transform into the single placement
 * transform used to append a primitive at a seed. Ported from PCGExtendedToolkit's
 * FPCGExFittingDetailsHandler / FPCGExLeanScaleToFitDetails / FPCGExLeanJustificationDetails, adapted to take
 * the seed's transform/bounds directly as parameters instead of through a PCGExData::FFacade lookup.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsFittingDetails
{
	GENERATED_BODY()

	/**
	 * Reorients fitting axes while preserving the target volume. Padding uses target axes; fitting uses remapped axes.
	 * Not editable here: Builder | Refit and Builder | Retarget expose it as their own setting and write it in. Still
	 * saved, so a Builder node that set it before the option was removed keeps its placement.
	 */
	UPROPERTY()
	FPCGUtilsFittingOrientation Orientation;

	/** How to scale the primitive to fit within the seed's bounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsScaleToFitDetails ScaleToFit;

	/** How to align the primitive within the seed's bounds after scaling. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsJustificationDetails Justification;

	/**
	 * Moves the seed's local bounds *minimum* corner inwards (positive) or outwards (negative) per axis before
	 * fitting runs. Paired with PaddingMax so each side of each axis is independent - inset only the top of a
	 * seed, or only one side of X, which a single symmetric padding vector cannot express.
	 *
	 * Not present in PCGExtendedToolkit's fitting model. Added so several primitives built from the same seed
	 * bounds can differ only by how far each side is inset - a window frame, a wall of consistent thickness, or
	 * a stacked column section that starts partway up its seed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable))
	FVector PaddingMin = FVector::ZeroVector;

	/** Moves the seed's local bounds *maximum* corner inwards (positive) or outwards (negative) per axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable))
	FVector PaddingMax = FVector::ZeroVector;

	/** Offset/rotation/scale applied to the primitive's own local geometry before fitting is computed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Fitting", meta = (PCG_Overridable))
	FTransform LocalTransform = FTransform::Identity;

	/**
	 * Computes the final placement transform for a primitive whose native (unfitted) local bounds are
	 * CandidateBounds, being placed at a seed with the given local-space transform and bounds.
	 *
	 * UnfittedScale is seed scale that is already part of SeedLocalBounds rather than of SeedTransform (Copy Builders'
	 * Seed Scale: Apply To Bounds). A fitted axis gets it through the bounds; an axis with Scale To Fit None does not
	 * read their size, so it is scaled by it here and the seed's scale is kept either way.
	 */
	void ComputeLocalTransform(const FTransform& SeedTransform, const FBox& SeedLocalBounds, const FBox& CandidateBounds, FTransform& OutTransform,
		const FVector& UnfittedScale = FVector::OneVector) const;

	/**
	 * The placement with no seed to fit to (a Builder realised as authored): Origin composed with Local Transform only.
	 * Scale To Fit, Justification, Padding and Orientation all describe a relation to seed bounds, so none applies;
	 * the primitive keeps its authored size and its own pivot sits at Origin. Equals ComputeLocalTransform with Scale
	 * To Fit None, every Justify axis off, no padding and the default orientation.
	 */
	void ComputeAuthoredTransform(const FTransform& Origin, FTransform& OutTransform) const;
};

/**
 * Places an origin-sized frame relative to geometry bounds with the same justification, asymmetric padding,
 * and local-transform vocabulary used by Builder fitting. This is useful for infinite/implicit geometry such
 * as cutting planes, where scale-to-fit and candidate bounds have no meaning.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsBoundsRelativeTransformDetails
{
	GENERATED_BODY()

	/** Which point of the padded target bounds receives the frame origin, independently on each axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Alignment", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsJustificationDetails Alignment;

	/** Moves the target bounds minimum corner inward (positive) or outward (negative) before alignment. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Alignment", meta=(PCG_Overridable))
	FVector PaddingMin = FVector::ZeroVector;

	/** Moves the target bounds maximum corner inward (positive) or outward (negative) before alignment. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Alignment", meta=(PCG_Overridable))
	FVector PaddingMax = FVector::ZeroVector;

	/** Offset and rotation applied after alignment. For a plane, local Z is its normal. Scale is preserved. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Alignment", meta=(PCG_Overridable))
	FTransform LocalTransform = FTransform::Identity;

	/** Resolves a frame in the same local coordinate space as TargetBounds. */
	FTransform ComputeTransform(const FBox& TargetBounds) const;

	void AddToCrc(FArchiveCrc32& Ar) const;
};
