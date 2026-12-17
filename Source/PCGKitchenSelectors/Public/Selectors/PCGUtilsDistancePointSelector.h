// Copyright Max Harris
// Distance filter concepts adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsDistancePointSelector.generated.h"

class UPCGBasePointData;

/**
 * The By Distance point selector: measures from each point's position to the nearest target (a target point's
 * centre, bounding sphere or oriented bounding box, as TargetShape says) and selects the points whose distance
 * passes Comparison against Threshold. Reads transforms only, so it never asks an element point set for real point
 * data. No targets selects nothing.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsDistancePointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	/** The target points, in world space. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> TargetPointData;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrSmaller;

	/** World units. */
	UPROPERTY()
	double Threshold = 100.0;

	/** For Nearly Equal / Nearly Not Equal. */
	UPROPERTY()
	double Tolerance = 0.001;

	UPROPERTY()
	EPCGUtilsDistanceShape TargetShape = EPCGUtilsDistanceShape::Center;

	/** Sphere / Box Bounds: a position inside the target is at distance 0 (otherwise, its distance to the surface). */
	UPROPERTY()
	bool bOverlapIsZero = true;

	UPROPERTY()
	EPCGUtilsDistanceMetric Metric = EPCGUtilsDistanceMetric::Euclidean;

	/** Reads the targets once. Warns (once) about targets whose bounds are inside out; they are skipped. */
	virtual bool Prepare(FPCGContext* InContext) override;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;

	/** One target, ready to measure to. */
	struct FTarget
	{
		FTransform Transform;
		FVector BoundsMin = FVector::ZeroVector;
		FVector BoundsMax = FVector::ZeroVector;
	};
	struct FPrepared
	{
		TArray<FTarget> Targets;
		int32 NumSkipped = 0;
	};

	/** The distance from WorldPosition to Target, as Shape, Overlap Is Zero and Metric say. */
	static double DistanceTo(const FTarget& Target, const FVector& WorldPosition, EPCGUtilsDistanceShape Shape,
		bool bOverlapIsZero, EPCGUtilsDistanceMetric Metric);

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

private:
	TSharedPtr<const FPrepared> BuildPrepared() const;

	/** Set by Prepare, never changed after. */
	TSharedPtr<const FPrepared> Prepared;
};
