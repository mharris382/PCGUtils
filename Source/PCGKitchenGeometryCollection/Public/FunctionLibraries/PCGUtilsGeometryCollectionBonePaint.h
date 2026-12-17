// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class FGeometryCollection;

/**
 * Bone color and bone density: one color and one 0-1 value per bone, the bone's counterpart of a point's Color and
 * Density. GC | Bones To Points writes them to exactly those point properties.
 *
 * Both are part of the bone, like its grout flag, not Bones attributes. Color is the engine's own BoneColor (shown in
 * Fracture Mode, saved with an asset). Density is ours and is not saved with an asset. A new bone made by a cut takes
 * both from the bone it was cut from: the engine's cutter copies the color, InheritDensity the density.
 *
 * Writing either one changes no vertex: publish with a mutation that reports nothing but what the node itself changed.
 */
namespace PCGUtilsGeometryCollectionBonePaint
{
	/** White when the index is out of range. */
	PCGKITCHENGEOMETRYCOLLECTION_API FLinearColor GetColor(const FGeometryCollection& InCollection, int32 InBone);
	PCGKITCHENGEOMETRYCOLLECTION_API void SetColor(FGeometryCollection& InOutCollection, int32 InBone, const FLinearColor& InColor);

	/** 1 when nothing in the collection has a density, or the index is out of range. */
	PCGKITCHENGEOMETRYCOLLECTION_API float GetDensity(const FGeometryCollection& InCollection, int32 InBone);
	/** Stores the value as given (no clamp), adding the attribute the first time a bone's density is not 1. */
	PCGKITCHENGEOMETRYCOLLECTION_API void SetDensity(FGeometryCollection& InOutCollection, int32 InBone, float InDensity);

	/** Gives every bone from InFirstNewBone on the density of its parent. Called after each cut. */
	PCGKITCHENGEOMETRYCOLLECTION_API void InheritDensity(FGeometryCollection& InOutCollection, int32 InFirstNewBone);
}
