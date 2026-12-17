// Copyright Max Harris

#include "Elements/Fracture/PCGUtilsFractureGrout.h"

#include "Data/PCGGeometryCollectionData.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"

namespace PCGUtilsFractureGrout
{
	namespace
	{
		/**
		 * Whether the cut made any new surface in this bone. A cell cutter always writes the outside last, but writes
		 * nothing for it when it is empty, and then the last child is an ordinary cell. That happens only when the cut
		 * did nothing but sort loose lumps into cells: wherever a cell's face cuts material, there is material beyond
		 * the face, and it is outside.
		 */
		bool MadeNewSurface(const FGeometryCollection& Collection, int32 Parent, const TArray<int32>& Children)
		{
			const double Before = PCGUtilsGeometryCollectionHelpers::GetBoneSurfaceInfo(Collection, Parent).TotalArea();
			double After = 0.0;
			for (const int32 Child : Children)
			{
				After += PCGUtilsGeometryCollectionHelpers::GetBoneSurfaceInfo(Collection, Child).TotalArea();
			}
			return After > Before * (1.0 + 1e-5);
		}

		/** Splits the bones from FirstNewBone on, each one's islands taking its place in the bone order. */
		void SplitInPlace(FGeometryCollection& Collection, int32 FirstNewBone, const FIslandSplitSettings& Settings)
		{
			const int32 NumCut = Collection.NumElements(FGeometryCollection::TransformGroup);
			TArray<int32> CutBones;
			for (int32 Bone = FirstNewBone; Bone < NumCut; ++Bone)
			{
				CutBones.Add(Bone);
			}
			if (::SplitIslands(Collection, CutBones, /*CollisionSampleSpacing=*/0.0, /*Progress=*/nullptr, Settings) == INDEX_NONE)
			{
				return;
			}

			// Islands are appended as children of the bone they came from. Move them up to its parent, then put them
			// where that bone stands. Order: entry i holds the bone that goes to place i.
			const int32 NumBones = Collection.NumElements(FGeometryCollection::TransformGroup);
			TArray<int32> Order;
			Order.Reserve(NumBones);
			for (int32 Bone = 0; Bone < FirstNewBone; ++Bone)
			{
				Order.Add(Bone);
			}
			TArray<int32> Parents;
			Parents.Reserve(NumBones);
			for (int32 Bone = 0; Bone < NumBones; ++Bone)
			{
				Parents.Add(Collection.Parent[Bone]);
			}
			TArray<int32> Emptied;
			for (const int32 Bone : CutBones)
			{
				TArray<int32> Islands = Collection.Children[Bone].Array();
				Islands.Sort();
				if (!Islands.IsEmpty())
				{
					Emptied.Add(Order.Num());
				}
				Order.Add(Bone);
				const bool bGrout = PCGUtilsGeometryCollectionIdentity::IsGrout(Collection, Bone);
				for (const int32 Island : Islands)
				{
					Order.Add(Island);
					Parents[Island] = Collection.Parent[Bone];
					PCGUtilsGeometryCollectionIdentity::SetGrout(Collection, Island, bGrout);
				}
			}
			check(Order.Num() == NumBones);

			TArray<int32> NewIndex;
			NewIndex.SetNumUninitialized(NumBones);
			for (int32 Place = 0; Place < NumBones; ++Place)
			{
				NewIndex[Order[Place]] = Place;
			}

			// The base class version: FGeometryCollection's own remaps Parent and Children with the order read the wrong
			// way round, which is only right for an order that is its own inverse. Both are rebuilt here instead.
			Collection.FManagedArrayCollection::ReorderElements(FGeometryCollection::TransformGroup, Order);
			TManagedArray<int32>& Parent = Collection.Parent;
			TManagedArray<TSet<int32>>& Children = Collection.Children;
			for (int32 Place = 0; Place < NumBones; ++Place)
			{
				Children[Place].Reset();
			}
			for (int32 Place = 0; Place < NumBones; ++Place)
			{
				const int32 OldParent = Parents[Order[Place]];
				Parent[Place] = OldParent == INDEX_NONE ? INDEX_NONE : NewIndex[OldParent];
				if (Parent[Place] != INDEX_NONE)
				{
					Children[Parent[Place]].Add(Place);
				}
			}

			FManagedArrayCollection::FProcessingParameters Processing;
			Processing.bDoValidation = false;
			Collection.RemoveElements(FGeometryCollection::TransformGroup, Emptied, Processing);

			// Named as the engine names the pieces of one cut: the parent's name and a running number.
			TMap<int32, int32> NextPart;
			for (int32 Bone = FirstNewBone; Bone < Collection.NumElements(FGeometryCollection::TransformGroup); ++Bone)
			{
				const int32 ParentBone = Collection.Parent[Bone];
				if (ParentBone != INDEX_NONE)
				{
					Collection.BoneName[Bone] = Collection.BoneName[ParentBone] + TEXT("_") + FString::FromInt(NextPart.FindOrAdd(ParentBone)++);
				}
			}
		}
	}

	FIslandSplitSettings GetCutIslandSettings(const FIslandSplitSettings& InAuthored, float InGrout)
	{
		FIslandSplitSettings Settings = InAuthored;
		Settings.bSplitIslands = InAuthored.bSplitIslands && InGrout <= 0.0f;
		return Settings;
	}

	void LabelAndSplit(FGeometryCollection& InOutCollection, int32 InFirstNewBone, EGroutChild InGroutChild, const FIslandSplitSettings& InAuthored)
	{
		const int32 NumBones = InOutCollection.NumElements(FGeometryCollection::TransformGroup);
		TMap<int32, TArray<int32>> ChildrenByParent;
		for (int32 Bone = InFirstNewBone; Bone < NumBones; ++Bone)
		{
			ChildrenByParent.FindOrAdd(InOutCollection.Parent[Bone]).Add(Bone);
		}
		for (const TPair<int32, TArray<int32>>& Pair : ChildrenByParent)
		{
			const TArray<int32>& Children = Pair.Value;
			int32 Grout = INDEX_NONE;
			if (InGroutChild == EGroutChild::First)
			{
				Grout = Children[0];
			}
			else if (Pair.Key != INDEX_NONE && MadeNewSurface(InOutCollection, Pair.Key, Children))
			{
				Grout = Children.Last();
			}
			for (const int32 Child : Children)
			{
				PCGUtilsGeometryCollectionIdentity::SetGrout(InOutCollection, Child, Child == Grout);
			}
		}

		if (InAuthored.bSplitIslands && InFirstNewBone < NumBones)
		{
			SplitInPlace(InOutCollection, InFirstNewBone, InAuthored);
		}
	}

	void Inherit(FGeometryCollection& InOutCollection, int32 InFirstNewBone)
	{
		for (int32 Bone = InFirstNewBone; Bone < InOutCollection.NumElements(FGeometryCollection::TransformGroup); ++Bone)
		{
			const int32 Parent = InOutCollection.Parent[Bone];
			PCGUtilsGeometryCollectionIdentity::SetGrout(
				InOutCollection, Bone, Parent != INDEX_NONE && PCGUtilsGeometryCollectionIdentity::IsGrout(InOutCollection, Parent));
		}
	}
}
