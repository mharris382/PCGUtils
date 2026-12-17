// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArray.h"

class FGeometryCollection;

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Named PolyGroup layers kept by a Geometry Collection: one integer per face and layer, next to the engine's own
 * interior and visible flags.
 *
 * A layer is an int32 attribute of the Faces group, so pruning, separating and copying a collection carry it for free.
 * Cutting does not: the engine's cutter rebuilds every face it touches and keeps only its material ID and its two
 * flags. FPCGUtilsGeometryCollectionFaceLayerCarrier gets the layers through a cut.
 *
 * Like the bone ids and the grout flag, layers are not saved with an asset.
 */
namespace PCGUtilsGeometryCollectionFaceLayers
{
	/** The value GC | Fracture gives the faces it cut, the same as "interior" in the engine's own layer. */
	constexpr int32 CutFace = 2;
	/** The value it gives the faces that were there before, the same as "original" in the engine's own layer. */
	constexpr int32 OriginalFace = 1;
	/** The value of faces a later cut made, in every layer that cut did not write. */
	constexpr int32 NoValue = 0;

	/** The engine's interior and visible layers. They mirror flags the collection already has, so they are never kept. */
	PCGKITCHENGEOMETRYCOLLECTION_API bool IsReservedName(FName InLayerName);

	/** Names of the layers the collection keeps, in alphabetical order. */
	PCGKITCHENGEOMETRYCOLLECTION_API TArray<FName> GetNames(const FGeometryCollection& InCollection);

	/** Null when the collection does not keep that layer. */
	PCGKITCHENGEOMETRYCOLLECTION_API const TManagedArray<int32>* Find(const FGeometryCollection& InCollection, FName InLayerName);

	/** The layer, added with NoValue on every face when the collection does not keep it yet. */
	PCGKITCHENGEOMETRYCOLLECTION_API TManagedArray<int32>& FindOrAdd(FGeometryCollection& InOutCollection, FName InLayerName);

	/**
	 * Copies every named PolyGroup layer of the mesh onto the geometry that was appended from it. A layer without a name
	 * cannot be kept.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void CopyFromMesh(
		const UE::Geometry::FDynamicMesh3& InMesh, FGeometryCollection& InOutCollection, int32 InGeometryIndex);
}

/**
 * Takes the layers of a collection through one cut.
 *
 * Begin replaces each face's material ID with the number of its combination of material, interior flag and layer values,
 * and clears the interior flag. The cutter copies both onto whatever remains of the face, and sets the interior flag on
 * the faces it makes, so End can tell the two apart and put everything back. Does nothing when there is no layer to keep
 * and no bone remembers an interior material (PCGUtilsGeometryCollectionMaterials).
 */
class PCGKITCHENGEOMETRYCOLLECTION_API FPCGUtilsGeometryCollectionFaceLayerCarrier
{
public:
	/** @param InCutLayerName  Layer that marks the faces this cut makes, or None. */
	void Begin(FGeometryCollection& InOutCollection, FName InCutLayerName);

	/**
	 * @param InFirstNewBone             First bone the cut added.
	 * @param InForcedInteriorMaterial  Material slot the cutter gives every interior face of a new bone, or INDEX_NONE
	 *                                  when it follows the engine's usual rule (the bone's most common interior slot).
	 */
	void End(FGeometryCollection& InOutCollection, int32 InFirstNewBone, int32 InForcedInteriorMaterial);

private:
	struct FCombination
	{
		int32 Material = 0;
		bool bInterior = false;
		TArray<int32> Values;

		bool operator==(const FCombination& Other) const = default;
		friend uint32 GetTypeHash(const FCombination& In)
		{
			uint32 Hash = HashCombineFast(::GetTypeHash(In.Material), ::GetTypeHash(In.bInterior));
			for (const int32 Value : In.Values)
			{
				Hash = HashCombineFast(Hash, ::GetTypeHash(Value));
			}
			return Hash;
		}
	};

	bool bActive = false;
	FName CutLayerName;
	TArray<FName> LayerNames;
	TArray<FCombination> Combinations;
	/** By bone: the slot new interior faces cut from it get. */
	TMap<int32, int32> InteriorMaterialByBone;
	/** By bone: the slot GC | Set Materials chose. Wins over InteriorMaterialByBone and the cutter's own choice. */
	TMap<int32, int32> RememberedInteriorByBone;
	int32 DefaultInteriorMaterial = 0;
};
