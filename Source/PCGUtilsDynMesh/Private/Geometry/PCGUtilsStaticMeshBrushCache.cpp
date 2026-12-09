// Copyright Max Harris

#include "Geometry/PCGUtilsStaticMeshBrushCache.h"

#include "Engine/StaticMesh.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "GeometryScript/MeshRepairFunctions.h"
#include "Hash/CityHash.h"
#include "StaticMeshResources.h"
#include "GeometryScript/MeshTransformFunctions.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeLock.h"
#include "Types/StaticMeshBrushTypes.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "PCGUtilsStaticMeshBrushCache"

namespace StaticMeshBrushCacheSettings
{
	static int32 MaxEntries = 256;
	static FAutoConsoleVariableRef CVarMaxEntries(
		TEXT("pcgutils.StaticMeshBrushCache.MaxEntries"),
		MaxEntries,
		TEXT("Most processed brush meshes, and separately most combined brush meshes, the Static Mesh Brush cache keeps. ")
		TEXT("Least recently used entries are dropped first."));

	static int32 MaxMegabytes = 2048;
	static FAutoConsoleVariableRef CVarMaxMegabytes(
		TEXT("pcgutils.StaticMeshBrushCache.MaxMegabytes"),
		MaxMegabytes,
		TEXT("Most memory, in megabytes, the Static Mesh cache's meshes may hold together (brush and combined entries). ")
		TEXT("Least recently used entries are dropped first; the newest entry is always kept. 0 or less means no byte limit."));

	static FAutoConsoleCommand ClearCommand(
		TEXT("pcgutils.StaticMeshBrushCache.Clear"),
		TEXT("Drops every cached Static Mesh Brush mesh. The next graph run rebuilds what it needs."),
		FConsoleCommandDelegate::CreateLambda([]() { FStaticMeshBrushCache::Get().Clear(); }));

	template <typename StructType>
	FString ExportStructText(const StructType& Value)
	{
		FString Text;
		StructType::StaticStruct()->ExportText(Text, &Value, nullptr, nullptr, PPF_None, nullptr);
		return Text;
	}
}

TArray<UMaterialInterface*> FStaticMeshBrushCachedMesh::ResolveMaterials() const
{
	TArray<UMaterialInterface*> Resolved;
	Resolved.Reserve(Materials.Num());
	for (const TWeakObjectPtr<UMaterialInterface>& Material : Materials)
	{
		Resolved.Add(Material.Get());
	}
	return Resolved;
}

FStaticMeshBrushCache& FStaticMeshBrushCache::Get()
{
	static FStaticMeshBrushCache Instance;
	return Instance;
}

FStaticMeshBrushMeshKey FStaticMeshBrushCache::MakeMeshKey(const UStaticMesh* StaticMesh, const FVector& Scale,
	const FStaticMeshBrushProcessing& Processing, bool bScaleAfterProcessing)
{
	FStaticMeshBrushMeshKey Key;
	Key.Mesh = TObjectKey<UStaticMesh>(StaticMesh);
	Key.Scale = Scale;
	Key.ProcessingText = StaticMeshBrushCacheSettings::ExportStructText(Processing);
	// The order only matters when something scale-dependent (simplification) runs at a scale other than one.
	Key.bScaleAfterProcessing = bScaleAfterProcessing && Processing.bSimplify && !Scale.Equals(FVector::OneVector, 0.0);
	Key.Hash = HashCombineFast(GetTypeHash(Key.Mesh), FCrc::MemCrc32(&Key.Scale, sizeof(Key.Scale)));
	Key.Hash = HashCombineFast(Key.Hash, FCrc::StrCrc32(*Key.ProcessingText));
	Key.Hash = HashCombineFast(Key.Hash, Key.bScaleAfterProcessing ? 1u : 0u);
	return Key;
}

