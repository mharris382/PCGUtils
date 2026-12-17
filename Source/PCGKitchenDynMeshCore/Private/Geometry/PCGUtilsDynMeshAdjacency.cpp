// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshAdjacency.h"

#include "DynamicMesh/DynamicMesh3.h"

void PCGUtilsDynMeshAdjacency::BuildVertexAdjacency(const UE::Geometry::FDynamicMesh3& Mesh, FPCGUtilsAdjacency& OutAdjacency)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PCGUtilsDynMeshAdjacency::BuildVertexAdjacency);
	TArray<FIntPoint> Pairs;
	Pairs.Reserve(Mesh.EdgeCount());
	for (const int32 EdgeID : Mesh.EdgeIndicesItr())
	{
		const UE::Geometry::FIndex2i EdgeV = Mesh.GetEdgeV(EdgeID);
		Pairs.Emplace(EdgeV.A, EdgeV.B);
	}
	OutAdjacency.BuildFromPairs(Mesh.MaxVertexID(), Pairs);
}
