// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/Registry/PCGDataType.h"
#include "PCGData.h"
#include "Templates/SharedPointer.h"

#include "PCGGeometryCollectionData.generated.h"

class FGeometryCollection;
class UMaterialInterface;
struct FPCGContext;

USTRUCT(meta=(PCG_DataTypeDisplayName="GC"))
struct FPCGGeometryCollectionDataTypeInfo : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENGEOMETRYCOLLECTION_API);

	/** DynMesh (and, through Copy Builders, a Builder) dropped on a GC pin gets GC | From DynMesh inserted (2026-12-10). */
	PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(PCGKITCHENGEOMETRYCOLLECTION_API);

	/**
	 * GC dropped on a DynMesh pin gets GC | To DynMesh inserted (2026-12-10). Only on a pin that takes DynMesh alone: the
	 * engine never converts into a pin that accepts several types (most PCGUtils DynMesh processes also take Selections
	 * and Builders), so there it stays refused.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType,
		TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override;
};

/**
 * A transient, in-memory Geometry Collection travelling through PCG pins - no asset, no actor, no component.
 *
 * OWNERSHIP: the collection is held behind a `TSharedPtr<const FGeometryCollection>`, so there is no way to
 * mutate one of these through the type's API. A process that needs to change a collection calls
 * `CreateMutableCopy()`, mutates the copy, and publishes it as a new data object. "Never mutate upstream data"
 * is therefore structural rather than a convention every element has to remember.
 *
 * `FGeometryCollection` is a plain C++ struct (not a USTRUCT), so it cannot be a UPROPERTY and this data can
 * never be serialized - hence `CanBeSerialized() == false`, matching UPCGDynamicMeshSelectionData.
 *
 * SPACE: the canonical space is the source DynMesh's own local space, entered at identity by DynMesh To GC and
 * never re-pivoted by any operation in this module. Incoming PCG spatial data (Voronoi sites, future cutters)
 * is what gets converted, using the same target-actor convention PCGUtilsDynMesh already uses.
 *
 * IDENTITY: see the three id fields below. Bone indices are only meaningful against one exact state.
 *
 * METADATA: two domains. `@Data` holds one value per collection; `Bones` (the engine's Elements domain under
 * its own name, as splines name theirs ControlPoints) holds one entry per bone, entry key = bone index, root
 * and clusters included. A bare attribute name means Bones. Stock attribute nodes on Any pins (Create Attribute,
 * Attribute Math, Copy, Delete, Noise...) read and write it and still output GC data, because they edit
 * DuplicateData. The revision publisher carries the entries across every mutation by bone id (see
 * PCGUtilsGeometryCollectionBones), and every GC node checks the entry count and order before using them.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionData : public UPCGData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGGeometryCollectionDataTypeInfo)

	UPCGGeometryCollectionData(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	/**
	 * Starts a new lineage: fresh CollectionId, Revision 0, fresh StateId. Use when authoring a collection. The
	 * Bones domain gets one entry per bone and no user attributes, plus the order guard named InBoneGuardAttributeName
	 * (None keeps the default, GC_BoneId).
	 *
	 * InLineageSeed separates lineages whose starting collections are identical (two copies of one mesh on one
	 * node, two placed components of one asset): it is folded into the deterministic lineage key that GetDataId
	 * derives from. Pass something stable across regenerations - an input index, a component path hash - never a
	 * random value. See GetDataId.
	 */
	void Initialize(
		const TSharedRef<const FGeometryCollection>& InCollection,
		TArray<TObjectPtr<UMaterialInterface>> InMaterials,
		FName InBoneGuardAttributeName = NAME_None,
		uint64 InLineageSeed = 0);

	/**
	 * Continues an existing lineage after a topology-changing operation: same CollectionId, Revision + 1, and a
	 * brand-new StateId. Materials carry over from the source unless overridden.
	 *
	 * Metadata carries over too: `@Data` is copied, and each bone takes the Bones values of the source bone with
	 * the same bone id, or of its nearest ancestor that existed in the source (new fracture pieces inherit from the
	 * piece they were cut from). Removed bones drop theirs. InCollection must already carry bone ids (the
	 * publisher's Normalize assigns them). The bone guard attribute name carries over from InSource.
	 */
	void InitializeAsRevisionOf(
		const UPCGGeometryCollectionData* InSource,
		const TSharedRef<const FGeometryCollection>& InCollection);

	bool HasCollection() const { return Collection.IsValid(); }
	const FGeometryCollection& GetCollection() const { check(Collection.IsValid()); return *Collection; }

	/** The only route to a writable collection. Always a full deep copy; never aliases this data's state. */
	TSharedRef<FGeometryCollection> CreateMutableCopy() const;

	/** Face MaterialIDs index into this array. FGeometryCollection itself stores only the integer IDs. */
	const TArray<TObjectPtr<UMaterialInterface>>& GetMaterials() const { return Materials; }
	void SetMaterials(TArray<TObjectPtr<UMaterialInterface>> InMaterials) { Materials = MoveTemp(InMaterials); }

	/** Stable across an entire lineage. Identifies "which collection", not "which state of it". */
	const FGuid& GetCollectionId() const { return CollectionId; }

	/** Increments on every topology-changing operation. Human-readable ordering for diagnostics. */
	int32 GetRevision() const { return Revision; }

	/**
	 * Unique to this exact collection state. This is the authoritative staleness check: bone indices authored
	 * against one StateId are meaningless against any other, and no reindexing scheme can make them line up.
	 * Revision alone cannot express "two different rev 1s"; StateId can.
	 */
	const FGuid& GetStateId() const { return StateId; }

	/**
	 * Deterministic identity of this state's bone index space: written to points as GC_DataId so a consumer can
	 * tell which of several GC inputs a point's bone index belongs to, even after the points of several GCs were
	 * filtered and merged into one point data.
	 *
	 * Unlike StateId (a fresh Guid per execution) this is a hash, so it is identical across regenerations of the
	 * same graph. It is the lineage key (the seed and full contents of the collection that started the lineage)
	 * combined with everything that decides what a bone index means: the transform count, parents, simulation
	 * types, the transform-to-geometry mapping, and the bone-local vertices and faces. Bone transforms are not part
	 * of it, so a revision that only moved bones (Transform Bones, Explode, Project Bones) and a duplicate that only
	 * edited attributes keep the same Data Id - bone indices are still valid there - while any revision that added,
	 * removed, reordered or reshaped a bone gets a new one. Never 0; 0 means "no identity".
	 */
	int64 GetDataId() const { return DataId; }

	/** Deterministic per-lineage key, carried unchanged to every revision. Folded into GetDataId. */
	uint64 GetLineageKey() const { return LineageKey; }

	/**
	 * Name of the Bones-domain order guard attribute (Integer64) this data carries: chosen by the node that started
	 * the lineage, carried to every revision and duplicate. Every reader uses this, not a fixed name.
	 */
	FName GetBoneGuardAttributeName() const { return BoneGuardAttributeName; }

	int32 NumTransforms() const;
	int32 NumGeometry() const;

	/**
	 * Piece meshes derived from this exact collection state, built on demand and shared by every consumer.
	 *
	 * Safe precisely because the collection is immutable: an entry cannot go stale while this object lives, so
	 * there is no invalidation to get wrong and no way for one consumer's use to affect another's. Crossing
	 * revisions is the only place judgement is needed, and the revision publisher owns that.
	 *
	 * Never null; the cache is created with the data.
	 */
	FPCGUtilsGeometryCollectionPieceMeshCache& GetPieceMeshCache() const { return *PieceMeshCache; }

	//~ Begin UPCGData interface
	/** Same collection state (shared), metadata copied when asked: what a stock attribute node edits. */
	virtual UPCGData* DuplicateData(FPCGContext* Context, bool bInitializeMetadata = true) const override;
	virtual bool CanBeSerialized() const override { return false; }
	virtual FPCGMetadataDomainID GetDefaultMetadataDomainID() const override { return PCGMetadataDomainID::Elements; }
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedMetadataDomainIDs() const override
	{
		return {PCGMetadataDomainID::Data, PCGMetadataDomainID::Elements};
	}
	virtual FPCGMetadataDomainID GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const override;
	virtual bool SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const override;
	/** Never parented, as on attribute sets: every duplicate owns a full copy, so no entry can alias another data's. */
	virtual bool MetadataDomainSupportsParenting(const FPCGMetadataDomainID& InDomainID) const override { return false; }
	//~ End UPCGData interface

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	virtual bool SupportsFullDataCrc() const override { return true; }

