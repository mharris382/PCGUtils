// Copyright Max Harris

#include "Factories/PCGUtilsFractureFactory.h"

#include "Elements/Fracture/PCGUtilsFracturePieces.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPCGUtilsFractureFactoryDataTypeInfo, UPCGUtilsFractureFactoryData)

void UPCGUtilsFractureFactoryData::DescribeCut(
	const FGeometryCollection& InCollection, const FDataflowTransformSelection& InTargetBones, FPCGUtilsFractureCutRecord& OutCut) const
{
	OutCut.BoundsBefore = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(InCollection);
}

void UPCGUtilsFractureFactoryData::ComputeBoneAttributes(const FGeometryCollection& InCollection, int32 InFirstNewBone,
	const FPCGUtilsFractureCutRecord& InCut, FPCGUtilsFractureBoneValues& InOutValues) const
{
	TArray<TOptional<double>>* Indices = InOutValues.Find(EPCGUtilsFractureBoneAttribute::SiteIndex);
	TArray<TOptional<double>>* Seeds = InOutValues.Find(EPCGUtilsFractureBoneAttribute::SiteSeed);
	TArray<TOptional<double>>* Distances = InOutValues.Find(EPCGUtilsFractureBoneAttribute::DistanceToSite);
	if (InCut.Diagrams.IsEmpty() || (!Indices && !Seeds && !Distances))
	{
		return;
	}

	TArray<PCGUtilsFracturePieces::FPieceSite> Pieces;
	PCGUtilsFracturePieces::FindSites(InCollection, InFirstNewBone, InCut, LabelsGrout(), Pieces);
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const PCGUtilsFracturePieces::FPieceSite& Piece = Pieces[Index];
		if (Piece.Site == INDEX_NONE)
		{
			continue;
		}
		if (Indices) { (*Indices)[Index] = Piece.Site; }
		if (Seeds) { (*Seeds)[Index] = InCut.Diagrams[Piece.Diagram].Seeds[Piece.Site]; }
		if (Distances) { (*Distances)[Index] = Piece.Distance; }
	}
}

void UPCGUtilsFractureFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		for (const FPCGUtilsFractureBoneAttributeRequest& Request : BoneAttributes)
		{
			uint8 LocalKind = static_cast<uint8>(Request.Kind);
			FString LocalName = Request.Name.ToString();
			Ar << LocalKind << LocalName;
		}
	}
}

namespace PCGUtilsFractureFactories
{
	const TSet<FPCGDataTypeBaseId>& GetFractureFactoryTypes()
	{
		static const TSet<FPCGDataTypeBaseId> Types = {FPCGUtilsFractureFactoryDataTypeInfo::AsId()};
		return Types;
	}
}
