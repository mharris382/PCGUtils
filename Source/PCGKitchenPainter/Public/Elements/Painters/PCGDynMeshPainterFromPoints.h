// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Details/PCGUtilsCurveControls.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Metadata/PCGAttributePropertySelector.h"

#include "PCGDynMeshPainterFromPoints.generated.h"

UENUM()
enum class EPCGUtilsDynMeshPainterRadiusSource : uint8
{
	Bounds UMETA(DisplayName="Point Bounds"),
	Attribute UMETA(DisplayName="Attribute")
};

USTRUCT()
struct FPCGUtilsDynMeshPreparedPaintPoint
{
	GENERATED_BODY()

	/** Point transform used by bounds-fitted oriented ellipsoids. */
	UPROPERTY()
	FTransform WorldTransform = FTransform::Identity;

	UPROPERTY()
	FVector LocalBoundsCenter = FVector::ZeroVector;

	UPROPERTY()
	FVector LocalOuterRadii = FVector::OneVector;

	/** Uniform world-space radius used by Attribute mode. */
	UPROPERTY()
	float OuterRadius = 1.0f;

	/** Inner core as a fraction of the outer shape. */
	UPROPERTY()
	float InnerRadiusFraction = 0.0f;

	UPROPERTY()
	float FalloffPower = 1.0f;

	UPROPERTY()
	float Value = 0.0f;

	UPROPERTY()
	bool bUseBoundsShape = true;
};

/** A scalar field made from prepared per-point spherical or ellipsoidal brushes in PCG world space. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters")
class PCGKITCHENPAINTER_API UPCGDynMeshPainterFromPointsFactoryData
	: public UPCGUtilsDynMeshPainterFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FPCGUtilsDynMeshPreparedPaintPoint> Points;

	UPROPERTY()
	FPCGAttributePropertyInputSelector ValueSelector;

	UPROPERTY()
	EPCGUtilsDynMeshPainterRadiusSource RadiusSource =
		EPCGUtilsDynMeshPainterRadiusSource::Bounds;

	UPROPERTY()
	FPCGAttributePropertyInputSelector RadiusSelector;

	UPROPERTY()
	bool bUseInnerRadius = false;

	UPROPERTY()
	FPCGAttributePropertyInputSelector InnerRadiusSelector;

	UPROPERTY()
	bool bUseFalloffPowerAttribute = true;

	UPROPERTY()
	FPCGAttributePropertyInputSelector FalloffPowerSelector;

	UPROPERTY()
	float ConstantFalloffPower = 1.0f;

	/** The falloff, resolved (curve copied) so workers never touch a curve asset. */
	UPROPERTY()
	FPCGUtilsCurveControlsResolved Falloff;

	UPROPERTY()
	EPCGUtilsBlendOperator Reduction = EPCGUtilsBlendOperator::Max;

	UPROPERTY()
	bool bClampValue = true;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshPainterOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Converts PCG points into reusable per-point spherical or ellipsoidal scalar brushes. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters", meta=(Keywords="Painter bounds point points brush stroke radius falloff DynMesh"))
class PCGKITCHENPAINTER_API UPCGDynMeshPainterFromPointsProviderSettings
	: public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshPainterFromPointsProviderSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPainterFromPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** Scalar value read once per input point while the Painter is prepared. Defaults to $Density. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGAttributePropertyInputSelector ValueSelector;

	/** How the brushes covering one vertex combine: Max, Min, Add or Multiply. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ValidEnumValues="Max, Min, Add, Multiply"))
	EPCGUtilsBlendOperator Reduction = EPCGUtilsBlendOperator::Max;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Clamp Value"))
	bool bClampValue = true;

	/** Point Bounds creates an oriented ellipsoid from each point's transform and local bounds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Radius", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPainterRadiusSource RadiusSource =
		EPCGUtilsDynMeshPainterRadiusSource::Bounds;

	/** Per-point uniform world-space outer radius. Defaults to the Radius attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Radius",
		meta=(PCG_Overridable, EditCondition="RadiusSource==EPCGUtilsDynMeshPainterRadiusSource::Attribute", EditConditionHides))
	FPCGAttributePropertyInputSelector RadiusSelector;

	/** Enable a solid inner core before the falloff begins. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Radius", meta=(PCG_Overridable))
	bool bUseInnerRadius = false;

	/** Per-point world-space inner radius. Defaults to the InnerRadius attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Radius",
		meta=(PCG_Overridable, EditCondition="bUseInnerRadius", EditConditionHides))
	FPCGAttributePropertyInputSelector InnerRadiusSelector;

	/**
	 * Shape of the weight from the inner core (or the centre) out to the brush edge: the weight is 1 - Falloff(t), with t 0
	 * at the core and 1 at the edge. Hard gives full weight everywhere inside the brush. Default Smooth. Override pins:
	 * Falloff, Exponent, Steepness and Curve (a Curve Float asset path, which selects that curve).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Falloff", meta=(PCG_Overridable))
	FPCGUtilsCurveControls Falloff = FPCGUtilsCurveControls(EPCGUtilsFalloff::Smooth);

	/** Read a per-point exponent for the falloff curve. Defaults to $Steepness. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Falloff",
		meta=(PCG_Overridable, EditCondition="UsesFalloffPower()"))
	bool bUseFalloffPowerAttribute = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Falloff",
		meta=(PCG_Overridable, EditCondition="UsesFalloffPower() && bUseFalloffPowerAttribute", EditConditionHides))
	FPCGAttributePropertyInputSelector FalloffPowerSelector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Falloff",
		meta=(PCG_Overridable, ClampMin="0.0001", EditCondition="UsesFalloffPower() && !bUseFalloffPowerAttribute", EditConditionHides))
	float ConstantFalloffPower = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	/** Every falloff but Hard is raised to the per-point power. */
	UFUNCTION()
	bool UsesFalloffPower() const { return Falloff.Falloff != EPCGUtilsFalloff::Hard; }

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