uint64 FStaticMeshBrushCache::ComputeMeshFingerprint(const UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return 0;
	}

	uint64 Hash = 0x9E3779B97F4A7C15ull;
	auto Mix = [&Hash](uint64 Value) { Hash = CityHash128to64(Uint128_64(Hash, Value)); };

	const FStaticMeshRenderData* RenderData = StaticMesh->GetRenderData();
	Mix(reinterpret_cast<UPTRINT>(RenderData));
	if (RenderData)
	{
#if WITH_EDITORONLY_DATA
		Mix(CityHash64(reinterpret_cast<const char*>(*RenderData->DerivedDataKey), RenderData->DerivedDataKey.Len() * sizeof(TCHAR)));
#endif
		Mix(static_cast<uint64>(RenderData->LODResources.Num()));
		for (const FStaticMeshLODResources& LOD : RenderData->LODResources)
		{
			Mix(static_cast<uint64>(LOD.GetNumVertices()));
			Mix(static_cast<uint64>(LOD.GetNumTriangles()));
		}
	}

	const FBox Bounds = StaticMesh->GetBoundingBox();
	Mix(CityHash64(reinterpret_cast<const char*>(&Bounds.Min), sizeof(FVector)));
	Mix(CityHash64(reinterpret_cast<const char*>(&Bounds.Max), sizeof(FVector)));
#if WITH_EDITOR
	Mix(static_cast<uint64>(StaticMesh->GetNumSourceModels()));
	Mix(StaticMesh->IsHiResMeshDescriptionValid() ? 1ull : 0ull);
#endif
	return Hash;
}

FString FStaticMeshBrushCache::MakeCombineSettingsText(const FStaticMeshBrushCombineSettings& Settings)
{
	return StaticMeshBrushCacheSettings::ExportStructText(Settings);
}

void FStaticMeshBrushCache::FinalizeCombinedKey(FStaticMeshBrushCombinedKey& Key)
{
	uint32 Hash = FCrc::StrCrc32(*Key.SettingsText);
	for (const FStaticMeshBrushCombinedPart& Part : Key.Parts)
	{
		Hash = HashCombineFast(Hash, Part.MeshKey.Hash);
		Hash = HashCombineFast(Hash, FCrc::MemCrc32(&Part.Rotation, sizeof(Part.Rotation)));
		Hash = HashCombineFast(Hash, FCrc::MemCrc32(&Part.Translation, sizeof(Part.Translation)));
	}
	Key.Hash = Hash;
}

FStaticMeshBrushCombinedPart FStaticMeshBrushCache::MakeCombinedPart(const FStaticMeshBrushMeshKey& MeshKey, const FTransform& Relative)
{
	constexpr double TranslationStep = 0.001;
	constexpr double RotationStep = 1.0e-6;
	auto Snap = [](double Value, double Step)
	{
		const double Snapped = FMath::GridSnap(Value, Step);
		return Snapped == 0.0 ? 0.0 : Snapped; // -0.0 must hash like 0.0
	};

	FStaticMeshBrushCombinedPart Part;
	Part.MeshKey = MeshKey;

	const FVector3d Translation = Relative.GetTranslation();
	Part.Translation = FVector3d(Snap(Translation.X, TranslationStep), Snap(Translation.Y, TranslationStep), Snap(Translation.Z, TranslationStep));

	FQuat4d Rotation = Relative.GetRotation();
	Rotation.Normalize();
	// q and -q are the same rotation; pick one so they key identically.
	const double Sign = Rotation.W < 0.0 ? -1.0 : 1.0;
	Part.Rotation = FQuat4d(Snap(Sign * Rotation.X, RotationStep), Snap(Sign * Rotation.Y, RotationStep),
		Snap(Sign * Rotation.Z, RotationStep), Snap(Sign * Rotation.W, RotationStep));
	return Part;
}

