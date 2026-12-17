// Copyright Max Harris

#include "FunctionLibraries/PCGUtilsGeometryCollectionFaceLayers.h"

#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionMaterials.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGUtilsGeometryCollection.h"

namespace PCGUtilsGeometryCollectionFaceLayers
{
	namespace
	{
		const TCHAR* AttributePrefix = TEXT("PCGUtils_PolyGroup_");

		FName AttributeName(FName InLayerName)
		{
			return FName(AttributePrefix + InLayerName.ToString());
		}

		/** The engine's rule (FInternalSurfaceMaterials::GetDefaultMaterialIDForGeometry): the most common interior slot. */
		int32 MostCommonInteriorMaterial(const FGeometryCollection& Collection, int32 FaceStart, int32 FaceEnd)
		{
			TMap<int32, int32> Counts;
			int32 Best = INDEX_NONE;
			int32 BestCount = 0;
			for (int32 Face = FaceStart; Face < FaceEnd; ++Face)
			{
				if (Collection.Internal[Face])
				{
					const int32 Count = ++Counts.FindOrAdd(Collection.MaterialID[Face]);
					if (Count > BestCount)
					{
						BestCount = Count;
						Best = Collection.MaterialID[Face];
					}
				}
			}
			return Best;
		}
	}

	bool IsReservedName(FName InLayerName)
	{
		return InLayerName == PCGUtilsGeometryCollectionPieceMesh::InternalFacePolygroupLayerName()
			|| InLayerName == PCGUtilsGeometryCollectionPieceMesh::VisibleFacePolygroupLayerName();
	}

	TArray<FName> GetNames(const FGeometryCollection& InCollection)
	{
		TArray<FName> Names;
		const int32 PrefixLength = FCString::Strlen(AttributePrefix);
		for (const FName Attribute : InCollection.AttributeNames(FGeometryCollection::FacesGroup))
		{
			const FString Name = Attribute.ToString();
			if (Name.StartsWith(AttributePrefix) && Name.Len() > PrefixLength
				&& InCollection.FindAttributeTyped<int32>(Attribute, FGeometryCollection::FacesGroup))
			{
				Names.Add(FName(Name.RightChop(PrefixLength)));
			}
		}
		Names.Sort(FNameLexicalLess());
		return Names;
	}

	const TManagedArray<int32>* Find(const FGeometryCollection& InCollection, FName InLayerName)
	{
		return InCollection.FindAttributeTyped<int32>(AttributeName(InLayerName), FGeometryCollection::FacesGroup);
	}

	TManagedArray<int32>& FindOrAdd(FGeometryCollection& InOutCollection, FName InLayerName)
	{
		const FName Attribute = AttributeName(InLayerName);
		if (!InOutCollection.HasAttribute(Attribute, FGeometryCollection::FacesGroup))
		{
			const FManagedArrayCollection::FConstructionParameters Parameters(NAME_None, /*Saved=*/false);
			InOutCollection.AddAttribute<int32>(Attribute, FGeometryCollection::FacesGroup, Parameters).Fill(NoValue);
		}
		return InOutCollection.ModifyAttribute<int32>(Attribute, FGeometryCollection::FacesGroup);
	}

	void CopyFromMesh(const UE::Geometry::FDynamicMesh3& InMesh, FGeometryCollection& InOutCollection, int32 InGeometryIndex)
	{
		if (!InMesh.HasAttributes() || !InOutCollection.FaceStart.IsValidIndex(InGeometryIndex))
		{
			return;
		}
		const int32 FaceStart = InOutCollection.FaceStart[InGeometryIndex];
		if (!ensure(InOutCollection.FaceCount[InGeometryIndex] == InMesh.TriangleCount()))
		{
			return;
		}
		TSet<FName> Copied;
		for (int32 Index = 0; Index < InMesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = InMesh.Attributes()->GetPolygroupLayer(Index);
			const FName Name = Layer->GetName();
			if (Name.IsNone() || IsReservedName(Name) || Copied.Contains(Name))
			{
				continue;
			}
			Copied.Add(Name);
			TManagedArray<int32>& Values = FindOrAdd(InOutCollection, Name);
			// The engine appends faces in triangle iteration order.
			int32 Face = FaceStart;
			for (const int32 TriangleID : InMesh.TriangleIndicesItr())
			{
				Values[Face++] = Layer->GetValue(TriangleID);
			}
		}
	}
}

