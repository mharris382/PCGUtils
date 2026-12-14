// Copyright Max Harris

#include "Target/PCGUtilsPainterPointValues.h"

#include "HAL/IConsoleManager.h"
#include "Hash/xxhash.h"
#include "Misc/ScopeLock.h"
#include "PCGContext.h"
#include "Target/PCGUtilsPainterPointsTarget.h"
#include "Target/PCGUtilsPainterTarget.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Utils/PCGLogErrors.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "PCGUtilsPainterPointValues"

namespace PCGUtilsPainterPointValuesPrivate
{
	static bool bEnabled = true;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("pcgutils.PainterPointValues.Enabled"),
		bEnabled,
		TEXT("1 (default): a Painter's values at one set of sample points are kept and shared, so several Selector | By Painter ")
		TEXT("nodes fed by one Painter resolve it once per target. 0: every selector resolves the Painter itself."));

	static int32 MaxEntries = 512;
	static FAutoConsoleVariableRef CVarMaxEntries(
		TEXT("pcgutils.PainterPointValues.MaxEntries"),
		MaxEntries,
		TEXT("Most Painter results kept for Selector | By Painter. Least recently used results are dropped first."));

	static int32 MaxMegabytes = 128;
	static FAutoConsoleVariableRef CVarMaxMegabytes(
		TEXT("pcgutils.PainterPointValues.MaxMegabytes"),
		MaxMegabytes,
		TEXT("Most memory, in megabytes, the Painter results kept for Selector | By Painter may hold together. ")
		TEXT("Least recently used results are dropped first; a result larger than the limit is never kept."));

	static FAutoConsoleCommand ClearCommand(
		TEXT("pcgutils.PainterPointValues.Clear"),
		TEXT("Drops every Painter result kept for Selector | By Painter."),
		FConsoleCommandDelegate::CreateLambda([]() { PCGUtilsPainter::ClearPainterPointValues(); }));

	/** The very Painter object and the content of the samples. */
	struct FPainterPointValuesKey
	{
		TWeakObjectPtr<const UPCGUtilsDynMeshPainterFactoryData> Painter;
		uint64 SamplesLow = 0;
		uint64 SamplesHigh = 0;
		int32 NumSamples = 0;

		bool operator==(const FPainterPointValuesKey& Other) const
		{
			// HasSameIndexAndSerialNumber: never resolves the object, so it is safe off the game thread.
			return Painter.HasSameIndexAndSerialNumber(Other.Painter) && SamplesLow == Other.SamplesLow
				&& SamplesHigh == Other.SamplesHigh && NumSamples == Other.NumSamples;
		}

		friend uint32 GetTypeHash(const FPainterPointValuesKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Painter), ::GetTypeHash(Key.SamplesLow ^ Key.SamplesHigh));
		}
	};

	struct FPainterPointValuesEntry
	{
		TSharedPtr<const PCGUtilsPainter::FPainterPointValues> Values;
		uint64 LastUsed = 0;
	};

	struct FPainterPointValuesStore
	{
		FCriticalSection Lock;
		TMap<FPainterPointValuesKey, FPainterPointValuesEntry> Entries;
		int64 Bytes = 0;
		uint64 Clock = 0;

		static FPainterPointValuesStore& Get()
		{
			static FPainterPointValuesStore Store;
			return Store;
		}

		static int64 SizeOf(const PCGUtilsPainter::FPainterPointValues& Values)
		{
			return static_cast<int64>(Values.GetAllocatedSize());
		}

		TSharedPtr<const PCGUtilsPainter::FPainterPointValues> Find(const FPainterPointValuesKey& Key)
		{
			FScopeLock Scope(&Lock);
			if (FPainterPointValuesEntry* Entry = Entries.Find(Key))
			{
				Entry->LastUsed = ++Clock;
				return Entry->Values;
			}
			return nullptr;
		}

		void Add(const FPainterPointValuesKey& Key, const TSharedPtr<const PCGUtilsPainter::FPainterPointValues>& Values)
		{
			const int64 MaxBytes = static_cast<int64>(FMath::Max(MaxMegabytes, 0)) * 1024 * 1024;
			const int64 NewBytes = SizeOf(*Values);
			if (MaxEntries <= 0 || NewBytes > MaxBytes)
			{
				return;
			}

			FScopeLock Scope(&Lock);
			if (Entries.Contains(Key))
			{
				// Another thread resolved the same key meanwhile; its values are the same.
				return;
			}

			// Results of Painters that are gone can never be asked for again.
			for (auto It = Entries.CreateIterator(); It; ++It)
			{
				if (It.Key().Painter.IsStale(/*bIncludingGarbage=*/true, /*bThreadsafeTest=*/true))
				{
					Bytes -= SizeOf(*It.Value().Values);
					It.RemoveCurrent();
				}
			}

			if (Entries.Num() + 1 > MaxEntries || Bytes + NewBytes > MaxBytes)
			{
				// Drop the least recently used until a quarter of each limit is free, so this is not done on every add.
				TArray<TPair<uint64, FPainterPointValuesKey>> ByAge;
				ByAge.Reserve(Entries.Num());
				for (const TPair<FPainterPointValuesKey, FPainterPointValuesEntry>& Pair : Entries)
				{
					ByAge.Emplace(Pair.Value.LastUsed, Pair.Key);
				}
				ByAge.Sort([](const TPair<uint64, FPainterPointValuesKey>& A, const TPair<uint64, FPainterPointValuesKey>& B) { return A.Key < B.Key; });
				const int32 TargetEntries = FMath::Max(0, (MaxEntries * 3) / 4 - 1);
				const int64 TargetBytes = FMath::Max<int64>(0, (MaxBytes * 3) / 4 - NewBytes);
				for (const TPair<uint64, FPainterPointValuesKey>& Oldest : ByAge)
				{
					if (Entries.Num() <= TargetEntries && Bytes <= TargetBytes)
					{
						break;
					}
					Bytes -= SizeOf(*Entries.FindChecked(Oldest.Value).Values);
					Entries.Remove(Oldest.Value);
				}
			}

			FPainterPointValuesEntry& Entry = Entries.Add(Key);
			Entry.Values = Values;
			Entry.LastUsed = ++Clock;
			Bytes += NewBytes;
		}

		void Clear()
		{
			FScopeLock Scope(&Lock);
			Entries.Reset();
			Bytes = 0;
		}
	};

	static std::atomic<int32> ResolveCount{ 0 };
}

