// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Types/PCGUtilsDynMeshSpace.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Curves/CurveFloat.h"
#include "Details/PCGUtilsCurveControls.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "PCGDynMeshAxisGradientPainter.generated.h"

/** Where the Axis Gradient origin comes from. */
UENUM()
enum class EPCGUtilsAxisGradientOriginMode : uint8
{
	Absolute UMETA(DisplayName="Absolute", ToolTip="Origin is a position in the gradient's coordinate space."),
	BoundsRelative UMETA(DisplayName="Bounds Relative", ToolTip="Origin Alignment picks a point of the mesh's bounding box on each axis; Origin is added to it as an offset.")
};

/** The shape of the gradient painter's field: what distance from the origin it measures. */
UENUM()
enum class EPCGUtilsGradientShape : uint8
{
	Linear UMETA(DisplayName="Linear", ToolTip="Distance along Axis from the origin (a plane sweep). Uses Start and End Distance."),
	Radial UMETA(DisplayName="Radial", ToolTip="Straight-line distance from the origin (a sphere). Uses Inner Radius and Radius; Axis is not used."),
	Cylindrical UMETA(DisplayName="Cylindrical", ToolTip="Distance from the infinite line through the origin along Axis (a cylinder). Uses Inner Radius and Radius.")
};

namespace PCGUtilsAxisGradientBounds
{
	/** How Measure found the span. */
	enum class ESpanCase : uint8
	{
		/** The line through the origin crosses the box; the span is where the ray leaves it. */
		Direct,
		/** The line through the origin misses the box; the nearest parallel line that touches it was used. */
		Shifted,
		/** The box lies wholly behind the origin, so the ray never leaves it; the box's thickness along the axis was used. */
		Behind
	};

	/**
	 * The distance from Origin, along unit Axis, at which the ray leaves Box through its far side.
	 * If the line through Origin misses Box, the nearest parallel line that touches Box is used instead (distance
	 * still measured along Axis, from Origin's position on that line). If Box is entirely behind the origin, returns the
	 * box's thickness along the line. Never negative. OutLineOrigin receives the origin moved onto the line used.
	 */
	PCGKITCHENPAINTER_API double Measure(const FBox& Box, const FVector& Origin, const FVector& Axis, ESpanCase* OutCase = nullptr,
		FVector* OutLineOrigin = nullptr);

	/**
	 * The length one unit of a bounds-relative Start/End stands for, under Range Fit: Fill = AxisSpan (Measure's answer),
	 * Min / Max / Avg = the box's smallest / largest / average side, None = 1. OutOffset receives where along the axis
	 * a one-unit range starts, for Min / Max / Avg: 0, half of (AxisSpan - unit) or all of it, for Justify Min / Center /
	 * Max (any other value counts as Min). Fill and None always give 0.
	 */
	PCGKITCHENPAINTER_API double FitUnit(const FBox& Box, double AxisSpan, EPCGUtilsScaleToFit Fit, EPCGUtilsJustifyTo Justify,
		double& OutOffset);

