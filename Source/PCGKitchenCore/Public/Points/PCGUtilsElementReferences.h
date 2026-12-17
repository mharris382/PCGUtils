// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

class UPCGBasePointData;

/**
 * Element references: how a point says which data it was made from.
 *
 * Every domain that converts to points (DynMesh vertices and triangles, GC bones, voxel cells) writes an element id
 * on each point. An element id is unique only within one data, so once the points of several data have been filtered
 * and merged, a consumer handed N data can only tell which point addresses which data by a Data Id the producer wrote
 * (per point, or once on @Data). This router is the shared half of that contract; each domain supplies its own ids,
 * attribute names and warning wording.
 *
 * - With the Data Id present, a point goes to the input whose id equals it, whatever the input order and however the
 *   point data was split or merged. A point matching none of the node's inputs is Unmatched.
 * - With it absent, HasIdentity() is false and the consumer decides (usually: offer every point to every input).
 */
struct PCGKITCHENCORE_API FPCGUtilsElementReferenceRouter
{
	/** What a point's Data Id says about one target data. */
	enum class ERoute : uint8
	{
		/** The point was made from the target. */
		Target,
		/** The point was made from another of the node's inputs; skip it silently. */
		OtherInput,
		/** The point was made from no input of the node. */
		Unmatched
	};

	/** How one point data carries its Data Id. */
	struct PCGKITCHENCORE_API FPointDataIdentity
	{
		const FPCGMetadataAttribute<int64>* PerPoint = nullptr;
		int64 DataLevel = 0;
		bool bHasDataLevel = false;

		bool HasIdentity() const { return PerPoint != nullptr || bHasDataLevel; }
		int64 GetId(int64 InEntryKey) const;
	};

	/**
	 * @param InTargetIds       The Data Id of each of the node's inputs, in input order. Duplicates count once.
	 * @param InDataIdAttribute Point attribute (and @Data attribute) carrying the Data Id. None turns routing off.
	 * @param InProducerNode    The node that writes the attribute, named in the wrong-type error ("GC | Bones To Points").
	 */
	void InitializeIds(TConstArrayView<int64> InTargetIds, FName InDataIdAttribute, const FText& InProducerNode);

	/**
	 * Finds the Data Id on one point data: per point first, then on @Data. Absent is not an error.
	 * @return false, with OutError naming the attribute, the data index and the type found, when the attribute exists
	 *         but is not Integer64.
	 */
	bool ResolveIdentity(const UPCGBasePointData& InPoints, int32 InPointsIndex, const FText& InNodeName,
		FPointDataIdentity& OutIdentity, FText& OutError) const;

	ERoute Classify(int64 InPointDataId, int64 InTargetDataId) const;

	/** Distinct Data Ids among the node's inputs. */
	int32 NumDistinctInputs() const { return InputDataIds.Num(); }

	FName GetDataIdAttribute() const { return DataIdAttribute; }

protected:
	TSet<int64> InputDataIds;
	int32 NumInputs = 0;
	FName DataIdAttribute;
	FText ProducerNode;
};