bool FStaticMeshBrushCache::CombinedPartLess(const FStaticMeshBrushCombinedPart& A, const FStaticMeshBrushCombinedPart& B)
{
	if (A.MeshKey.Hash != B.MeshKey.Hash) { return A.MeshKey.Hash < B.MeshKey.Hash; }
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (A.Translation[Axis] != B.Translation[Axis]) { return A.Translation[Axis] < B.Translation[Axis]; }
	}
	if (A.Rotation.X != B.Rotation.X) { return A.Rotation.X < B.Rotation.X; }
	if (A.Rotation.Y != B.Rotation.Y) { return A.Rotation.Y < B.Rotation.Y; }
	if (A.Rotation.Z != B.Rotation.Z) { return A.Rotation.Z < B.Rotation.Z; }
	return A.Rotation.W < B.Rotation.W;
}

TSharedPtr<const FStaticMeshBrushCachedMesh> FStaticMeshBrushCache::FindOrBuildBrushMesh(UStaticMesh* StaticMesh,
	const FVector& Scale, const FStaticMeshBrushProcessing& Processing, FText& OutError, bool bScaleAfterProcessing)
{
	check(IsInGameThread());
	if (!StaticMesh)
	{
		OutError = LOCTEXT("NoMesh", "no Static Mesh is assigned");
		return nullptr;
	}

	ValidateMesh(StaticMesh);

	const bool bUnitScale = Scale.Equals(FVector::OneVector, 0.0);
	const FStaticMeshBrushMeshKey Key = MakeMeshKey(StaticMesh, Scale, Processing, bScaleAfterProcessing);

	{
		FScopeLock ScopeLock(&Lock);
		if (FBrushEntry* Entry = BrushEntries.Find(Key))
		{
			Entry->LastUsed = ++UseCounter;
			++Stats.BrushHits;
			return Entry->Result;
		}
		++Stats.BrushMisses;
	}

	// A scale other than one, where the scale can go on after processing: a scaled copy of the unit-scale entry, so
	// the asset is read (and simplified) once whatever scales it is used at. The copy is stored like any entry, so a
	// brush keeps one shared result per scale.
	TSharedPtr<FStaticMeshBrushCachedMesh> Built;
	if (!bUnitScale && (Key.bScaleAfterProcessing || !Processing.bSimplify))
	{
		const TSharedPtr<const FStaticMeshBrushCachedMesh> Unit = FindOrBuildBrushMesh(StaticMesh, FVector::OneVector, Processing, OutError, false);
		if (!Unit)
		{
			return nullptr;
		}

		UDynamicMesh* Working = NewObject<UDynamicMesh>(GetTransientPackage());
		Working->SetMesh(Unit->Mesh);
		UGeometryScriptLibrary_MeshTransformFunctions::ScaleMesh(Working, Scale, FVector::ZeroVector, true);

		Built = MakeShared<FStaticMeshBrushCachedMesh>();
		Built->Mesh = MoveTemp(*Working->ExtractMesh());
		Built->Materials = Unit->Materials;
		Built->Warnings = Unit->Warnings;
		FScopeLock ScopeLock(&Lock);
		++Stats.ScaledCopies;
	}
	else
	{
		Built = BuildBrushMesh(StaticMesh, Scale, Processing, OutError);
	}
	if (!Built)
	{
		return nullptr;
	}

	{
		FScopeLock ScopeLock(&Lock);
		FBrushEntry& Entry = BrushEntries.FindOrAdd(Key);
		TotalBytes -= Entry.Bytes;
		Entry.Result = Built;
		Entry.LastUsed = ++UseCounter;
		Entry.Bytes = static_cast<int64>(Built->Mesh.GetByteCount());
		TotalBytes += Entry.Bytes;
	}
	RecordFingerprint(StaticMesh);
	WatchMesh(StaticMesh);
	EvictIfNeeded();
	return Built;
}

TSharedPtr<const FStaticMeshBrushCachedMesh> FStaticMeshBrushCache::FindBrushMesh(const FStaticMeshBrushMeshKey& Key)
{
	FScopeLock ScopeLock(&Lock);
	if (FBrushEntry* Entry = BrushEntries.Find(Key))
	{
		Entry->LastUsed = ++UseCounter;
		++Stats.BrushHits;
		return Entry->Result;
	}
	return nullptr;
}

