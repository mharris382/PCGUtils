// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Details/PCGUtilsCurveControls.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"

#include "PCGDynMeshDistancePainter.generated.h"

/** What a vertex closer to a point than Min Radius gets from that point. */
UENUM()
enum class EPCGUtilsPainterDistanceInsideMin : uint8
{
	SolidCore UMETA(DisplayName="Solid Core", ToolTip="Value At Min Radius, so the dot is filled."),
	OutOfRange UMETA(DisplayName="Out Of Range", ToolTip="The point is not in range, so the dot is a ring.")
};

/** One input point as the Distance Painter stores it: world transform and local bounds. */
USTRUCT()
struct FPCGUtilsPainterDistancePoint
{
	GENERATED_BODY()

	UPROPERTY()
	FTransform Transform = FTransform::Identity;

	UPROPERTY()
	FVector BoundsMin = -FVector::OneVector;

	UPROPERTY()
	FVector BoundsMax = FVector::OneVector;
};

/** Configuration of a Distance Painter: world-space points and how distance to them becomes a value. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters")
class PCGKITCHENPAINTER_API UPCGDynMeshDistancePainterFactoryData
	: public UPCGUtilsDynMeshPainterFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FPCGUtilsPainterDistancePoint> Points;

	UPROPERTY()
	EPCGUtilsDistanceShape Target = EPCGUtilsDistanceShape::Center;

	UPROPERTY()
	EPCGUtilsDistanceMetric Type = EPCGUtilsDistanceMetric::Euclidean;

	UPROPERTY()
	bool bOverlapIsZero = true;

	UPROPERTY()
	double MinRadius = 0.0;

	UPROPERTY()
	double MaxRadius = 200.0;

	UPROPERTY()
	EPCGUtilsPainterDistanceInsideMin InsideMinRadius = EPCGUtilsPainterDistanceInsideMin::SolidCore;

	/** The falloff, resolved (curve copied) so workers never touch a curve asset. */
	UPROPERTY()
	FPCGUtilsCurveControlsResolved Falloff;

	UPROPERTY()
	float ValueAtMinRadius = 1.0f;

	UPROPERTY()
	float ValueAtMaxRadius = 0.0f;

	UPROPERTY()
	float OutOfRangeValue = 0.0f;

	UPROPERTY()
	EPCGUtilsBlendOperator Blend = EPCGUtilsBlendOperator::Nearest;

	UPROPERTY()
	bool bClampValue = true;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshPainterOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Paints by distance from every vertex to the PCG points in range. Distance is measured to each point's center,
 * bounds sphere or oriented bounds box, as Euclidean, Manhattan or Chebyshev distance.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters", meta=(Keywords="Painter distance nearest point points radius range falloff ring dot mask DynMesh"))
class PCGKITCHENPAINTER_API UPCGDynMeshDistancePainterProviderSettings
	: public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshDistancePainterProviderSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshDistancePainter"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** Which part of each point distance is measured to. A vertex has no bounds, so there is no Source setting. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDistanceShape Target = EPCGUtilsDistanceShape::Center;

	/** How distance is measured. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDistanceMetric Type = EPCGUtilsDistanceMetric::Euclidean;

	/** A vertex inside a point's bounds sphere is at distance 0. Off, it is measured to the sphere's surface from inside. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Target==EPCGUtilsDistanceShape::SphereBounds", EditConditionHides))
	bool bOverlapIsZero = true;

	/** Distance at which the falloff starts (Value At Min Radius). Must be at most Max Radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range", meta=(PCG_Overridable, ClampMin="0"))
	double MinRadius = 0.0;

	/** Distance at which the falloff ends (Value At Max Radius). Points farther away are out of range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range", meta=(PCG_Overridable, ClampMin="0"))
	double MaxRadius = 200.0;

	/** What a vertex closer to a point than Min Radius gets from that point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range", meta=(PCG_Overridable))
	EPCGUtilsPainterDistanceInsideMin InsideMinRadius = EPCGUtilsPainterDistanceInsideMin::SolidCore;

	/**
	 * Shape of the blend from Value At Min Radius (t = 0) to Value At Max Radius (t = 1): Hard, Linear (default), Smooth,
	 * Power (Exponent), Exponential (Steepness), Gaussian or Curve. Override pins: Falloff, Exponent, Steepness and Curve
	 * (a Curve Float asset path, which selects that curve).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Range", meta=(PCG_Overridable))
	FPCGUtilsCurveControls Falloff;

	/** Value a point gives at Min Radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Value", meta=(PCG_Overridable))
	float ValueAtMinRadius = 1.0f;

	/** Value a point gives at Max Radius. 1 to 0 is a soft dot, 0 to 1 a ring, 1 to 1 a hard dot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Value", meta=(PCG_Overridable))
	float ValueAtMaxRadius = 0.0f;

	/** Value of a vertex with no point in range. Separate from the in-range values. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Value", meta=(PCG_Overridable))
	float OutOfRangeValue = 0.0f;

	/** How the values of several points in range of one vertex combine. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Value", meta=(PCG_Overridable, DisplayName="Overlapping Points"))
	EPCGUtilsBlendOperator Blend = EPCGUtilsBlendOperator::Nearest;

	/** Clamp the final value to [0,1]. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Value", meta=(PCG_Overridable, DisplayName="Clamp Value"))
	bool bClampValue = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

#if WITH_EDITORONLY_DATA
	/** Before 2026-12-10: Power exponent, now Falloff.Exponent. Copied in PostLoad. */
	UPROPERTY(meta=(DeprecatedProperty, DeprecationMessage="Use Falloff.Exponent."))
	float Exponent_DEPRECATED = 2.0f;

	/** Before 2026-12-10: Exponential rate, now Falloff.Steepness. Copied in PostLoad. */
	UPROPERTY(meta=(DeprecatedProperty, DeprecationMessage="Use Falloff.Steepness."))
	float Steepness_DEPRECATED = 4.0f;

	/** Before 2026-12-10: the Curve falloff's curve, now Falloff.Curve. Copied in PostLoad. */
	UPROPERTY(meta=(DeprecatedProperty, DeprecationMessage="Use Falloff.Curve."))
	FRuntimeFloatCurve FalloffCurve_DEPRECATED;

	/** Copies the pre-2026-12-10 Exponent, Steepness and Falloff Curve into Falloff. PostLoad calls it for older saves. */
	void MigrateLegacyFalloffProperties();
#endif

	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;

#if WITH_EDITOR
	/** Plain override labels for the curve asset (Curve). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	virtual void GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const override;
	virtual bool CanDynamicallyTrackKeys() const override { return true; }
#endif

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
