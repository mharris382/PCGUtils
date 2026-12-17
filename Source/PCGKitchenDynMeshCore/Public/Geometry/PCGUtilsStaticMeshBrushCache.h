// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "UObject/ObjectKey.h"

class UMaterialInterface;
class UStaticMesh;
struct FStaticMeshBrushProcessing;
struct FStaticMeshBrushCombineSettings;

/**
 * Identifies one processed brush mesh by what it is made from: the Static Mesh asset, the world scale baked into it,
 * and the processing settings. Two brush components with the same inputs share one entry, and a component that a
 * Blueprint construction script re-creates finds its entry again.
 */
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushMeshKey
{
	TObjectKey<UStaticMesh> Mesh;
	FVector3d Scale = FVector3d::OneVector;
	/** The processing settings exported as text, so equal keys mean equal settings rather than equal hashes. */
	FString ProcessingText;
	/**
	 * True when the processing runs on the asset at its own size and Scale is applied to the processed result, so every
	 * scale of one asset shares one processing pass. Only set when it changes the result (simplifying at a scale other
	 * than one); otherwise both orders give the same mesh and the key says false.
	 */
	bool bScaleAfterProcessing = false;
	uint32 Hash = 0;

	bool operator==(const FStaticMeshBrushMeshKey& Other) const
	{
		return Hash == Other.Hash && Mesh == Other.Mesh && Scale == Other.Scale
			&& bScaleAfterProcessing == Other.bScaleAfterProcessing && ProcessingText == Other.ProcessingText;
	}
	friend uint32 GetTypeHash(const FStaticMeshBrushMeshKey& Key) { return Key.Hash; }
};

/** One brush inside a combined result: its processed mesh and where it sits in the combiner's frame. */
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCombinedPart
{
	FStaticMeshBrushMeshKey MeshKey;
	FQuat4d Rotation = FQuat4d::Identity;
	FVector3d Translation = FVector3d::ZeroVector;

	bool operator==(const FStaticMeshBrushCombinedPart& Other) const
	{
		return MeshKey == Other.MeshKey && Rotation == Other.Rotation && Translation == Other.Translation;
	}
};

/** Identifies one combined result: every brush in order, where each sits, and the combine settings. */
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCombinedKey
{
	TArray<FStaticMeshBrushCombinedPart> Parts;
	FString SettingsText;
	uint32 Hash = 0;

	bool operator==(const FStaticMeshBrushCombinedKey& Other) const
	{
		return Hash == Other.Hash && SettingsText == Other.SettingsText && Parts == Other.Parts;
	}
	friend uint32 GetTypeHash(const FStaticMeshBrushCombinedKey& Key) { return Key.Hash; }
};

/** A cached mesh. Material IDs index Materials. Immutable once stored; callers copy Mesh before changing it. */
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCachedMesh
{
	UE::Geometry::FDynamicMesh3 Mesh;
	TArray<TWeakObjectPtr<UMaterialInterface>> Materials;
	/** Problems found while building. Kept so a cache hit reports them again instead of hiding them. */
	TArray<FText> Warnings;

	TArray<UMaterialInterface*> ResolveMaterials() const;
};

/** Running counts of what the cache did, for logs and tests. Reset with ResetStats(). */
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCacheStats
{
	/** Brush mesh requests answered from a stored entry. */
	int64 BrushHits = 0;
	/** Brush mesh requests that had to build (a read, or a scaled copy of a stored entry). */
	int64 BrushMisses = 0;
	/** Static Mesh reads (Copy Mesh From Static Mesh calls). */
	int64 Reads = 0;
	/** Simplifications run while building brush meshes. */
	int64 Simplifications = 0;
	/** Scaled copies made from a stored unit-scale entry instead of reading the asset again. */
	int64 ScaledCopies = 0;
	int64 CombinedHits = 0;
	int64 CombinedMisses = 0;
	/** Asset changes found by comparing the asset's build fingerprint, without an OnMeshChanged broadcast. */
	int64 FingerprintInvalidations = 0;
};

/**
 * Session cache of processed Static Mesh meshes (for Static Mesh Brushes and Get Static Mesh Data) and of combined
 * (self-unioned) sets.
 *
 * Entries are keyed by content, not by component. An entry is dropped when the Static Mesh asset it read reports a
 * change (OnMeshChanged: reimport, edit), or when the asset's build fingerprint (render data, its derived data key, LOD
 * and triangle counts, bounds) no longer matches the one recorded when the entry was built, which catches rebuilds that
 * do not broadcast. Least recently used entries are evicted past pcgutils.StaticMeshBrushCache.MaxEntries (per map)
 * or pcgutils.StaticMeshBrushCache.MaxMegabytes (both maps together). pcgutils.StaticMeshBrushCache.Clear empties it.
 * Nothing is saved to disk.
 *
 * Threading: lookups (FindBrushMesh, FindCombined, the counters) are safe from any thread. Building reads the asset
 * (mesh descriptions load lazily and are not thread-safe), so FindOrBuildBrushMesh and StoreCombined are game thread only.
 */
class PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCache
{
public:
	static FStaticMeshBrushCache& Get();

	static FStaticMeshBrushMeshKey MakeMeshKey(const UStaticMesh* StaticMesh, const FVector& Scale,
		const FStaticMeshBrushProcessing& Processing, bool bScaleAfterProcessing = false);