TSharedPtr<FStaticMeshBrushCachedMesh> FStaticMeshBrushCache::BuildBrushMesh(UStaticMesh* StaticMesh,
	const FVector& Scale, const FStaticMeshBrushProcessing& Processing, FText& OutError)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStaticMeshBrushCache::BuildBrushMesh);
	UDynamicMesh* Working = NewObject<UDynamicMesh>(GetTransientPackage());

	// Slot indices, not section indices, so material IDs line up with the asset's material list.
	EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
	UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshFromStaticMeshV2(
		StaticMesh, Working, FGeometryScriptCopyMeshFromAssetOptions(), Processing.SourceLOD, Outcome,
		/*bUseSectionMaterials=*/false);
	{
		FScopeLock ScopeLock(&Lock);
		++Stats.Reads;
	}
	if (Outcome != EGeometryScriptOutcomePins::Success)
	{
		OutError = FText::Format(LOCTEXT("CopyFailed",
			"Static Mesh '{0}' could not be read at the requested LOD (Geometry Script Copy Mesh From Static Mesh failed)"),
			FText::FromString(StaticMesh->GetPathName()));
		return nullptr;
	}

	if (Processing.bWeldEdges)
	{
		UGeometryScriptLibrary_MeshRepairFunctions::WeldMeshEdges(Working, FGeometryScriptWeldEdgesOptions());
	}

	if (!Scale.Equals(FVector::OneVector, 0.0))
	{
		UGeometryScriptLibrary_MeshTransformFunctions::ScaleMesh(Working, Scale, FVector::ZeroVector, true);
	}

	if (Processing.bSimplify
		&& (Processing.SimplifyAboveTriangleCount <= 0 || Working->GetTriangleCount() > Processing.SimplifyAboveTriangleCount))
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FStaticMeshBrushCache::Simplify);
		PCGUtilsDynMeshSimplify::ApplySimplify(Working, Processing.Simplify);
		FScopeLock ScopeLock(&Lock);
		++Stats.Simplifications;
	}

	TSharedPtr<FStaticMeshBrushCachedMesh> Result = MakeShared<FStaticMeshBrushCachedMesh>();
	Result->Mesh = MoveTemp(*Working->ExtractMesh());

	TArray<UMaterialInterface*> Materials;
	TArray<FName> SlotNames;
	UGeometryScriptLibrary_StaticMeshFunctions::GetMaterialListFromStaticMesh(StaticMesh, Materials, SlotNames);
	Result->Materials.Reserve(Materials.Num());
	for (UMaterialInterface* Material : Materials)
	{
		Result->Materials.Add(Material);
	}
	return Result;
}

bool FStaticMeshBrushCache::ValidateMesh(const UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return false;
	}

	const TObjectKey<UStaticMesh> MeshKey(StaticMesh);
	const uint64 Current = ComputeMeshFingerprint(StaticMesh);
	{
		FScopeLock ScopeLock(&Lock);
		const uint64* Recorded = Fingerprints.Find(MeshKey);
		if (!Recorded || *Recorded == Current)
		{
			return false;
		}
		++Stats.FingerprintInvalidations;
	}

	DropEntriesFor(MeshKey);
	OnInvalidated.Broadcast(StaticMesh);
	return true;
}

void FStaticMeshBrushCache::RecordFingerprint(const UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return;
	}
	const uint64 Fingerprint = ComputeMeshFingerprint(StaticMesh);
	FScopeLock ScopeLock(&Lock);
	Fingerprints.FindOrAdd(TObjectKey<UStaticMesh>(StaticMesh)) = Fingerprint;
}