	/**
	 * The Fill length of a Radial or Cylindrical gradient: the largest distance from Origin (Radial) or from the line
	 * through Origin along unit Axis (Cylindrical) to any corner of Box. 0 for an invalid box or for Linear.
	 */
	PCGKITCHENPAINTER_API double FarthestCornerDistance(const FBox& Box, const FVector& Origin, const FVector& Axis, EPCGUtilsGradientShape Shape);
}

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters")
class PCGKITCHENPAINTER_API UPCGDynMeshAxisGradientPainterFactoryData
	: public UPCGUtilsDynMeshPainterFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FVector Origin = FVector::ZeroVector;

	UPROPERTY()
	EPCGUtilsAxisGradientOriginMode OriginMode = EPCGUtilsAxisGradientOriginMode::Absolute;

	UPROPERTY()
	FPCGUtilsJustificationDetails OriginAlignment;

	UPROPERTY()
	FVector Axis = FVector::UpVector;

	UPROPERTY()
	EPCGUtilsGradientShape Shape = EPCGUtilsGradientShape::Linear;

	/** Radial and Cylindrical: distance at which the gradient is 1 (a multiple of the fit length with bDistancesRelativeToBounds). */
	UPROPERTY()
	float Radius = 100.0f;

	/** Radial and Cylindrical: distance at which the gradient is 0. */
	UPROPERTY()
	float InnerRadius = 0.0f;

	UPROPERTY()
	bool bDistancesRelativeToBounds = false;

	/** With bDistancesRelativeToBounds: which length of the box one unit of Start/End is. Fill = the axis span (default). */
	UPROPERTY()
	EPCGUtilsScaleToFit RangeFit = EPCGUtilsScaleToFit::Fill;

	/** With a RangeFit other than Fill and None: where a one-unit range sits inside the axis span (Min, Center, Max). */
	UPROPERTY()
	EPCGUtilsJustifyTo RangeJustify = EPCGUtilsJustifyTo::Min;

	UPROPERTY()
	float StartDistance = 0.0f;

	UPROPERTY()
	float EndDistance = 100.0f;
	
	UPROPERTY()
	float GradientStart = 0.0f;

	UPROPERTY()
	float GradientEnd = 1.0f;
	
	/** The remap applied to the 0..1 gradient after Invert, resolved (curve copied). Linear leaves it unchanged. */
	UPROPERTY()
	FPCGUtilsCurveControlsResolved Remap;

	UPROPERTY()
	bool bInvert = false;

	UPROPERTY()
	EPCGUtilsDynMeshSpace CoordinateSpace =
		EPCGUtilsDynMeshSpace::MeshLocal;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshPainterOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Creates a clamped scalar gradient: Linear along an axis, Radial from a point, or Cylindrical from a line. The origin
 * can be absolute or placed on the mesh's bounding box, and the distances can be fractions of the box.
 *
 * Three palette entries, one class: Painter | Linear Gradient (Shape Linear; "axis" is a search keyword),
 * Painter | Radial Gradient and Painter | Cylindrical Gradient. The node title follows Shape.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters", meta=(Keywords="DynMesh Painter axis gradient ramp linear height radial sphere spherical cylindrical cylinder distance"))
