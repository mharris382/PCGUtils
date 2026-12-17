// Copyright Max Harris

#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePaint.h"

#include "GeometryCollection/GeometryCollection.h"

namespace PCGUtilsGeometryCollectionBonePaint
{
	namespace
	{
		/** Holds the density minus 1, so the zero an added bone (a new cluster, a new piece) starts with reads as 1. */
		const FName BoneDensityAttribute = TEXT("PCGUtils_BoneDensity");
	}

	FLinearColor GetColor(const FGeometryCollection& InCollection, int32 InBone)
	{
		return InCollection.BoneColor.IsValidIndex(InBone) ? InCollection.BoneColor[InBone] : FLinearColor::White;
	}

	void SetColor(FGeometryCollection& InOutCollection, int32 InBone, const FLinearColor& InColor)
	{
		if (InOutCollection.BoneColor.IsValidIndex(InBone))
		{
			InOutCollection.BoneColor[InBone] = InColor;
		}
	}

	float GetDensity(const FGeometryCollection& InCollection, int32 InBone)
	{
		const TManagedArray<float>* Density =
			InCollection.FindAttributeTyped<float>(BoneDensityAttribute, FGeometryCollection::TransformGroup);
		return Density && Density->IsValidIndex(InBone) ? (*Density)[InBone] + 1.0f : 1.0f;
	}

	void SetDensity(FGeometryCollection& InOutCollection, int32 InBone, float InDensity)
	{
		if (InBone < 0 || InBone >= InOutCollection.NumElements(FGeometryCollection::TransformGroup)
			|| GetDensity(InOutCollection, InBone) == InDensity)
		{
			return;
		}
		if (!InOutCollection.HasAttribute(BoneDensityAttribute, FGeometryCollection::TransformGroup))
		{
			const FManagedArrayCollection::FConstructionParameters Parameters(NAME_None, /*Saved=*/false);
			InOutCollection.AddAttribute<float>(BoneDensityAttribute, FGeometryCollection::TransformGroup, Parameters).Fill(0.0f);
		}
		InOutCollection.ModifyAttribute<float>(BoneDensityAttribute, FGeometryCollection::TransformGroup)[InBone] = InDensity - 1.0f;
	}

	void InheritDensity(FGeometryCollection& InOutCollection, int32 InFirstNewBone)
	{
		for (int32 Bone = FMath::Max(0, InFirstNewBone); Bone < InOutCollection.NumElements(FGeometryCollection::TransformGroup); ++Bone)
		{
			const int32 Parent = InOutCollection.Parent[Bone];
			SetDensity(InOutCollection, Bone, Parent == INDEX_NONE ? 1.0f : GetDensity(InOutCollection, Parent));
		}
	}
}
