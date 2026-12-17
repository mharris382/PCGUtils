// Copyright Max Harris

#include "Elements/Fracture/PCGUtilsFracturePieces.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"

namespace PCGUtilsFracturePieces
{
	void GatherFaceSamples(const FGeometryCollection& InCollection, int32 InBone, const FTransform& InToCollection, TArray<FFaceSample>& Out)
	{
		Out.Reset();
		const int32 Geometry = InCollection.TransformToGeometryIndex[InBone];
		if (Geometry == INDEX_NONE)
		{
			return;
		}
		const int32 FaceEnd = InCollection.FaceStart[Geometry] + InCollection.FaceCount[Geometry];
		Out.Reserve(InCollection.FaceCount[Geometry]);
		for (int32 Face = InCollection.FaceStart[Geometry]; Face < FaceEnd; ++Face)
		{
			const FIntVector& Triangle = InCollection.Indices[Face];
			const FVector A = InToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.X]));
			const FVector B = InToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.Y]));
			const FVector C = InToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.Z]));
			FVector Normal = FVector::CrossProduct(B - A, C - A);
			const double Area = 0.5 * Normal.Size();
			if (Area <= UE_DOUBLE_SMALL_NUMBER || !Normal.Normalize())
			{
				continue;
			}
			// The stored normals point out of the piece, whichever way its triangles are wound.
			const FVector Outwards = InToCollection.TransformVectorNoScale(FVector(
				InCollection.Normal[Triangle.X] + InCollection.Normal[Triangle.Y] + InCollection.Normal[Triangle.Z]));
			if (FVector::DotProduct(Normal, Outwards) < 0.0)
			{
				Normal = -Normal;
			}
			const double Step = FMath::Clamp(0.01 * FMath::Sqrt(Area), 0.001, 0.1);
			Out.Add({Area, (A + B + C) / 3.0 - Normal * Step});
		}
	}

	void FindSites(const FGeometryCollection& InCollection, int32 InFirstNewBone, const FPCGUtilsFractureCutRecord& InCut,
		bool bInSkipGrout, TArray<FPieceSite>& Out)
	{
		const int32 NumBones = InCollection.NumElements(FGeometryCollection::TransformGroup);
		Out.Reset();
		Out.SetNum(FMath::Max(0, NumBones - InFirstNewBone));

		TMap<int32, int32> DiagramOfBone;
		for (int32 Diagram = 0; Diagram < InCut.Diagrams.Num(); ++Diagram)
		{
			DiagramOfBone.Add(InCut.Diagrams[Diagram].CutBone, Diagram);
		}

		TArray<FTransform> GlobalTransforms;
		PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(InCollection, GlobalTransforms);

		TArray<FFaceSample> Samples;
		for (int32 Bone = InFirstNewBone; Bone < NumBones; ++Bone)
		{
			if (bInSkipGrout && PCGUtilsGeometryCollectionIdentity::IsGrout(InCollection, Bone))
			{
				continue;
			}

			// Either one diagram cut every bone, or each bone had its own.
			const int32* Diagram = DiagramOfBone.Find(INDEX_NONE);
			if (!Diagram)
			{
				int32 CutBone = Bone;
				while (CutBone >= InFirstNewBone)
				{
					CutBone = PCGUtilsGeometryCollectionHierarchy::GetParent(InCollection, CutBone);
				}
				Diagram = CutBone != INDEX_NONE ? DiagramOfBone.Find(CutBone) : nullptr;
			}
			if (!Diagram)
			{
				continue;
			}

			GatherFaceSamples(InCollection, Bone, GlobalTransforms[Bone], Samples);
			FVector Center = FVector::ZeroVector;
			double TotalArea = 0.0;
			for (const FFaceSample& Sample : Samples)
			{
				Center += Sample.Point * Sample.Area;
				TotalArea += Sample.Area;
			}
			if (TotalArea <= 0.0)
			{
				continue;
			}
			Center /= TotalArea;

			FPieceSite& Piece = Out[Bone - InFirstNewBone];
			double BestSquared = TNumericLimits<double>::Max();
			const TArray<FVector>& Sites = InCut.Diagrams[*Diagram].Sites;
			for (int32 Site = 0; Site < Sites.Num(); ++Site)
			{
				const double Squared = FVector::DistSquared(Center, Sites[Site]);
				if (Squared < BestSquared)
				{
					BestSquared = Squared;
					Piece.Site = Site;
				}
			}
			if (Piece.Site != INDEX_NONE)
			{
				Piece.Diagram = *Diagram;
				Piece.Distance = FMath::Sqrt(BestSquared);
				Piece.Center = Center;
			}
		}
	}
}