TSharedPtr<const FStaticMeshBrushCachedMesh> FStaticMeshBrushCache::FindCombined(const FStaticMeshBrushCombinedKey& Key)
{
	// Every asset the key names must still be built as it was; a changed one drops this entry with the rest.
	TArray<TObjectKey<UStaticMesh>, TInlineAllocator<8>> Meshes;
	for (const FStaticMeshBrushCombinedPart& Part : Key.Parts)
	{
		Meshes.AddUnique(Part.MeshKey.Mesh);
	}
	for (const TObjectKey<UStaticMesh>& Mesh : Meshes)
	{
		ValidateMesh(Mesh.ResolveObjectPtr());
	}

	FScopeLock ScopeLock(&Lock);
	if (FCombinedEntry* Entry = CombinedEntries.Find(Key))
	{
		Entry->LastUsed = ++UseCounter;
		++Stats.CombinedHits;
		return Entry->Result;
	}
	++Stats.CombinedMisses;
	return nullptr;
}

void FStaticMeshBrushCache::StoreCombined(const FStaticMeshBrushCombinedKey& Key,
	TSharedPtr<const FStaticMeshBrushCachedMesh> Result, const TArray<UStaticMesh*>& Dependencies)
{
	check(IsInGameThread());
	if (!Result)
	{
		return;
	}

	{
		FScopeLock ScopeLock(&Lock);
		FCombinedEntry& Entry = CombinedEntries.FindOrAdd(Key);
		TotalBytes -= Entry.Bytes;
		Entry.Bytes = static_cast<int64>(Result->Mesh.GetByteCount());
		TotalBytes += Entry.Bytes;
		Entry.Result = MoveTemp(Result);
		Entry.LastUsed = ++UseCounter;
		Entry.Dependencies.Reset(Dependencies.Num());
		for (UStaticMesh* Dependency : Dependencies)
		{
			Entry.Dependencies.AddUnique(TObjectKey<UStaticMesh>(Dependency));
		}
	}
	for (UStaticMesh* Dependency : Dependencies)
	{
		WatchMesh(Dependency);
		if (Dependency)
		{
			FScopeLock ScopeLock(&Lock);
			if (!Fingerprints.Contains(TObjectKey<UStaticMesh>(Dependency)))
			{
				Fingerprints.Add(TObjectKey<UStaticMesh>(Dependency), ComputeMeshFingerprint(Dependency));
			}
		}
	}
	EvictIfNeeded();
}

void FStaticMeshBrushCache::WatchMesh(UStaticMesh* StaticMesh)
{
#if WITH_EDITOR
	if (!StaticMesh)
	{
		return;
	}

	FScopeLock ScopeLock(&Lock);
	const TObjectKey<UStaticMesh> MeshKey(StaticMesh);
	if (TPair<TWeakObjectPtr<UStaticMesh>, FDelegateHandle>* Existing = WatchedMeshes.Find(MeshKey))
	{
		if (Existing->Key.IsValid())
		{
			return;
		}
	}

	// A reimport, an edit in the Static Mesh editor, or a Geometry Script write to the asset all rebuild it and
	// broadcast this. The delegate dies with the asset, so a destroyed mesh needs no explicit unbind.
	const FDelegateHandle Handle = StaticMesh->GetOnMeshChanged().AddRaw(
		this, &FStaticMeshBrushCache::HandleMeshChanged, MeshKey);
	WatchedMeshes.Add(MeshKey, {StaticMesh, Handle});
#endif
}

void FStaticMeshBrushCache::HandleMeshChanged(TObjectKey<UStaticMesh> StaticMesh)
{
	DropEntriesFor(StaticMesh);
	OnInvalidated.Broadcast(StaticMesh.ResolveObjectPtr());
}

void FStaticMeshBrushCache::InvalidateMesh(const UStaticMesh* StaticMesh)
{
	if (!StaticMesh)
	{
		return;
	}
	DropEntriesFor(TObjectKey<UStaticMesh>(StaticMesh));
	OnInvalidated.Broadcast(StaticMesh);
}

void FStaticMeshBrushCache::DropEntriesFor(TObjectKey<UStaticMesh> StaticMesh)
{
	FScopeLock ScopeLock(&Lock);
	for (auto It = BrushEntries.CreateIterator(); It; ++It)
	{
		if (It.Key().Mesh == StaticMesh)
		{
			TotalBytes -= It.Value().Bytes;
			It.RemoveCurrent();
		}
	}
	for (auto It = CombinedEntries.CreateIterator(); It; ++It)
	{
		if (It.Value().Dependencies.Contains(StaticMesh))
		{
			TotalBytes -= It.Value().Bytes;
			It.RemoveCurrent();
		}
	}
	Fingerprints.Remove(StaticMesh);
}

