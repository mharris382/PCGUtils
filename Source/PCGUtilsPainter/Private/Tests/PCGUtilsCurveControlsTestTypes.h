// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Details/PCGUtilsCurveControls.h"

#include "PCGUtilsCurveControlsTestTypes.generated.h"

/**
 * Test only: the value names of every falloff enum the painters saved before 2026-12-10 (Distance, Bounds Brush and
 * Blur). Saved under a property named Falloff and read back as FPCGUtilsCurveControls, a value takes the engine's real
 * mismatched-tag path into FPCGUtilsCurveControls::SerializeFromMismatchedTag.
 */
UENUM()
enum class EPCGUtilsCurveControlsTestLegacyFalloff : uint8
{
	Hard,
	Uniform,
	Linear,
	Smooth,
	Power,
	Exponential,
	Gaussian,
	Curve
};

/** Test only: a falloff enum property as the painters saved it. */
USTRUCT()
struct FPCGUtilsCurveControlsTestLegacyEnumHolder
{
	GENERATED_BODY()

	UPROPERTY()
	EPCGUtilsCurveControlsTestLegacyFalloff Falloff = EPCGUtilsCurveControlsTestLegacyFalloff::Linear;
};

/** Test only: the Axis Gradient's curve asset pointer as it was saved, under its member name Curve. */
USTRUCT()
struct FPCGUtilsCurveControlsTestLegacyCurveHolder
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftObjectPtr<UCurveFloat> Curve;
};

/** Test only: both names in their current form. */
USTRUCT()
struct FPCGUtilsCurveControlsTestCurrentHolder
{
	GENERATED_BODY()

	UPROPERTY()
	FPCGUtilsCurveControls Falloff;

	UPROPERTY()
	FPCGUtilsCurveControls Curve;
};
