// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class UPCGData;
class UPCGBasePointData;
class UPCGGeometryCollectionData;
class UPCGMetadata;
class FPCGMetadataAttributeBase;
struct FPCGContext;
class FPCGMetadataDomain;
class FText;

/**
 * The Bones metadata domain of GC data: one entry per bone, entry key = bone index.
 *
 * WHY METADATA AND NOT A COLLECTION ATTRIBUTE. Stock attribute nodes write into UPCGMetadata, never into the
 * managed arrays, so the metadata is the source of truth while the data is in PCG. The collection's own
 * Transform-group attributes are left alone (they are a carrier at asset boundaries only; see the investigation
 * note "Geometry Collection Bones as PCG Elements").
 *
 * CARRY. UPCGGeometryCollectionData::InitializeAsRevisionOf (reached through the revision publisher, which every
 * mutating GC node uses) rebuilds the domain for the new state: a bone keeps the values of the source bone with
 * the same PCGUtils_BoneId; a bone with no source id (a new fracture piece, a new cluster) takes the values of its
 * nearest ancestor that existed in the source; removed bones drop theirs. @Data is copied unchanged.
 *
 * ORDER GUARD. A stock node can reorder entries under an unchanged collection - Sort Attributes re-copies them
 * in sorted order - which would silently give each bone another bone's values. Every published GC therefore
 * carries a guard attribute (Integer64, the bone's id folded like GC_SourceStateId) in its Bones domain, and every
 * GC node checks it entry by entry before using the data. A permuted or edited guard is an error naming the bone,
 * the expected id and the found id. A deleted guard cannot be checked; the next publish writes it again.
 *
 * The guard's name is chosen where a lineage starts (the Bone Guard Attribute Name setting of GC | From DynMesh,
 * GC | Get GC Data, GC | From Asset and GC | Dataflow Processor; default GC_BoneId), stored on the data
 * (UPCGGeometryCollectionData::GetBoneGuardAttributeName) and carried to every revision. Readers always use the
 * name on the data, never DefaultGuardAttribute.
 */
namespace PCGUtilsGeometryCollectionBones
{
	/** The selector domain name: `@Bones.Hardness`. A bare name (`Hardness`) means the same thing. */
	inline const FName DomainName = TEXT("Bones");

	/**
	 * The default name of the order guard written into every published GC's Bones domain (Integer64; bone id folded
	 * through PCGUtilsGeometryCollectionIdentity::FoldGuid). Same default name and value as GC | Bones To Points'
	 * optional GC_BoneId point attribute, so the two agree when both are present. Only the lineage-starting nodes'
	 * setting default; read the name from the data with GetGuardAttribute.
	 */
	inline const FName DefaultGuardAttribute = TEXT("GC_BoneId");

	/** The guard attribute name this data carries (chosen where its lineage started). */
	PCGKITCHENGEOMETRYCOLLECTION_API FName GetGuardAttribute(const UPCGGeometryCollectionData& InData);

	/**
	 * Checks a lineage-starting node's Bone Guard Attribute Name setting: it must not be None and must be a valid
	 * attribute name. Describes the failed condition naming the setting and the value.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API bool ValidateGuardAttributeName(FName InName, const FText& InNodeLabel, FText& OutError);

	/** The Bones domain, or null when the data has no metadata. */
	PCGKITCHENGEOMETRYCOLLECTION_API const FPCGMetadataDomain* GetBonesDomain(const UPCGGeometryCollectionData& InData);
	PCGKITCHENGEOMETRYCOLLECTION_API FPCGMetadataDomain* GetMutableBonesDomain(UPCGGeometryCollectionData& InData);

	/** Entries in the Bones domain (should equal NumTransforms). */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 NumEntries(const UPCGGeometryCollectionData& InData);

	/** Names of the Bones attributes other than the guard, sorted. Empty for a collection nobody annotated. */
	PCGKITCHENGEOMETRYCOLLECTION_API TArray<FName> GetUserAttributeNames(const UPCGGeometryCollectionData& InData);

	/**
	 * Gives freshly initialized data one Bones entry per bone, and the guard. Leaves @Data alone.
	 * Called by UPCGGeometryCollectionData::Initialize.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void InitializeEntries(UPCGGeometryCollectionData& InOutData);

	/**
	 * Rebuilds InOutTarget's metadata from InSource across a mutation, as described above. InOutTarget's metadata
	 * must be empty (freshly created). Called by UPCGGeometryCollectionData::InitializeAsRevisionOf.
	 *
	 * If InSource's Bones domain is malformed (entry count differs from its bone count) nothing per-bone can be
	 * carried, so InOutTarget gets empty entries and the function returns false; the caller's node should have
	 * rejected such an input already through ValidateInput.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API bool CarryAcrossRevision(
		const UPCGGeometryCollectionData& InSource, UPCGGeometryCollectionData& InOutTarget);

	/**
	 * Checks the two invariants every GC node relies on, one at a time, and describes the first one that fails:
	 *  1. entry count == bone count;
	 *  2. the guard, when present, is Integer64 and equals each bone's folded id at that entry.
	 *
	 * @param InNodeLabel  The node title, for the message ("GC | Prune").
	 * @param InDataIndex  Index of the data on its pin, for the message.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API bool Validate(
		const UPCGGeometryCollectionData& InData, const FText& InNodeLabel, int32 InDataIndex, FText& OutError);

	/** Validate, logging the error on the graph. Returns false when the input must be skipped. */
	PCGKITCHENGEOMETRYCOLLECTION_API bool ValidateInput(
		FPCGContext* InContext, const UPCGGeometryCollectionData& InData, int32 InDataIndex);

	/**
	 * Copies every user Bones attribute onto InOutPoints' Elements domain: point i receives the values of bone
	 * InBonePerPoint[i]. Attributes whose name the points already carry are left alone and listed in OutSkipped.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void CopyToPoints(
		const UPCGGeometryCollectionData& InData, TConstArrayView<int32> InBonePerPoint, UPCGBasePointData& InOutPoints,
		TArray<FName>& OutSkipped);

	/**
	 * Copies what describes one output as a whole onto its @Data: every @Data attribute of the GC and, when InBone is a
	 * bone, that bone's user Bones attributes (an output made from one piece). A bone's value replaces a GC @Data value
	 * of the same name. Names InOutTarget's @Data already has are the ones the node wrote itself: they are left alone
	 * and listed in OutSkipped, so call this after the node's own attributes are written.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void CopyToDataDomain(
		const UPCGGeometryCollectionData& InData, int32 InBone, UPCGMetadata* InOutTarget, TArray<FName>& OutSkipped);

	/** Warns once per distinct skipped name, naming the node, the GC input and the attribute. */
	PCGKITCHENGEOMETRYCOLLECTION_API void WarnSkippedAttributes(
		FPCGContext* InContext, int32 InDataIndex, TConstArrayView<FName> InSkipped);

	/** Copies one value between two attributes of the same type id (any domains). False when the types differ. */
	PCGKITCHENGEOMETRYCOLLECTION_API bool CopyValue(
		const FPCGMetadataAttributeBase& InSource, int64 InSourceKey, FPCGMetadataAttributeBase& InOutTarget, int64 InTargetKey);

	/** The executing node's title for messages ("GC | Prune"), or its class name outside the editor. */
	PCGKITCHENGEOMETRYCOLLECTION_API FText NodeLabel(const FPCGContext* InContext);
}