TSharedPtr<const PCGUtilsPainter::FPainterPointValues> PCGUtilsPainter::EvaluatePainterAtPoints(
	FPCGContext* Context,
	const UPCGUtilsDynMeshPainterFactoryData* Painter,
	TConstArrayView<FVector> SamplePositions,
	TConstArrayView<FVector> SampleNormals)
{
	using namespace PCGUtilsPainterPointValuesPrivate;

	if (!Painter)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter", "Painter evaluation on points was given no Painter."), Context);
		return nullptr;
	}
	const int32 NumSamples = SamplePositions.Num();
	if (SampleNormals.Num() != NumSamples)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("CountMismatch", "Painter evaluation on points was given {0} sample positions and {1} sample normals; expected the same count."),
			FText::AsNumber(NumSamples), FText::AsNumber(SampleNormals.Num())), Context);
		return nullptr;
	}

	FPainterPointValuesKey Key;
	const bool bUseStore = bEnabled;
	if (bUseStore)
	{
		// FVector is three doubles with no padding, so its bytes are its content.
		FXxHash128Builder Builder;
		if (NumSamples > 0)
		{
			Builder.Update(SamplePositions.GetData(), static_cast<uint64>(NumSamples) * sizeof(FVector));
			Builder.Update(SampleNormals.GetData(), static_cast<uint64>(NumSamples) * sizeof(FVector));
		}
		const FXxHash128 Hash = Builder.Finalize();
		Key.Painter = Painter;
		Key.SamplesLow = Hash.HashLow;
		Key.SamplesHigh = Hash.HashHigh;
		Key.NumSamples = NumSamples;
		if (TSharedPtr<const FPainterPointValues> Kept = FPainterPointValuesStore::Get().Find(Key))
		{
			return Kept;
		}
	}

	FPCGUtilsPainterPointsTarget Target(Context, /*PointData=*/nullptr, SamplePositions, SampleNormals);
	if (!Target.IsValid())
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NoTarget", "Painter evaluation on points could not build the {0} sample points the Painter is evaluated on."),
			FText::AsNumber(NumSamples)), Context);
		return nullptr;
	}

	++ResolveCount;
	TSharedRef<FPainterPointValues> Values = MakeShared<FPainterPointValues>();
	Values->SetNum(NumSamples);
	FPainterPointValues& ValuesRef = Values.Get();
	if (!EvaluatePainterGraph(Target, Painter, nullptr, Context,
		[&ValuesRef](int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)
		{
			if (ValuesRef.IsValidIndex(VertexID))
			{
				ValuesRef[VertexID] = Value;
			}
		}))
	{
		return nullptr;
	}

	// A run that told the user something is not kept: handing it out again would hide the message next time.
#if WITH_EDITOR
	const bool bLoggedOnGraph = Context && Context->Node && Context->HasVisualLogs();
#else
	const bool bLoggedOnGraph = false;
#endif
	if (bUseStore && !bLoggedOnGraph)
	{
		FPainterPointValuesStore::Get().Add(Key, Values);
	}
	return Values;
}

int32 PCGUtilsPainter::GetPainterPointResolveCount()
{
	return PCGUtilsPainterPointValuesPrivate::ResolveCount.load();
}

void PCGUtilsPainter::ClearPainterPointValues()
{
	PCGUtilsPainterPointValuesPrivate::FPainterPointValuesStore::Get().Clear();
}

#undef LOCTEXT_NAMESPACE
