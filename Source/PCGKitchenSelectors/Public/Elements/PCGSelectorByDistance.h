// Copyright Max Harris
// Distance filter concepts adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"

#include "PCGSelectorByDistance.generated.h"

namespace PCGSelectorByDistancePins
{
	inline const FName TargetsLabel = TEXT("Targets");
}

/**
 * Selector | By Distance: selects what lies within (or beyond) a distance of the nearest point on the Targets pin.
 * Replaces the DynMesh-only Select | By Distance: its output is a Selector for any domain; wired onto a Voxel, DynMesh
 * or GC selector pin the matching Selector | To node is inserted, or set Domain here.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Distance Proximity Range Near Far Radius Closest elements sphere mesh in"))
class PCGKITCHENSELECTORS_API UPCGSelectorByDistanceSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorByDistance"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** A point is selected when "distance to the nearest target <Comparison> Distance" holds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrSmaller;

	/** The distance compared with, in world units. 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Distance",
		meta=(PCG_Overridable, ClampMin="0", Units="cm"))
	double Threshold = 100.0;

	/** Nearly Equal / Nearly Not Equal: how far apart two distances may be and still count as equal. 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", Units="cm", EditConditionHides,
			EditCondition="Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual"))
	double Tolerance = 0.001;

	/**
	 * What of each target point is measured to: its position (Center), a sphere round its bounds, or its oriented
	 * bounds box. Distance is always measured from the selected point's position.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Target Shape", meta=(PCG_Overridable))
	EPCGUtilsDistanceShape TargetShape = EPCGUtilsDistanceShape::Center;

	/** Sphere / Box Bounds: a position inside a target is at distance 0. Off: its distance to the target's surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="TargetShape != EPCGUtilsDistanceShape::Center", EditConditionHides))
	bool bOverlapIsZero = true;

	/** How a distance is measured: Euclidean (spheres), Manhattan (diamonds) or Chebyshev (cubes). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDistanceMetric Metric = EPCGUtilsDistanceMetric::Euclidean;

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
