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
	BoundsRelative UMETA(DisplayName="Bounds Relative", ToolTip="Origin Alignment puts the origin at the bottom, middle or top of the mesh along Axis.")
};

/** The shape of the gradient painter's field: what distance from the origin it measures. */
UENUM()
enum class EPCGUtilsGradientShape : uint8
{
	Linear UMETA(DisplayName="Linear", ToolTip="Distance along Axis from the origin (a plane sweep). Runs from Start to End."),
	Radial UMETA(DisplayName="Radial", ToolTip="Straight-line distance from the origin (a sphere). Uses Inner Radius and Radius; Axis only says which way Origin Alignment runs."),
	Cylindrical UMETA(DisplayName="Cylindrical", ToolTip="Distance from the infinite line through the origin along Axis (a cylinder). Uses Inner Radius and Radius.")
};

namespace PCGUtilsAxisGradientBounds
{
	/**
	 * What a Radius Relative of 1 reaches in a Radial or Cylindrical gradient: the largest distance from Origin (Radial) or from the line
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

	/** BoundsRelative: where on the mesh the origin sits, along Axis. Min = bottom, Center = middle, Max = top. */
	UPROPERTY()
	EPCGUtilsJustifyFrom Alignment = EPCGUtilsJustifyFrom::Min;

	UPROPERTY()
	FVector Axis = FVector::UpVector;

	UPROPERTY()
	EPCGUtilsGradientShape Shape = EPCGUtilsGradientShape::Linear;

	/** Radial and Cylindrical: distance at which the gradient is 1 (a multiple of FarthestCornerDistance with bDistancesRelativeToBounds). */
	UPROPERTY()
	float Radius = 100.0f;

	/** Radial and Cylindrical: distance at which the gradient is 0. */
	UPROPERTY()
	float InnerRadius = 0.0f;

	UPROPERTY()
	bool bDistancesRelativeToBounds = false;

	/** Linear: where the gradient is 0 and 1, in cm, or in lengths of the mesh along Axis with bDistancesRelativeToBounds. */
	UPROPERTY()
	float StartDistance = 0.0f;

	UPROPERTY()
	float EndDistance = 100.0f;

	/** Linear with bDistancesRelativeToBounds: cm added to the start and end. */
	UPROPERTY()
	float StartOffset = 0.0f;

	UPROPERTY()
	float EndOffset = 0.0f;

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
	/** Choosing an Origin Mode also sets Distances Relative To Bounds to match, and untouched offsets follow what they mean. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	/** Wires on the old Start and End Distance pins move to the pins that replaced them. */
	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif

	/** Converts nodes saved before the relative distances or the single Origin Alignment existed. */
	virtual void PostLoad() override;
	/** For PostLoad: the typed distances become the relative ones. */
	void MoveDistancesToRelative();
	/** For PostLoad: the alignment along Axis that matches an older per-axis one. */
	static EPCGUtilsJustifyFrom AlignmentAlongAxis(const FPCGUtilsJustificationDetails& PerAxis, const FVector& InAxis);

	UPCGDynMeshAxisGradientPainterProviderSettings();

