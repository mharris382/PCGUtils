// Copyright Max Harris

#include "Utilities/PCGUtilsRandomSubset.h"

#include "Math/RandomStream.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsRandomSubset"

bool PCGUtilsRandomSubset::Validate(FPCGContext* Context, const FString& NodeTitle, const FPCGUtilsRandomSubsetSettings& Settings)
{
	if (Settings.Mode == EPCGUtilsRandomSubsetMode::Count && Settings.Count < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NegativeCount", "{0}: Random Count is {1}; expected 0 or more."),
			FText::FromString(NodeTitle), FText::AsNumber(Settings.Count)), Context);
		return false;
	}
	if (Settings.Mode == EPCGUtilsRandomSubsetMode::Percent && !(Settings.Percent >= 0.0 && Settings.Percent <= 100.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PercentRange", "{0}: Random Percent is {1}; expected a value from 0 to 100."),
			FText::FromString(NodeTitle), FText::AsNumber(Settings.Percent)), Context);
		return false;
	}
	return true;
}

int32 PCGUtilsRandomSubset::NumToKeep(const FPCGUtilsRandomSubsetSettings& Settings, int32 NumCandidates)
{
	if (NumCandidates <= 0)
	{
		return 0;
	}
	if (Settings.Mode == EPCGUtilsRandomSubsetMode::Count)
	{
		return FMath::Clamp(Settings.Count, 0, NumCandidates);
	}
	const double Share = FMath::Clamp(Settings.Percent, 0.0, 100.0) / 100.0;
	return FMath::Clamp(FMath::RoundToInt32(Share * NumCandidates), 0, NumCandidates);
}

void PCGUtilsRandomSubset::Pick(const FPCGUtilsRandomSubsetSettings& Settings, int32 Step, TArray<int32>& InOutCandidates)
{
	// Sorted first, so the pick depends on the candidates as a set, never on the order they were found in.
	InOutCandidates.Sort();
	const int32 Keep = NumToKeep(Settings, InOutCandidates.Num());
	if (Keep >= InOutCandidates.Num())
	{
		return;
	}

	// A partial Fisher-Yates: the first Keep slots end up a uniform random pick.
	FRandomStream Stream(HashCombineFast(GetTypeHash(Settings.Seed), GetTypeHash(Step)));
	for (int32 Index = 0; Index < Keep; ++Index)
	{
		InOutCandidates.Swap(Index, Stream.RandRange(Index, InOutCandidates.Num() - 1));
	}
	InOutCandidates.SetNum(Keep);
	InOutCandidates.Sort();
}

void PCGUtilsRandomSubset::AddToCrc(FArchiveCrc32& Ar, const FPCGUtilsRandomSubsetSettings& Settings)
{
	uint8 LocalMode = static_cast<uint8>(Settings.Mode);
	int32 LocalCount = Settings.Count;
	double LocalPercent = Settings.Percent;
	int32 LocalSeed = Settings.Seed;
	Ar << LocalMode << LocalCount << LocalPercent << LocalSeed;
}

FString PCGUtilsRandomSubset::Describe(const FPCGUtilsRandomSubsetSettings& Settings)
{
	return Settings.Mode == EPCGUtilsRandomSubsetMode::Count
		? FString::FromInt(Settings.Count)
		: FString::Printf(TEXT("%g%%"), Settings.Percent);
}

#undef LOCTEXT_NAMESPACE
