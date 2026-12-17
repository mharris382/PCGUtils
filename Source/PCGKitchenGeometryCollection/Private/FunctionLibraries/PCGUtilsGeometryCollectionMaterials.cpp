// Copyright Max Harris

#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"

#include "GeometryCollection/GeometryCollection.h"
#include "Materials/MaterialInterface.h"

namespace PCGUtilsGeometryCollectionMaterials
{
	namespace
	{
		/** Holds slot + 1, so the zero an added bone starts with means "none". */
		const FName InteriorSlotAttribute = TEXT("PCGUtils_InteriorMaterialSlot");
	}

	int32 GetInteriorSlot(const FGeometryCollection& InCollection, int32 InBone)
	{
		const TManagedArray<int32>* Slots =
			InCollection.FindAttributeTyped<int32>(InteriorSlotAttribute, FGeometryCollection::TransformGroup);
		return Slots && Slots->IsValidIndex(InBone) ? FMath::Max(0, (*Slots)[InBone]) - 1 : INDEX_NONE;
	}

	void SetInteriorSlot(FGeometryCollection& InOutCollection, int32 InBone, int32 InSlot)
	{
		if (InBone < 0 || InBone >= InOutCollection.NumElements(FGeometryCollection::TransformGroup)
			|| GetInteriorSlot(InOutCollection, InBone) == InSlot)
		{
			return;
		}
		if (!InOutCollection.HasAttribute(InteriorSlotAttribute, FGeometryCollection::TransformGroup))
		{
			const FManagedArrayCollection::FConstructionParameters Parameters(NAME_None, /*Saved=*/false);
			InOutCollection.AddAttribute<int32>(InteriorSlotAttribute, FGeometryCollection::TransformGroup, Parameters).Fill(0);
		}
		InOutCollection.ModifyAttribute<int32>(InteriorSlotAttribute, FGeometryCollection::TransformGroup)[InBone] = InSlot + 1;
	}

	bool HasInteriorSlots(const FGeometryCollection& InCollection)
	{
		const TManagedArray<int32>* Slots =
			InCollection.FindAttributeTyped<int32>(InteriorSlotAttribute, FGeometryCollection::TransformGroup);
		for (int32 Bone = 0; Slots && Bone < Slots->Num(); ++Bone)
		{
			if ((*Slots)[Bone] > 0)
			{
				return true;
			}
		}
		return false;
	}

	int32 FindOrAddSlot(TArray<TObjectPtr<UMaterialInterface>>& InOutMaterials, UMaterialInterface* InMaterial)
	{
		const int32 Existing = InOutMaterials.IndexOfByKey(InMaterial);
		return Existing != INDEX_NONE ? Existing : InOutMaterials.Add(InMaterial);
	}

	int32 SetFaceSlot(FGeometryCollection& InOutCollection, int32 InBone, bool bInInterior, int32 InSlot)
	{
		const int32 Geometry = InOutCollection.TransformToGeometryIndex.IsValidIndex(InBone)
			? InOutCollection.TransformToGeometryIndex[InBone] : INDEX_NONE;
		if (Geometry == INDEX_NONE)
		{
			return 0;
		}
		int32 NumMoved = 0;
		const int32 FaceStart = InOutCollection.FaceStart[Geometry];
		for (int32 Face = FaceStart; Face < FaceStart + InOutCollection.FaceCount[Geometry]; ++Face)
		{
			if (InOutCollection.Internal[Face] == bInInterior && InOutCollection.MaterialID[Face] != InSlot)
			{
				InOutCollection.MaterialID[Face] = InSlot;
				++NumMoved;
			}
		}
		return NumMoved;
	}
}