private:
	/** Not a UPROPERTY: FGeometryCollection is a plain struct, not a USTRUCT. */
	TSharedPtr<const FGeometryCollection> Collection;

	/**
	 * Derived, not state: two data objects holding the same collection are interchangeable whether or not
	 * either has converted anything yet, which is why this is shared on DuplicateData and left out of the Crc.
	 */
	TSharedPtr<FPCGUtilsGeometryCollectionPieceMeshCache> PieceMeshCache;

	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	UPROPERTY()
	FGuid CollectionId;

	UPROPERTY()
	int32 Revision = 0;

	UPROPERTY()
	FGuid StateId;

	/** See GetLineageKey. */
	UPROPERTY()
	uint64 LineageKey = 0;

	/** See GetDataId. */
	UPROPERTY()
	int64 DataId = 0;

	/** See GetBoneGuardAttributeName. Default matches PCGUtilsGeometryCollectionBones::DefaultGuardAttribute. */
	UPROPERTY()
	FName BoneGuardAttributeName = TEXT("GC_BoneId");
};

namespace PCGUtilsGeometryCollectionIdentity
{
	/**
	 * PCG metadata has no FGuid attribute type, so identity travels on points as int64. Folds all 128 bits in,
	 * so distinct Guids practically never collide - and the consuming selector cross-checks bone count anyway.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API int64 FoldGuid(const FGuid& InGuid);

	// --- Per-bone identity ----------------------------------------------------------------------------
	//
	// StateId answers "are these bone indices still valid", which is the right question for a selection and
	// the wrong one for a cache: it rejects everything after any change at all. BoneId answers "is this the
	// same bone as before" and survives reindexing, because a managed-array attribute travels with its
	// element through RemoveElements and ReorderElements.
	//
	// Deliberately non-persistent (FConstructionParameters Saved = false). Module collections are never
	// serialized, and marking it unsaved keeps it out of any collection that escapes into an asset.

	/** Transform-group FGuid attribute assigned by the revision publisher. */
	PCGKITCHENGEOMETRYCOLLECTION_API extern const FName BoneIdAttribute;

