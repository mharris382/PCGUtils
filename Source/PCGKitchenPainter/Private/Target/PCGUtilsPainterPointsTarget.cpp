// Copyright Max Harris

#include "Target/PCGUtilsPainterPointsTarget.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "UDynamicMesh.h"

FPCGUtilsPainterPointsTarget::FPCGUtilsPainterPointsTarget(
	FPCGContext* Context,
	const UPCGBasePointData* PointData,
	TConstArrayView<FVector> SamplePositions,
	TConstArrayView<FVector> SampleNormals,
	int32 InDataSetIndex,
	int32 InDataSetCount)
	: DataSetIndex(InDataSetIndex), DataSetCount(InDataSetCount)
{
	using namespace UE::Geometry;

	if (SamplePositions.Num() != SampleNormals.Num())
	{
		return;
	}

	// One vertex per point and no triangles. Appending to an empty mesh gives compact IDs, so vertex ID = point
	// index; the Painter sample builder reads the per-vertex normal because there is no normal overlay.
	FDynamicMesh3 Mesh;
	Mesh.EnableVertexNormals(FVector3f::UnitZ());
	for (int32 Index = 0; Index < SamplePositions.Num(); ++Index)
	{
		const int32 VertexID = Mesh.AppendVertex(FVector3d(SamplePositions[Index]));
		Mesh.SetVertexNormal(VertexID, FVector3f(SampleNormals[Index]));
	}

	MeshData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
	if (!MeshData)
	{
		return;
	}
	MeshData->Initialize(MoveTemp(Mesh));

	// The point data's @Data domain, so @Data shorthands on Painters read this dataset's own values.
	const UPCGMetadata* SourceMetadata = PointData ? PointData->ConstMetadata() : nullptr;
	const FPCGMetadataDomain* SourceDataDomain = SourceMetadata ? SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
	UPCGMetadata* TargetMetadata = MeshData->MutableMetadata();
	FPCGMetadataDomain* TargetDataDomain = TargetMetadata ? TargetMetadata->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
	if (SourceDataDomain && TargetDataDomain)
	{
		TargetDataDomain->InitializeAsCopy(SourceDataDomain);
	}

	UDynamicMesh* DynamicMesh = MeshData->GetMutableDynamicMesh();
	CanonicalMesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
}
