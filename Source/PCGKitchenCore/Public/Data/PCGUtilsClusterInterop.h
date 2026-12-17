// Copyright Max Harris
// Cluster wire format mirrors PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"

class UPCGBasePointData;
class UPCGData;
class UPCGPointArrayData;
struct FPCGContext;
struct FPCGTaggedData;

/**
 * The convention PCGEx uses to recognise a pair of point datas as a cluster.
 *
 * Reproduced here rather than depended upon: no PCGUtils module may link against PCGExtendedToolkit, and
 * the whole contract is two int64 attributes plus three tags. Emitting it means every PCGEx cluster node -
 * flood fill and its heuristics library, pathfinding, refinement, connectivity filters - works on what PCGUtils
 * emits (a fractured Geometry Collection, a voxel nav grid) with no bridge node and no dependency either way.
 *
 * A cluster half is ordinary point data on an ordinary Point pin. PCGEx declares its cluster pins - inputs and
 * outputs alike - with PCGEX_PIN_POINTS, i.e. FPCGDataTypeInfoPoint, and that is what keeps a cluster usable
 * by every other point node in the graph. Do not introduce a data subtype for it: that narrows the pin and
 * buys nothing, because what makes the data a cluster is the tags and attributes below, not its class.
 *
 * Verified against PCGExClusterCommon.h (labels), PCGExH.h (packing), PCGExGraphHelpers.cpp (the readers),
 * PCGExDataValue.cpp (value-tag flattening) and PCGExClustersProcessor.cpp (pin declarations) in
 * PCGExtendedToolkit as vendored in this project.
 */
namespace PCGUtilsClusterInterop
{
	/** PCGEx/VData - int64 on each vtx point. */
	PCGKITCHENCORE_API extern const FName VtxDataAttribute;

	/** PCGEx/EData - int64 on each edge point. */
	PCGKITCHENCORE_API extern const FName EdgeDataAttribute;

	/** Raw tag marking a point data as the vtx half. */
	PCGKITCHENCORE_API extern const FString VtxTag;

	/** Raw tag marking a point data as the edges half. */
	PCGKITCHENCORE_API extern const FString EdgesTag;

	/** Key of the value tag pairing the two halves; flattens to "PCGEx/Cluster:<id>". */
	PCGKITCHENCORE_API extern const FString ClusterPairTagKey;

	/**
	 * PCGEx packs two 32-bit values into one int64 as (A << 32) | B - PCGEx::H64. Reproduced rather than
	 * included so this module stays dependency-free.
	 */
	FORCEINLINE int64 PackPair(uint32 A, uint32 B)
	{
		return static_cast<int64>((static_cast<uint64>(A) << 32) | static_cast<uint64>(B));
	}

	/**
	 * Value written to PCGEx/VData.
	 *
	 * InVtxId is NOT required to be the point's index: PCGEx's reader (BuildEndpointsLookup) builds a
	 * VtxId -> point-index map from it, so any unique id works. PCGUtilsFracture passes the Geometry Collection bone index,
	 * which makes the PCGEx vertex id and GC_BoneIndex literally the same number - so a selection round-tripped
	 * through PCGEx cluster nodes still resolves through Select Bones From Points unchanged.
	 */
	FORCEINLINE int64 MakeVtxData(int32 InVtxId, int32 InDegree)
	{
		return PackPair(static_cast<uint32>(InVtxId), static_cast<uint32>(InDegree));
	}

	/** Value written to PCGEx/EData: the two vtx ids this edge connects. */
	FORCEINLINE int64 MakeEdgeData(int32 InStartVtxId, int32 InEndVtxId)
	{
		return PackPair(static_cast<uint32>(InStartVtxId), static_cast<uint32>(InEndVtxId));
	}

	/** Builds the "PCGEx/Cluster:<id>" value tag that pairs a vtx data with its edges data. */
	PCGKITCHENCORE_API FString MakeClusterPairTag(int64 InPairId);

	/*
	 * The shared writer. A node that emits a cluster makes its vtx point data itself (positions, bounds, its own
	 * attributes), then calls these, so the parts PCGEx is strict about are written in one place:
	 *   WriteVtxData(Vtx, Ids, Edges);  Edges = MakeEdgesData(Context, Edges, Positions);
	 *   TagVtx(VtxTagged, MakePairId(Vtx));  TagEdges(EdgesTagged, MakePairId(Vtx));
	 * Edges names vtx ids (FIntPoint X and Y), each undirected edge once. Extra edge attributes are written by the
	 * caller on the returned data, one entry per edge in order.
	 */

	/**
	 * Writes PCGEx/VData on every point of VtxData: VtxIds[Point] with the number of entries of Edges that name it. The
	 * degree is counted here, from the same edges the caller emits, because PCGEx sizes its adjacency from it and a
	 * wrong degree corrupts the cluster without an error. False when VtxIds does not have one id per point or the
	 * attribute could not be made.
	 */
	PCGKITCHENCORE_API bool WriteVtxData(UPCGBasePointData* VtxData, TConstArrayView<int32> VtxIds, TConstArrayView<FIntPoint> Edges);

	/**
	 * Makes the edges half: one point per entry of Edges at Positions[Edge] (the caller's choice, usually midway
	 * between the two vtx), no bounds, density 1, with PCGEx/EData. Null when Positions does not have one entry per
	 * edge. Allocates with PCGUtilsAsyncObjects::NewObject, so it may be called inside a parallel body.
	 */
	PCGKITCHENCORE_API UPCGPointArrayData* MakeEdgesData(FPCGContext* Context, TConstArrayView<FIntPoint> Edges,
		TConstArrayView<FVector> Positions, const FQuat& Rotation = FQuat::Identity);

	/** The id that pairs the halves of one cluster: the vtx data's unique id. */
	PCGKITCHENCORE_API int64 MakePairId(const UPCGData* VtxData);

	/** Adds the vtx tag and the pair tag to the vtx half's output. */
	PCGKITCHENCORE_API void TagVtx(FPCGTaggedData& VtxOutput, int64 PairId);

	/** Adds the edges tag and the pair tag to an edges half's output. */
	PCGKITCHENCORE_API void TagEdges(FPCGTaggedData& EdgesOutput, int64 PairId);
}
