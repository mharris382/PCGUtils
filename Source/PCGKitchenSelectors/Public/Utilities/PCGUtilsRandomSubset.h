// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsRandomSubset.generated.h"

struct FPCGContext;
class FArchiveCrc32;

/** How many of a set of candidates a random pick keeps. */
UENUM(BlueprintType)
enum class EPCGUtilsRandomSubsetMode : uint8
{
	/** A fixed number of them (all of them when there are fewer). */
	Count,
	/** A share of them, rounded to the nearest whole element. */
	Percent
};

/**
 * A seeded random pick of some of a set of candidates: Count of them, or Percent of them. Shared by every selector that
 * picks at random (Select | Random) and every selection decorator whose steps can be random (Select | Expand /
 * Contract, GC | Select | Contact and the GC hierarchy selectors), so they all read and behave the same.
 *
 * The pick depends only on the candidates (as a set), the seed and the step, never on the order the candidates were
 * found in: the same graph always picks the same elements.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENSELECTORS_API FPCGUtilsRandomSubsetSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsRandomSubsetMode Mode = EPCGUtilsRandomSubsetMode::Percent;

	/** How many candidates are kept. 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="Mode == EPCGUtilsRandomSubsetMode::Count", EditConditionHides))
	int32 Count = 1;

	/** The share of the candidates kept, 0 to 100. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="100", Units="Percent",
			EditCondition="Mode == EPCGUtilsRandomSubsetMode::Percent", EditConditionHides))
	double Percent = 50.0;

	/** Changes which candidates are picked, not how many. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	int32 Seed = 42;
};

namespace PCGUtilsRandomSubset
{
	/**
	 * Checks each setting on its own and logs the one that is out of range ("{NodeTitle}: Random Count is -1;
	 * expected 0 or more."). Returns false when any is.
	 */
	PCGKITCHENSELECTORS_API bool Validate(FPCGContext* Context, const FString& NodeTitle, const FPCGUtilsRandomSubsetSettings& Settings);

	/** How many of NumCandidates the settings keep. */
	PCGKITCHENSELECTORS_API int32 NumToKeep(const FPCGUtilsRandomSubsetSettings& Settings, int32 NumCandidates);

	/**
	 * Keeps a random NumToKeep of InOutCandidates and drops the rest. Step varies the pick between the steps of one
	 * operation (an Expand's first and second iteration pick independently). The result is sorted.
	 */
	PCGKITCHENSELECTORS_API void Pick(const FPCGUtilsRandomSubsetSettings& Settings, int32 Step, TArray<int32>& InOutCandidates);

	PCGKITCHENSELECTORS_API void AddToCrc(FArchiveCrc32& Ar, const FPCGUtilsRandomSubsetSettings& Settings);

	/** "50%" or "3", for a node's title information. */
	PCGKITCHENSELECTORS_API FString Describe(const FPCGUtilsRandomSubsetSettings& Settings);
}