	/**
	 * Linear (default): distance along Axis, from Start to End. Radial: distance from the origin, between
	 * Inner Radius and Radius. Cylindrical: distance from the line through the origin along Axis, between Inner Radius
	 * and Radius. Everything else (space, origin, remap, invert) is shared.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsGradientShape Shape = EPCGUtilsGradientShape::Linear;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSpace CoordinateSpace =
		EPCGUtilsDynMeshSpace::MeshLocal;

	/**
	 * Absolute: Origin is a position. Bounds Relative: Origin Alignment places it on the mesh. Choosing one in the panel
	 * also turns Distances Relative To Bounds on (Bounds Relative) or off (Absolute), so the gradient covers the mesh at
	 * once; change that setting afterwards to mix them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsAxisGradientOriginMode OriginMode = EPCGUtilsAxisGradientOriginMode::Absolute;

	/**
	 * Where on the mesh the gradient starts measuring, along Axis: Min is the bottom (default), Center the middle and Max
	 * the top. With Axis pointing sideways, "bottom" is the side Axis comes from. Measured on the whole mesh, not the selection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Origin Alignment", ValidEnumValues="Min, Center, Max",
			EditCondition="OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative", EditConditionHides))
	EPCGUtilsJustifyFrom Alignment = EPCGUtilsJustifyFrom::Min;

	/** The gradient origin, in Coordinate Space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="OriginMode == EPCGUtilsAxisGradientOriginMode::Absolute", EditConditionHides))
	FVector Origin = FVector::ZeroVector;

	/**
	 * Linear: direction the gradient runs. Cylindrical: direction of the line it measures from. Every shape: the direction
	 * Origin Alignment runs. Normalized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FVector Axis = FVector::UpVector;

	/**
	 * On: the Relative distances are used. Linear: 1 is the length of the whole mesh along Axis, so with the origin at the
	 * bottom 0 is the bottom and 1 the top. Radial and Cylindrical: 1 is the distance from the origin (or the axis line) to
	 * the farthest corner of the mesh's bounding box. Off: the distances are in cm.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bDistancesRelativeToBounds = false;

	/** Where the gradient is 0, in lengths of the mesh along Axis from the origin. With the origin at the bottom, 0 is the bottom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear && bDistancesRelativeToBounds", EditConditionHides))
	float StartDistanceRelative = 0.0f;

	/** Where the gradient is 1, in lengths of the mesh along Axis from the origin. With the origin at the bottom, 1 is the top. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear && bDistancesRelativeToBounds", EditConditionHides))
	float EndDistanceRelative = 1.0f;

	/** Adds Start Offset and End Offset, in cm, to the relative distances: for example 20 cm above the bottom to 10 cm below the top. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear && bDistancesRelativeToBounds", EditConditionHides))
	bool bUseAbsoluteDistancesAsOffset = false;

	/** Where the gradient is 0, in cm along Axis from the origin, or from Start Distance Relative when distances are relative to bounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear && (!bDistancesRelativeToBounds || bUseAbsoluteDistancesAsOffset)", EditConditionHides))
	float StartOffset = 0.0f;

	/** Where the gradient is 1, in cm along Axis from the origin, or from End Distance Relative when distances are relative to bounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Shape == EPCGUtilsGradientShape::Linear && (!bDistancesRelativeToBounds || bUseAbsoluteDistancesAsOffset)", EditConditionHides))
	float EndOffset = 100.0f;

	/**
	 * Radial and Cylindrical: distance in cm from the origin (or the axis line) at which the gradient is 0. Default 0, the
	 * centre. Must be less than Radius.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear && !bDistancesRelativeToBounds", EditConditionHides))
	float InnerRadius = 0.0f;

	/**
	 * Radial and Cylindrical: distance in cm from the origin (or the axis line) at which the gradient reaches 1. Must be
	 * greater than Inner Radius.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear && !bDistancesRelativeToBounds", EditConditionHides))
	float Radius = 100.0f;

	/**
	 * Radial and Cylindrical, Distances Relative To Bounds on: where the gradient is 0, as a fraction of the distance to the
	 * mesh's farthest corner. Must be less than Radius Relative.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear && bDistancesRelativeToBounds", EditConditionHides))
	float InnerRadiusRelative = 0.0f;

	/**
	 * Radial and Cylindrical, Distances Relative To Bounds on: where the gradient reaches 1, as a fraction of the distance to
	 * the mesh's farthest corner. Must be greater than Inner Radius Relative.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Shape != EPCGUtilsGradientShape::Linear && bDistancesRelativeToBounds", EditConditionHides))
	float RadiusRelative = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float GradientStart = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float GradientEnd = 1.0f;

	/**
	 * Shapes the 0..1 gradient (after Invert, before Gradient Start/End): Linear (default) leaves it unchanged; Smooth,
	 * Power, Exponential, Gaussian, Hard or Curve reshape it. Curve reads a curve drawn here or a Curve Float asset. Override
	 * pins: Falloff, Exponent, Steepness and Curve (a Curve Float asset path, which selects that curve, as the old Curve
	 * pin did). An older graph that set a curve asset loads with Falloff Curve and that asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Remap"))
	FPCGUtilsCurveControls Curve;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

#if WITH_EDITORONLY_DATA
	/** The per-axis alignment of nodes saved before the single Origin Alignment. Only read by PostLoad. */
	UPROPERTY()
	FPCGUtilsJustificationDetails OriginAlignment_DEPRECATED;
#endif

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
