// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Details/PCGUtilsFloatCurveInput.h"

#include "PCGUtilsDynMeshCurveInputTestTypes.generated.h"

/**
 * Test only: a property named Curve as a topology node saved it before 2026-12-09 (a plain FRuntimeFloatCurve). Saved
 * with tagged serialization and read back as FPCGUtilsCurveInputTestCurrentHolder, it takes the engine's real
 * mismatched-tag path into FPCGUtilsFloatCurveInput::SerializeFromMismatchedTag.
 */
USTRUCT()
struct FPCGUtilsCurveInputTestLegacyHolder
{
	GENERATED_BODY()

	UPROPERTY()
	FRuntimeFloatCurve Curve;
};

/** Test only: the same property name in its current form. */
USTRUCT()
struct FPCGUtilsCurveInputTestCurrentHolder
{
	GENERATED_BODY()

	UPROPERTY()
	FPCGUtilsFloatCurveInput Curve;
};