class PCGKITCHENPAINTER_API UPCGDynMeshAxisGradientPainterProviderSettings
	: public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshAxisGradientPainter"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
	/** Plain override labels for the remap curve asset (Curve, as before it became Curve Controls). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	virtual void GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const override;
	virtual bool CanDynamicallyTrackKeys() const override { return true; }
#endif

	UPCGDynMeshAxisGradientPainterProviderSettings();

	/**
	 * Linear (default): distance along Axis, between Start and End Distance. Radial: distance from the origin, between
	 * Inner Radius and Radius. Cylindrical: distance from the line through the origin along Axis, between Inner Radius
	 * and Radius. Everything else (space, origin, remap, invert) is shared.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsGradientShape Shape = EPCGUtilsGradientShape::Linear;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSpace CoordinateSpace =
		EPCGUtilsDynMeshSpace::MeshLocal;

	/** Absolute: Origin is a position. Bounds Relative: Origin Alignment places it on the mesh's bounding box. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsAxisGradientOriginMode OriginMode = EPCGUtilsAxisGradientOriginMode::Absolute;

	/**
	 * Per axis, the point of the mesh's bounding box (in Coordinate Space) the origin sits on. Use To: Min, Center,
	 * Max, or Custom (0 = min, 1 = max); an axis that is off stays at 0. The box is the whole mesh's, not the selection's.
	 * From only matters through To = Same.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative", EditConditionHides))
	FPCGUtilsJustificationDetails OriginAlignment;

	/** Absolute: the gradient origin. Bounds Relative: an offset added to the aligned point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FVector Origin = FVector::ZeroVector;

	/** Linear: direction the gradient runs. Cylindrical: direction of the line it measures from. Normalized. Not used by Radial. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape != EPCGUtilsGradientShape::Radial", EditConditionHides))
	FVector Axis = FVector::UpVector;

	/**
	 * The distances become multiples of a length of the mesh's bounding box. Linear: Start and End are multiples of the
	 * span, the distance a ray from the origin along Axis travels before it leaves the box through the far side (origin
	 * at the bottom with Axis up: 0 = bottom, 1 = top; an origin whose line misses the box measures along the nearest
	 * parallel line that touches it). Radial and Cylindrical: Inner Radius and Radius are multiples of the largest
	 * distance from the origin (Radial) or from the axis line (Cylindrical) to a corner of the box, so 1 reaches the
	 * farthest corner. Range Fit can pick another length.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range", meta=(PCG_Overridable))
	bool bDistancesRelativeToBounds = false;

	/**
	 * Which length of the mesh's bounding box (in Coordinate Space, the whole mesh's box) one unit of Start/End is.
	 * Fill (default, the behaviour before 2026-12-08): the span along Axis described above, so 0..1 runs from the origin
	 * to where the axis leaves the box. Min / Max / Average: the box's smallest / largest / average side length, whatever
	 * the axis, so meshes of different proportions get the same gradient rate; Range Justify places that range inside the
	 * axis span. None: one unit is one distance unit from the origin, the same as Distances Relative To Bounds off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, EditCondition="bDistancesRelativeToBounds", EditConditionHides))
	EPCGUtilsScaleToFit RangeFit = EPCGUtilsScaleToFit::Fill;

	/**
	 * With Range Fit Min, Max or Average, where the 0..1 range sits inside the axis span (from the origin to where the axis
	 * leaves the box): Min starts it at the origin, Center centres it in the span, Max ends it where the axis leaves the box.
	 * A range longer than the span overhangs in the same way (Center overhangs both ends equally).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, ValidEnumValues="Min, Center, Max",
			EditCondition="bDistancesRelativeToBounds && RangeFit != EPCGUtilsScaleToFit::Fill && RangeFit != EPCGUtilsScaleToFit::None", EditConditionHides))
	EPCGUtilsJustifyTo RangeJustify = EPCGUtilsJustifyTo::Min;

	/** Linear: distance along Axis where the gradient is 0 (a multiple of the span when Distances Relative To Bounds is on). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear", EditConditionHides))
	float StartDistance = 0.0f;

	/** Linear: distance along Axis where the gradient is 1 (a multiple of the span when Distances Relative To Bounds is on). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear", EditConditionHides))
	float EndDistance = 100.0f;

	/**
	 * Radial and Cylindrical: distance from the origin (or the axis line) at which the gradient is 0. Default 0, the
	 * centre. A multiple of the fit length when Distances Relative To Bounds is on. Must be less than Radius.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear", EditConditionHides))
	float InnerRadius = 0.0f;

	/**
	 * Radial and Cylindrical: distance from the origin (or the axis line) at which the gradient reaches 1. A multiple of
	 * the fit length when Distances Relative To Bounds is on. Must be greater than Inner Radius.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear", EditConditionHides))
	float Radius = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Remap", meta=(PCG_Overridable))
	float GradientStart = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Remap", meta=(PCG_Overridable))
	float GradientEnd = 1.0f;

	/**
	 * Shapes the 0..1 gradient (after Invert, before Gradient Start/End): Linear (default) leaves it unchanged; Smooth,
	 * Power, Exponential, Gaussian, Hard or Curve reshape it. Curve reads a curve drawn here or a Curve Float asset. Override
	 * pins: Falloff, Exponent, Steepness and Curve (a Curve Float asset path, which selects that curve, as the old Curve
	 * pin did). An older graph that set a curve asset loads with Falloff Curve and that asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Remap", meta=(PCG_Overridable, DisplayName="Remap"))
	FPCGUtilsCurveControls Curve;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Remap", meta=(PCG_Overridable))
	bool bInvert = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