	/**
	 * A 64-bit summary of how the asset is currently built: its render data (identity and, in the editor, derived data
	 * key), LOD count, per-LOD vertex and triangle counts, bounds and source model state. A rebuild or reimport that
	 * changes the geometry changes it.
	 */
	static uint64 ComputeMeshFingerprint(const UStaticMesh* StaticMesh);
	static FString MakeCombineSettingsText(const FStaticMeshBrushCombineSettings& Settings);
	static void FinalizeCombinedKey(FStaticMeshBrushCombinedKey& Key);

	/**
	 * A part placed at Relative's rotation and translation (its scale belongs in MeshKey). Relative placements are
	 * recomputed from world transforms, so moving or rotating a whole group perturbs them in the last few bits:
	 * they are snapped to a fine grid (0.001 cm, 1e-6 of a quaternion component) so the key stays stable. Place the
	 * geometry with the part's snapped values, so the key always describes the cached mesh exactly.
	 */
	static FStaticMeshBrushCombinedPart MakeCombinedPart(const FStaticMeshBrushMeshKey& MeshKey, const FTransform& Relative);

	/** Orders parts by content, then placement, so a key and its union do not depend on the order parts were found in. */
	static bool CombinedPartLess(const FStaticMeshBrushCombinedPart& A, const FStaticMeshBrushCombinedPart& B);

	/**
	 * Returns the processed mesh for a brush: the Static Mesh read at the requested LOD, welded when asked, scaled by
	 * Scale, then simplified when asked. Builds and stores it on a miss. Returns null and sets OutError when the mesh
	 * could not be read.
	 *
	 * With bScaleAfterProcessing the asset is processed once at its own size, stored, and each other scale is a scaled
	 * copy of that entry: one read and one simplification per asset and processing, whatever the scales. Without
	 * simplification the two orders give the same mesh, so a scale other than one is always a scaled copy of the
	 * unit-scale entry, never a second read. Game thread only.
	 */
	TSharedPtr<const FStaticMeshBrushCachedMesh> FindOrBuildBrushMesh(UStaticMesh* StaticMesh, const FVector& Scale,
		const FStaticMeshBrushProcessing& Processing, FText& OutError, bool bScaleAfterProcessing = false);

	/** A stored brush mesh, or null. Never builds. Safe from any thread. */
	TSharedPtr<const FStaticMeshBrushCachedMesh> FindBrushMesh(const FStaticMeshBrushMeshKey& Key);

	/**
	 * Compares the asset's build fingerprint with the one recorded when its entries were built and drops them (then
	 * broadcasts OnInvalidated) when it changed. Called by every lookup that names an asset; public for callers that
	 * look up combined entries by key. Returns true when entries were dropped.
	 */
	bool ValidateMesh(const UStaticMesh* StaticMesh);

	TSharedPtr<const FStaticMeshBrushCachedMesh> FindCombined(const FStaticMeshBrushCombinedKey& Key);

	/** Stores a combined result. Dependencies are the Static Meshes it was built from; a change to any of them drops it. */
	void StoreCombined(const FStaticMeshBrushCombinedKey& Key, TSharedPtr<const FStaticMeshBrushCachedMesh> Result,
		const TArray<UStaticMesh*>& Dependencies);

	/** Drops every brush and combined entry built from StaticMesh, then broadcasts OnInvalidated. */
	void InvalidateMesh(const UStaticMesh* StaticMesh);

	/** Drops everything, then broadcasts OnInvalidated with null. */
	void Clear();

	int32 NumBrushEntries() const;
	int32 NumCombinedEntries() const;
	/** Approximate bytes held by every stored mesh (FDynamicMesh3::GetByteCount). */
	int64 NumBytes() const;

	FStaticMeshBrushCacheStats GetStats() const;
	void ResetStats();

	/** Fired after entries are dropped. The mesh is the asset that changed, or null when everything was cleared. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnInvalidated, const UStaticMesh*);
	FOnInvalidated OnInvalidated;

private:
	struct FBrushEntry
	{
		TSharedPtr<const FStaticMeshBrushCachedMesh> Result;
		uint64 LastUsed = 0;
		int64 Bytes = 0;
	};
	struct FCombinedEntry
	{
		TSharedPtr<const FStaticMeshBrushCachedMesh> Result;
		TArray<TObjectKey<UStaticMesh>> Dependencies;
		uint64 LastUsed = 0;
		int64 Bytes = 0;
	};

	TSharedPtr<FStaticMeshBrushCachedMesh> BuildBrushMesh(UStaticMesh* StaticMesh, const FVector& Scale,
		const FStaticMeshBrushProcessing& Processing, FText& OutError);
	void RecordFingerprint(const UStaticMesh* StaticMesh);
	void WatchMesh(UStaticMesh* StaticMesh);
	void HandleMeshChanged(TObjectKey<UStaticMesh> StaticMesh);
	void DropEntriesFor(TObjectKey<UStaticMesh> StaticMesh);
	void EvictIfNeeded();

	mutable FCriticalSection Lock;
	TMap<FStaticMeshBrushMeshKey, FBrushEntry> BrushEntries;
	TMap<FStaticMeshBrushCombinedKey, FCombinedEntry> CombinedEntries;
	TMap<TObjectKey<UStaticMesh>, TPair<TWeakObjectPtr<UStaticMesh>, FDelegateHandle>> WatchedMeshes;
	/** The build fingerprint of each asset that has entries, as it was when they were built. */
	TMap<TObjectKey<UStaticMesh>, uint64> Fingerprints;
	FStaticMeshBrushCacheStats Stats;
	int64 TotalBytes = 0;
	uint64 UseCounter = 0;
};
