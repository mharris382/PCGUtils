// Copyright Max Harris
// Cluster wire format mirrors PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#include "Data/PCGUtilsClusterInterop.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGData.h"

namespace PCGUtilsClusterInterop
{
	// PCGExCommon::PCGExPrefix is "PCGEx/". Spelled out rather than composed so a reader can grep for the
	// literal string that ends up in the graph.
	const FName VtxDataAttribute = TEXT("PCGEx/VData");
	const FName EdgeDataAttribute = TEXT("PCGEx/EData");
	const FString VtxTag = TEXT("PCGEx/Vtx");
	const FString EdgesTag = TEXT("PCGEx/Edges");
	const FString ClusterPairTagKey = TEXT("PCGEx/Cluster");

	FString MakeClusterPairTag(int64 InPairId)
	{
		// PCGEx flattens a value tag as "Key:Value" - see TDataValue<T>::Flatten.
		return FString::Printf(TEXT("%s:%lld"), *ClusterPairTagKey, InPairId);
	}

	bool WriteVtxData(UPCGBasePointData* VtxData, TConstArrayView<int32> VtxIds, TConstArrayView<FIntPoint> Edges)
	{
		if (!VtxData || VtxIds.Num() != VtxData->GetNumPoints())
		{
			return false;
		}
		FPCGMetadataDomain* Domain = VtxData->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int64>* Attribute = Domain ? Domain->FindOrCreateAttribute<int64>(VtxDataAttribute, 0, false, true) : nullptr;
		if (!Attribute)
		{
			return false;
		}

		TMap<int32, int32> DegreeById;
		DegreeById.Reserve(VtxIds.Num());
		for (const FIntPoint& Edge : Edges)
		{
			DegreeById.FindOrAdd(Edge.X)++;
			DegreeById.FindOrAdd(Edge.Y)++;
		}

		auto Entries = VtxData->GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < VtxIds.Num(); ++Index)
		{
			if (Entries[Index] == PCGInvalidEntryKey)
			{
				Domain->InitializeOnSet(Entries[Index]);
			}
			Attribute->SetValue(Entries[Index], MakeVtxData(VtxIds[Index], DegreeById.FindRef(VtxIds[Index])));
		}
		return true;
	}

	UPCGPointArrayData* MakeEdgesData(FPCGContext* Context, TConstArrayView<FIntPoint> Edges, TConstArrayView<FVector> Positions,
		const FQuat& Rotation)
	{
		if (Positions.Num() != Edges.Num())
		{
			return nullptr;
		}
		UPCGPointArrayData* EdgesData = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		EdgesData->SetNumPoints(Edges.Num(), /*bInitializeValues=*/false);

		auto Transforms = EdgesData->GetTransformValueRange();
		auto Densities = EdgesData->GetDensityValueRange();
		auto BoundsMin = EdgesData->GetBoundsMinValueRange();
		auto BoundsMax = EdgesData->GetBoundsMaxValueRange();
		auto Entries = EdgesData->GetMetadataEntryValueRange();
		FPCGMetadataDomain* Domain = EdgesData->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int64>* Endpoints = Domain ? Domain->FindOrCreateAttribute<int64>(EdgeDataAttribute, -1, false, true) : nullptr;
		for (int32 Index = 0; Index < Edges.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Rotation, Positions[Index]);
			Densities[Index] = 1.0f;
			BoundsMin[Index] = FVector::ZeroVector;
			BoundsMax[Index] = FVector::ZeroVector;
			Entries[Index] = PCGInvalidEntryKey;
			if (Domain)
			{
				Domain->InitializeOnSet(Entries[Index]);
			}
			if (Endpoints)
			{
				Endpoints->SetValue(Entries[Index], MakeEdgeData(Edges[Index].X, Edges[Index].Y));
			}
		}
		return EdgesData;
	}

	int64 MakePairId(const UPCGData* VtxData)
	{
		return VtxData ? static_cast<int64>(VtxData->GetUniqueID()) : 0;
	}

	void TagVtx(FPCGTaggedData& VtxOutput, int64 PairId)
	{
		VtxOutput.Tags.Add(VtxTag);
		VtxOutput.Tags.Add(MakeClusterPairTag(PairId));
	}

	void TagEdges(FPCGTaggedData& EdgesOutput, int64 PairId)
	{
		EdgesOutput.Tags.Add(EdgesTag);
		EdgesOutput.Tags.Add(MakeClusterPairTag(PairId));
	}
}