	/**
	 * Adds the BoneId attribute if missing and mints a Guid for every bone at or after InFirstBone whose
	 * entry is still invalid. Existing ids are never reassigned, which is what lets a derived cache follow a
	 * bone across revisions.
	 *
	 * @param InFirstBone  Skip bones before this index. Fracture appends, so passing the first new transform
	 *                     index avoids walking bones that already have ids.
	 * @return number of ids minted.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 EnsureBoneIds(FGeometryCollection& InOutCollection, int32 InFirstBone = 0);

	/** Invalid Guid when the attribute is absent or the index is out of range. */
	PCGKITCHENGEOMETRYCOLLECTION_API FGuid GetBoneId(const FGeometryCollection& InCollection, int32 InBone);

	/** INDEX_NONE when no bone carries that id. Linear; for one-off lookups rather than bulk mapping. */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 FindBoneById(const FGeometryCollection& InCollection, const FGuid& InBoneId);

	/**
	 * Transform-group bool: the bone is grout, the mortar a fracture left between its pieces (or the channel a path
	 * fracture cut). Part of the bone, like its interior faces, and written by the fracture operation that made it.
	 * Absent until something is grout. Not saved with an asset, like BoneIdAttribute.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API extern const FName GroutAttribute;

	/** False when nothing in the collection is grout, or the index is out of range. */
	PCGKITCHENGEOMETRYCOLLECTION_API bool IsGrout(const FGeometryCollection& InCollection, int32 InBone);

	/** Sets the flag, adding the attribute the first time a bone becomes grout. */
	PCGKITCHENGEOMETRYCOLLECTION_API void SetGrout(FGeometryCollection& InOutCollection, int32 InBone, bool bInGrout);

	/** Point attribute names carrying GC provenance. Kept in one place so producer and consumer cannot drift. */
	inline const FName BoneIndexAttribute = TEXT("GC_BoneIndex");
	inline const FName SourceIdAttribute = TEXT("GC_SourceId");
	inline const FName SourceRevisionAttribute = TEXT("GC_SourceRevision");
	inline const FName SourceStateIdAttribute = TEXT("GC_SourceStateId");

	/**
	 * Integer64 point attribute naming which GC data (UPCGGeometryCollectionData::GetDataId) a point's bone index
	 * belongs to. Written per point so it survives merging the points of several GCs into one point data; read by
	 * every node that consumes bone indices from points to take only the points made from the GC it is processing.
	 */
	inline const FName DataIdAttribute = TEXT("GC_DataId");
	inline const FName ParentIndexAttribute = TEXT("GC_ParentIndex");
	inline const FName HierarchyLevelAttribute = TEXT("GC_HierarchyLevel");
	inline const FName GeometryIndexAttribute = TEXT("GC_GeometryIndex");
	inline const FName BoundsVolumeAttribute = TEXT("GC_BoundsVolume");

	/**
	 * The point-side name for BoneIdAttribute, folded to int64 the same way the source ids are.
	 *
	 * Deliberately a different name from the collection-side attribute: this one is user-facing and follows the
	 * GC_ convention, while PCGUtils_BoneId is internal to the collection.
	 */
	inline const FName BoneIdPointAttribute = TEXT("GC_BoneId");

	// Surface breakdown. The collection tracks an Internal flag per face, so a bone's surface can be split
	// into what it inherited from the source mesh and what a fracture cut created.
	inline const FName IsExteriorAttribute = TEXT("GC_IsExterior");
	inline const FName IsGroutAttribute = TEXT("GC_IsGrout");

	/** @Data Soft Object Path on a mesh: the interior material its bones remember (PCGUtilsGeometryCollectionMaterials). */
	inline const FName InteriorMaterialAttribute = TEXT("GC_InteriorMaterial");
	inline const FName BoneColorAttribute = TEXT("GC_BoneColor");
	inline const FName BoneDensityAttribute = TEXT("GC_BoneDensity");
	inline const FName ExteriorFaceCountAttribute = TEXT("GC_ExteriorFaceCount");
	inline const FName InteriorFaceCountAttribute = TEXT("GC_InteriorFaceCount");
	inline const FName ExteriorAreaAttribute = TEXT("GC_ExteriorArea");
	inline const FName InteriorAreaAttribute = TEXT("GC_InteriorArea");
	inline const FName ExposureRatioAttribute = TEXT("GC_ExposureRatio");
}