void FStaticMeshBrushCache::Clear()
{
	{
		FScopeLock ScopeLock(&Lock);
		BrushEntries.Reset();
		CombinedEntries.Reset();
		Fingerprints.Reset();
		TotalBytes = 0;
#if WITH_EDITOR
		for (auto& Watched : WatchedMeshes)
		{
			if (UStaticMesh* StaticMesh = Watched.Value.Key.Get())
			{
				StaticMesh->GetOnMeshChanged().Remove(Watched.Value.Value);
			}
		}
#endif
		WatchedMeshes.Reset();
	}
	OnInvalidated.Broadcast(nullptr);
}

void FStaticMeshBrushCache::EvictIfNeeded()
{
	FScopeLock ScopeLock(&Lock);
	const int32 Limit = FMath::Max(1, StaticMeshBrushCacheSettings::MaxEntries);
	const int64 ByteLimit = StaticMeshBrushCacheSettings::MaxMegabytes > 0
		? static_cast<int64>(StaticMeshBrushCacheSettings::MaxMegabytes) * 1024 * 1024 : TNumericLimits<int64>::Max();

	// The least recently used entry of a map, or null when it is empty.
	auto FindOldest = [](auto& Map) -> decltype(&*Map.begin())
	{
		decltype(&*Map.begin()) Oldest = nullptr;
		for (auto& Pair : Map)
		{
			if (!Oldest || Pair.Value.LastUsed < Oldest->Value.LastUsed)
			{
				Oldest = &Pair;
			}
		}
		return Oldest;
	};
	auto EvictOldest = [this, &FindOldest](auto& Map)
	{
		if (auto* Oldest = FindOldest(Map))
		{
			TotalBytes -= Oldest->Value.Bytes;
			const auto OldestKey = Oldest->Key;
			Map.Remove(OldestKey);
		}
	};

	while (BrushEntries.Num() > Limit)
	{
		EvictOldest(BrushEntries);
	}
	while (CombinedEntries.Num() > Limit)
	{
		EvictOldest(CombinedEntries);
	}

	// Bytes are shared between both maps; the newest entry always stays, so one oversized mesh still serves its run.
	while (TotalBytes > ByteLimit && BrushEntries.Num() + CombinedEntries.Num() > 1)
	{
		auto* OldestBrush = FindOldest(BrushEntries);
		auto* OldestCombined = FindOldest(CombinedEntries);
		if (OldestBrush && (!OldestCombined || OldestBrush->Value.LastUsed < OldestCombined->Value.LastUsed))
		{
			EvictOldest(BrushEntries);
		}
		else
		{
			EvictOldest(CombinedEntries);
		}
	}

	// Stop tracking meshes that have been destroyed.
	for (auto It = WatchedMeshes.CreateIterator(); It; ++It)
	{
		if (!It.Value().Key.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

int32 FStaticMeshBrushCache::NumBrushEntries() const
{
	FScopeLock ScopeLock(&Lock);
	return BrushEntries.Num();
}

int32 FStaticMeshBrushCache::NumCombinedEntries() const
{
	FScopeLock ScopeLock(&Lock);
	return CombinedEntries.Num();
}

int64 FStaticMeshBrushCache::NumBytes() const
{
	FScopeLock ScopeLock(&Lock);
	return TotalBytes;
}

FStaticMeshBrushCacheStats FStaticMeshBrushCache::GetStats() const
{
	FScopeLock ScopeLock(&Lock);
	return Stats;
}

void FStaticMeshBrushCache::ResetStats()
{
	FScopeLock ScopeLock(&Lock);
	Stats = FStaticMeshBrushCacheStats();
}

#undef LOCTEXT_NAMESPACE
