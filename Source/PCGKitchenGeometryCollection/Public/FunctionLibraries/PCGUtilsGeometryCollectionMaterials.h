// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"

class FGeometryCollection;
class UMaterialInterface;

/**
 * The interior material a bone remembers.
 *
 * A face knows its material slot, so a GC needs no help to keep the materials its faces already have. What faces cannot
 * say is which material the faces of a LATER cut should get: the engine takes the bone's most common interior slot, and
 * slot 0 when the bone has no interior face yet. GC | Set Materials therefore also stores its interior slot on the bone.
 * GC | Fracture gives that slot to the faces it cuts (through FPCGUtilsGeometryCollectionFaceLayerCarrier), and the new
 * bones inherit it.
 *
 * Stored as a Transform-group attribute, not saved with an asset. GC | To DynMesh and GC | From DynMesh carry it across
 * a mesh as a material path on @Data, because slot numbers may differ on the other side.
 */
namespace PCGUtilsGeometryCollectionMaterials
{
	/** The slot later cuts of this bone use, or INDEX_NONE when none was set. */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 GetInteriorSlot(const FGeometryCollection& InCollection, int32 InBone);
	PCGKITCHENGEOMETRYCOLLECTION_API void SetInteriorSlot(FGeometryCollection& InOutCollection, int32 InBone, int32 InSlot);

	/** True when any bone remembers a slot. */
	PCGKITCHENGEOMETRYCOLLECTION_API bool HasInteriorSlots(const FGeometryCollection& InCollection);

	/** The first slot holding the material; added at the end when no slot does. */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 FindOrAddSlot(TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials, UMaterialInterface* InMaterial);

	/** Moves the faces of one bone's geometry with that interior flag to the slot. Returns the number of faces moved. */
	PCGKITCHENGEOMETRYCOLLECTION_API int32 SetFaceSlot(FGeometryCollection& InOutCollection, int32 InBone, bool bInInterior, int32 InSlot);
}
