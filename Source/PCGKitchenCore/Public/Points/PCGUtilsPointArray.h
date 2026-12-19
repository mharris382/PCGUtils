// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class UPCGBasePointData;
class UPCGData;
class UPCGPointArrayData;
struct FPCGContext;

/**
 * Point outputs of this plugin are always UPCGPointArrayData, never the legacy UPCGPointData: a node that hands the
 * legacy class on can break the nodes after it. Every node that makes or copies point data goes through here.
 */
namespace PCGUtilsPointArray
{
	/**
	 * In as point array data. Returns In itself when it already is; otherwise a new UPCGPointArrayData with the same
	 * points in the same order, every metadata domain (copied, with no link back to In) and the target actor.
	 * Null in, null out.
	 */
	PCGKITCHENCORE_API UPCGPointArrayData* ToPointArray(FPCGContext* Context, UPCGBasePointData* In);

	/** A copy of In to modify, always UPCGPointArrayData. Null when In is null. */
	PCGKITCHENCORE_API UPCGPointArrayData* DuplicateAsPointArray(FPCGContext* Context, const UPCGBasePointData* In);

	/**
	 * Points->Flatten() that always leaves valid point metadata keys. Call this, never Flatten() directly, on point
	 * data: the engine's Flatten renumbers the point keys against an empty element domain when only another domain
	 * (@Data) has attributes, which gives the graph warning that the output does not have valid point metadata.
	 * Null is ignored.
	 */
	PCGKITCHENCORE_API void FlattenPoints(UPCGBasePointData* Points);

	/** DuplicateData for any data: point data comes back as UPCGPointArrayData, everything else as its own class. */
	PCGKITCHENCORE_API UPCGData* DuplicateData(FPCGContext* Context, const UPCGData* In, bool bInitializeMetadata = true);
}
