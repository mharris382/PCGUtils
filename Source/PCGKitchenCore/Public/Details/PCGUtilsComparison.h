// Copyright Max Harris
// Numeric comparison concepts adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).
// Dot comparison settings adapted from PCGExtendedToolkit (FPCGExDotComparisonDetails),
// Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Metadata/PCGAttributePropertySelector.h"

#include "PCGUtilsComparison.generated.h"

/** Shared numeric comparison used by PCGUtils predicates (DynMesh selectors, bevel face angles, ...). */
UENUM(BlueprintType)
enum class EPCGUtilsComparison : uint8
{
	StrictlyEqual UMETA(DisplayName="Equal"),
	StrictlyNotEqual UMETA(DisplayName="Not Equal"),
	EqualOrGreater UMETA(DisplayName="Greater or Equal"),
	EqualOrSmaller UMETA(DisplayName="Less or Equal"),
	StrictlyGreater UMETA(DisplayName="Greater"),
	StrictlySmaller UMETA(DisplayName="Less"),
	NearlyEqual UMETA(DisplayName="Nearly Equal"),
	NearlyNotEqual UMETA(DisplayName="Nearly Not Equal")
};

namespace PCGUtilsComparison
{
	FORCEINLINE bool Compare(double A, double B, double Tolerance,
		EPCGUtilsComparison Comparison)
	{
		switch (Comparison)
		{
		case EPCGUtilsComparison::StrictlyEqual: return A == B;
		case EPCGUtilsComparison::StrictlyNotEqual: return A != B;
		case EPCGUtilsComparison::EqualOrGreater: return A >= B;
		case EPCGUtilsComparison::EqualOrSmaller: return A <= B;
		case EPCGUtilsComparison::StrictlyGreater: return A > B;
		case EPCGUtilsComparison::StrictlySmaller: return A < B;
		case EPCGUtilsComparison::NearlyEqual: return FMath::IsNearlyEqual(A, B, Tolerance);
		case EPCGUtilsComparison::NearlyNotEqual: return !FMath::IsNearlyEqual(A, B, Tolerance);
		default: return false;
		}
	}

	FORCEINLINE const TCHAR* GetOperator(EPCGUtilsComparison Comparison)
	{
		switch (Comparison)
		{
		case EPCGUtilsComparison::StrictlyEqual: return TEXT("==");
		case EPCGUtilsComparison::StrictlyNotEqual: return TEXT("!=");
		case EPCGUtilsComparison::EqualOrGreater: return TEXT(">=");
		case EPCGUtilsComparison::EqualOrSmaller: return TEXT("<=");
		case EPCGUtilsComparison::StrictlyGreater: return TEXT(">");
		case EPCGUtilsComparison::StrictlySmaller: return TEXT("<");
		case EPCGUtilsComparison::NearlyEqual: return TEXT("~=");
		case EPCGUtilsComparison::NearlyNotEqual: return TEXT("!~=");
		default: return TEXT("?");
		}
	}
}

class FArchiveCrc32;
class UPCGData;

/** How a direction threshold is written. */
UENUM()
enum class EPCGUtilsAngularDomain : uint8
{
	Scalar UMETA(DisplayName="Scalar", ToolTip="The threshold is a dot product: 1 same direction, 0 perpendicular, -1 opposite."),
	Degrees UMETA(DisplayName="Degrees", ToolTip="The threshold is an angle: 0 same direction, 90 perpendicular, 180 opposite.")
};

/**
 * Compares how closely two directions agree against a threshold. The threshold is a constant or an attribute,
 * written as a dot product or as an angle.
 *
 * A signed comparison maps both sides through (1 + dot) / 2 before comparing, so the operators read the same
 * way in either domain; an unsigned comparison compares magnitudes, treating opposite directions as the same.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsDotComparison
{
	GENERATED_BODY()

	FPCGUtilsDotComparison();

	/** Whether thresholds are dot products (-1 to 1) or angles in degrees (0 to 180). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable))
	EPCGUtilsAngularDomain Domain = EPCGUtilsAngularDomain::Scalar;

	/** How the measured agreement is compared with the threshold. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	/** Compare magnitudes, so a direction and its opposite count as the same. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable))
	bool bUnsignedComparison = false;

	/** Whether the threshold is the constant below or is read from an attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable, DisplayName="Threshold Input"))
	EPCGUtilsPointInputValueType ThresholdInput = EPCGUtilsPointInputValueType::Constant;

	/**
	 * Attribute the threshold is read from. Numeric (double), read as a dot product or as degrees according to
	 * Domain. Required when Threshold Input is Attribute, unused otherwise. Which data it is read from is stated
	 * by the node that owns this setting.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Threshold (Attr)",
			EditCondition="ThresholdInput != EPCGUtilsPointInputValueType::Constant", EditConditionHides))
	FPCGAttributePropertyInputSelector ThresholdAttribute;

	/** Threshold as a dot product. 1 same direction, 0 perpendicular, -1 opposite. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Scalar", ClampMin=-1, ClampMax=1,
			EditCondition="ThresholdInput == EPCGUtilsPointInputValueType::Constant && Domain == EPCGUtilsAngularDomain::Scalar", EditConditionHides))
	double DotConstant = 0.9;

	/** How far from the threshold still counts as equal, for the Nearly Equal comparisons, as a dot product. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Tolerance (Dot)", ClampMin=0, ClampMax=1,
			EditCondition="(Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual) && Domain == EPCGUtilsAngularDomain::Scalar", EditConditionHides))
	double DotTolerance = 0.1;

	/** Threshold as an angle. 0 same direction, 90 perpendicular, 180 opposite. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Degrees", ClampMin=0, ClampMax=180, Units="Degrees",
			EditCondition="ThresholdInput == EPCGUtilsPointInputValueType::Constant && Domain == EPCGUtilsAngularDomain::Degrees", EditConditionHides))
	double DegreesConstant = 25.0;

	/** How far from the threshold still counts as equal, for the Nearly Equal comparisons, as an angle. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Tolerance (Degrees)", ClampMin=0, ClampMax=180, Units="Degrees",
			EditCondition="(Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual) && Domain == EPCGUtilsAngularDomain::Degrees", EditConditionHides))
	double DegreesTolerance = 5.0;

	/** The constant threshold as a dot product, whichever domain it was written in. */
	double GetConstantDot() const;

	/** Tolerance in the space Test compares in. */
	double GetComparisonTolerance() const;

	/** Whether a measured dot product passes against a threshold that is already a dot product. */
	bool Test(double Dot, double ThresholdDot) const;

	/**
	 * One threshold, as a dot product, for each of Count elements of Data. A constant threshold fills the array
	 * and needs no data. An attribute with a single value (a Data-domain attribute, say) is given to every element.
	 * Returns false and says why in OutError when the attribute cannot be read or holds a value outside the domain.
	 */
	bool ResolveThresholds(const UPCGData* Data, int32 Count, TArray<double>& OutThresholdDots, FText& OutError) const;

	void AddToCrc(FArchiveCrc32& Ar) const;
};