void FPCGUtilsGeometryCollectionFaceLayerCarrier::Begin(FGeometryCollection& InOutCollection, FName InCutLayerName)
{
	namespace Layers = PCGUtilsGeometryCollectionFaceLayers;

	*this = FPCGUtilsGeometryCollectionFaceLayerCarrier();
	CutLayerName = InCutLayerName;
	if (!CutLayerName.IsNone() && !Layers::Find(InOutCollection, CutLayerName))
	{
		Layers::FindOrAdd(InOutCollection, CutLayerName).Fill(Layers::OriginalFace);
	}
	LayerNames = Layers::GetNames(InOutCollection);
	for (int32 Bone = 0; Bone < InOutCollection.NumElements(FGeometryCollection::TransformGroup); ++Bone)
	{
		const int32 Slot = PCGUtilsGeometryCollectionMaterials::GetInteriorSlot(InOutCollection, Bone);
		if (Slot != INDEX_NONE)
		{
			RememberedInteriorByBone.Add(Bone, Slot);
		}
	}
	bActive = !LayerNames.IsEmpty() || !RememberedInteriorByBone.IsEmpty();
	if (!bActive)
	{
		return;
	}

	const int32 NumFaces = InOutCollection.NumElements(FGeometryCollection::FacesGroup);
	const int32 AnyInterior = Layers::MostCommonInteriorMaterial(InOutCollection, 0, NumFaces);
	DefaultInteriorMaterial = AnyInterior == INDEX_NONE ? 0 : AnyInterior;
	for (int32 Geometry = 0; Geometry < InOutCollection.NumElements(FGeometryCollection::GeometryGroup); ++Geometry)
	{
		const int32 FaceStart = InOutCollection.FaceStart[Geometry];
		const int32 Material = Layers::MostCommonInteriorMaterial(InOutCollection, FaceStart, FaceStart + InOutCollection.FaceCount[Geometry]);
		if (Material != INDEX_NONE)
		{
			InteriorMaterialByBone.Add(InOutCollection.TransformIndex[Geometry], Material);
		}
	}

	TArray<const TManagedArray<int32>*> Values;
	for (const FName Name : LayerNames)
	{
		Values.Add(Layers::Find(InOutCollection, Name));
	}
	TMap<FCombination, int32> Indices;
	FCombination Combination;
	for (int32 Face = 0; Face < NumFaces; ++Face)
	{
		Combination.Material = InOutCollection.MaterialID[Face];
		Combination.bInterior = InOutCollection.Internal[Face];
		Combination.Values.Reset();
		for (const TManagedArray<int32>* Layer : Values)
		{
			Combination.Values.Add((*Layer)[Face]);
		}
		const int32* Existing = Indices.Find(Combination);
		const int32 Index = Existing ? *Existing : Indices.Add(Combination, Combinations.Add(Combination));
		InOutCollection.MaterialID[Face] = Index;
		InOutCollection.Internal[Face] = false;
	}
}

void FPCGUtilsGeometryCollectionFaceLayerCarrier::End(
	FGeometryCollection& InOutCollection, int32 InFirstNewBone, int32 InForcedInteriorMaterial)
{
	namespace Layers = PCGUtilsGeometryCollectionFaceLayers;
	if (!bActive)
	{
		return;
	}
	bActive = false;

	TArray<TManagedArray<int32>*> Values;
	for (const FName Name : LayerNames)
	{
		Values.Add(&Layers::FindOrAdd(InOutCollection, Name));
	}
	const int32 CutLayer = LayerNames.IndexOfByKey(CutLayerName);

	int32 NumUnknown = 0;
	for (int32 Geometry = 0; Geometry < InOutCollection.NumElements(FGeometryCollection::GeometryGroup); ++Geometry)
	{
		const int32 Bone = InOutCollection.TransformIndex[Geometry];
		const bool bNewBone = Bone >= InFirstNewBone;
		int32 Source = Bone;
		while (Source >= InFirstNewBone)
		{
			Source = InOutCollection.Parent[Source];
		}
		const int32* OwnMaterial = InteriorMaterialByBone.Find(Source);
		// A slot the user set (GC | Set Materials) wins over both rules of the cutters.
		const int32* Remembered = RememberedInteriorByBone.Find(Source);
		const int32 ForcedMaterial = Remembered ? INDEX_NONE : InForcedInteriorMaterial;
		const int32 InteriorMaterial = Remembered ? *Remembered
			: ForcedMaterial != INDEX_NONE ? ForcedMaterial
			: OwnMaterial ? *OwnMaterial : DefaultInteriorMaterial;

		const int32 FaceStart = InOutCollection.FaceStart[Geometry];
		for (int32 Face = FaceStart; Face < FaceStart + InOutCollection.FaceCount[Geometry]; ++Face)
		{
			// Only the cutter set this flag since Begin cleared it.
			if (InOutCollection.Internal[Face])
			{
				InOutCollection.MaterialID[Face] = InteriorMaterial;
				for (int32 Layer = 0; Layer < Values.Num(); ++Layer)
				{
					(*Values[Layer])[Face] = Layer == CutLayer ? Layers::CutFace : Layers::NoValue;
				}
				continue;
			}
			const int32 Index = InOutCollection.MaterialID[Face];
			if (!Combinations.IsValidIndex(Index))
			{
				InOutCollection.MaterialID[Face] = 0;
				++NumUnknown;
				continue;
			}
			const FCombination& Combination = Combinations[Index];
			InOutCollection.Internal[Face] = Combination.bInterior;
			InOutCollection.MaterialID[Face] = bNewBone && Combination.bInterior && ForcedMaterial != INDEX_NONE
				? ForcedMaterial : Combination.Material;
			for (int32 Layer = 0; Layer < Values.Num(); ++Layer)
			{
				(*Values[Layer])[Face] = Combination.Values[Layer];
			}
		}
	}
	for (int32 Bone = InFirstNewBone; Bone < InOutCollection.NumElements(FGeometryCollection::TransformGroup); ++Bone)
	{
		// Parents come before children here, so a bone made under another new bone finds its parent already done.
		PCGUtilsGeometryCollectionMaterials::SetInteriorSlot(InOutCollection, Bone,
			PCGUtilsGeometryCollectionMaterials::GetInteriorSlot(InOutCollection, InOutCollection.Parent[Bone]));
	}
	if (!ensureMsgf(NumUnknown == 0, TEXT("%d face(s) came out of the cut with a material ID that was not handed in."), NumUnknown))
	{
		UE_LOG(LogPCGUtilsGeometryCollection, Error,
			TEXT("%d face(s) came out of the cut with a material ID that was not handed in; they lost their material slot and PolyGroup layers."), NumUnknown);
	}
}
