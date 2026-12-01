#include "Elements/PCGMergeByDistance.h"

#include "PCGPin.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "UDynamicMesh.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsMeshWeld.h"

#define LOCTEXT_NAMESPACE "PCGMergeByDistanceElement"

using namespace UE::Geometry;

// ─────────────────────────────────────────────────────────────────────────────
// Settings
// ─────────────────────────────────────────────────────────────────────────────

TArray<FPCGPinProperties> UDEPRECATED_PCGMergeByDistanceSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Props;
	Props.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::DynamicMesh, false, false).SetRequiredPin();
	return Props;
}

TArray<FPCGPinProperties> UDEPRECATED_PCGMergeByDistanceSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Props;
	Props.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, false, false);
	return Props;
}

FPCGElementPtr UDEPRECATED_PCGMergeByDistanceSettings::CreateElement() const
{
	return MakeShared<FPCGMergeByDistanceElement>();
}


// ─────────────────────────────────────────────────────────────────────────────
// Union-Find
// ─────────────────────────────────────────────────────────────────────────────

FVertexUnionFind::FVertexUnionFind(int32 N)
{
	Parent.SetNumUninitialized(N);
	Rank.SetNumZeroed(N);
	for (int32 i = 0; i < N; ++i) { Parent[i] = i; }
}

int32 FVertexUnionFind::Find(int32 X)
{
	while (Parent[X] != X)
	{
		Parent[X] = Parent[Parent[X]]; // path halving
		X = Parent[X];
	}
	return X;
}

void FVertexUnionFind::Union(int32 A, int32 B)
{
	A = Find(A);
	B = Find(B);
	if (A == B) { return; }
	if (Rank[A] < Rank[B]) { Swap(A, B); }
	Parent[B] = A;
	if (Rank[A] == Rank[B]) { ++Rank[A]; }
}


// ─────────────────────────────────────────────────────────────────────────────
// Core geometry operation (no UObject deps — safe off game thread)
// ─────────────────────────────────────────────────────────────────────────────

int32 GeomUtil_MergeByDistance(
	FDynamicMesh3& Mesh,
	float          MergeDistance,
	bool           bAveragePos,
	bool           bAverageColors,
	const TSet<int32>* CandidateVertexIDs)
{
	// Rewritten 2026-11-30 on PCGUtilsMeshWeld. The old version removed every triangle round a welded vertex and
	// appended it again with the new vertex IDs; FDynamicMesh3 refuses an appended triangle that would be the third
	// on an edge, so those triangles were silently lost (triangular holes), and every UV layer was stripped first.
	TArray<PCGUtilsMeshWeld::FCluster> Clusters;
	PCGUtilsMeshWeld::BuildDistanceClusters(Mesh, MergeDistance, CandidateVertexIDs, bAveragePos, Clusters);
	PCGUtilsMeshWeld::FOptions Options;
	Options.bAverageColors = bAverageColors;
	return PCGUtilsMeshWeld::MergeClusters(Mesh, Clusters, Options).MergedVertices;
}


// ─────────────────────────────────────────────────────────────────────────────
// Element — mirrors AppendMeshesFromPoints pattern exactly
// ─────────────────────────────────────────────────────────────────────────────

bool FPCGMergeByDistanceElement::CanExecuteOnlyOnMainThread(FPCGContext* Context) const
{
	// No async loading needed; always safe to run on worker thread during Execute.
	// Return false unconditionally so we never block the game thread.
	return false;
}

FPCGContext* FPCGMergeByDistanceElement::CreateContext()
{
	return new FPCGMergeByDistanceContext();
}

bool FPCGMergeByDistanceElement::PrepareDataInternal(FPCGContext* InContext) const
{
	// No asset loading required — nothing to do in PrepareData.
	return true;
}

bool FPCGMergeByDistanceElement::ExecuteInternal(FPCGContext* InContext) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMergeByDistanceElement::ExecuteInternal);

	FPCGMergeByDistanceContext* Context = static_cast<FPCGMergeByDistanceContext*>(InContext);
	check(Context);

	const UDEPRECATED_PCGMergeByDistanceSettings* Settings =
		InContext->GetInputSettings<UDEPRECATED_PCGMergeByDistanceSettings>();
	check(Settings);

	TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	if (Inputs.IsEmpty())
	{
		PCGE_LOG(Warning, GraphAndLog, LOCTEXT("NoInput", "MergeByDistance: no input data."));
		return true;
	}

	for (FPCGTaggedData& InputTaggedData : Inputs)
	{
		const UPCGDynamicMeshData* InMeshData = Cast<const UPCGDynamicMeshData>(InputTaggedData.Data);
		if (!InMeshData)
		{
			PCGE_LOG(Warning, GraphAndLog, LOCTEXT("BadInput", "MergeByDistance: input is not DynamicMesh data, skipping."));
			continue;
		}

		// CopyOrSteal: gives us a mutable UPCGDynamicMeshData without touching global state.
		// If this is the last consumer of the data it steals (zero-copy), otherwise deep copies.
		UPCGDynamicMeshData* OutMeshData = CopyOrSteal(InputTaggedData, InContext);
		if (!OutMeshData)
		{
			PCGE_LOG(Warning, GraphAndLog, LOCTEXT("CopyFailed", "MergeByDistance: CopyOrSteal failed, skipping."));
			continue;
		}

		// GetMeshPtr() gives direct raw FDynamicMesh3* — no EditMesh lambda, no thread issues.
		FDynamicMesh3* RawMesh = OutMeshData->GetMutableDynamicMesh()->GetMeshPtr();
		if (!RawMesh)
		{
			PCGE_LOG(Warning, GraphAndLog, LOCTEXT("NullMesh", "MergeByDistance: raw mesh pointer is null, skipping."));
			continue;
		}

		const int32 RemovedVerts = GeomUtil_MergeByDistance(
			*RawMesh,
			Settings->MergeDistance,
			Settings->bAveragePosition,
			Settings->bAverageColors);

		PCGE_LOG(Verbose, GraphAndLog,
			FText::Format(LOCTEXT("Result", "MergeByDistance: removed {0} vertices (threshold={1})."),
				FText::AsNumber(RemovedVerts),
				FText::AsNumber(Settings->MergeDistance)));

		FPCGTaggedData& Output = InContext->OutputData.TaggedData.Emplace_GetRef(InputTaggedData);
		Output.Data = OutMeshData;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
