// Copyright Max Harris

#include "Elements/Creation/PrimitiveBuilder/PCGStaticMeshPrimitive.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMeshEditor.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Engine/StaticMesh.h"
#include "Geometry/PCGUtilsStaticMeshBrushCache.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Materials/MaterialInterface.h"
#include "PCGContext.h"
#include "Types/StaticMeshBrushTypes.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGStaticMeshPrimitive"

namespace PCGUtilsStaticMeshPrimitive
{
	uint32 HashMeshContent(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		uint32 Hash = HashCombineFast(GetTypeHash(Mesh.VertexCount()), GetTypeHash(Mesh.TriangleCount()));
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector3d Position = Mesh.GetVertex(VertexID);
			Hash = HashCombineFast(Hash, FCrc::MemCrc32(&Position, sizeof(Position)));
		}
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			Hash = HashCombineFast(Hash, FCrc::MemCrc32(&Triangle, sizeof(Triangle)));
		}
		return Hash;
	}

	int32 CountBoundaryEdges(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
		}
		return Count;
	}

	/** The cache's processing for a Builder LOD: LOD 0 as Get Static Mesh Data reads it (shared entries), others from render data. */
	FStaticMeshBrushProcessing MakeProcessing(int32 LODIndex)
	{
		FStaticMeshBrushProcessing Processing;
		if (LODIndex > 0)
		{
			Processing.SourceLOD.LODType = EGeometryScriptLODType::RenderData;
			Processing.SourceLOD.LODIndex = LODIndex;
		}
		return Processing;
	}
}

void UPCGCreatePrimitiveStaticMeshSettings::AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const
{
	using namespace UE::Geometry;
	if (!TargetMesh)
	{
		return;
	}
	TSharedPtr<const FStaticMeshBrushCachedMesh> Source = CachedMesh;
	if (!Source && IsInGameThread())
	{
		// A duplicated options object lost its (unreflected) cached read; the cache returns the same entry.
		if (UStaticMesh* Asset = Cast<UStaticMesh>(MeshPath.TryLoad()))
		{
			FText Error;
			Source = FStaticMeshBrushCache::Get().FindOrBuildBrushMesh(Asset, FVector::OneVector,
				PCGUtilsStaticMeshPrimitive::MakeProcessing(LODIndex), Error);
		}
	}
	if (!Source)
	{
		return;
	}
	FDynamicMesh3 Mesh(Source->Mesh);
	MeshTransforms::ApplyTransform(Mesh, (FTransformSRT3d)Transform, true);
	TargetMesh->EditMesh([&Mesh](FDynamicMesh3& EditMesh)
	{
		if (EditMesh.TriangleCount() == 0 && EditMesh.VertexCount() == 0)
		{
			EditMesh = MoveTemp(Mesh);
		}
		else
		{
			FMeshIndexMappings Mappings;
			FDynamicMeshEditor(&EditMesh).AppendMesh(&Mesh, Mappings);
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
}

TArray<UMaterialInterface*> UPCGCreatePrimitiveStaticMeshSettings::GetPrimitiveMaterials() const
{
	TArray<UMaterialInterface*> Result;
	Result.Reserve(Materials.Num());
	for (UMaterialInterface* Material : Materials)
	{
		Result.Add(Material);
	}
	return Result;
}

#if WITH_EDITOR
FText UPCGStaticMeshBuilderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Builder | Static Mesh");
}

FText UPCGStaticMeshBuilderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"A deferred Builder whose shape is a Static Mesh asset at one LOD. Its natural bounds are the asset's bounding "
		"box in the asset's own axes, so the Fitting block, Refit and Retarget place it like any primitive Builder. "
		"Material IDs and slots are kept. Warns when the mesh is not closed, since booleans need a closed mesh.");
}
#endif

FString UPCGStaticMeshBuilderSettings::GetAdditionalTitleInformation() const
{
	return StaticMesh.IsNull() ? FString() : StaticMesh.GetAssetName();
}

UPCGUtilsDynMeshFactoryData* UPCGStaticMeshBuilderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	auto Fail = [InContext](const FText& Message)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ErrorPrefix", "Builder | Static Mesh: {0}"), Message), InContext);
		return nullptr;
	};
	if (StaticMesh.IsNull())
	{
		return Fail(LOCTEXT("NoMesh", "Static Mesh is not set; choose a Static Mesh asset."));
	}
	const FString Path = StaticMesh.ToSoftObjectPath().ToString();
	UStaticMesh* Asset = StaticMesh.LoadSynchronous();
	if (!Asset)
	{
		return Fail(FText::Format(LOCTEXT("LoadFailed", "Static Mesh '{0}' could not be loaded."), FText::FromString(Path)));
	}
	if (LODIndex < 0)
	{
		return Fail(FText::Format(LOCTEXT("NegativeLOD", "LOD Index is {0}; it must be 0 or more."), FText::AsNumber(LODIndex)));
	}
	if (!Asset->GetRenderData() || Asset->GetNumLODs() == 0)
	{
		return Fail(FText::Format(LOCTEXT("NoRenderData", "Static Mesh '{0}' has no render data, so no LOD can be read."), FText::FromString(Path)));
	}
	if (LODIndex >= Asset->GetNumLODs())
	{
		return Fail(FText::Format(LOCTEXT("MissingLOD", "LOD Index is {0}, but Static Mesh '{1}' has {2} LOD(s) (0 to {3})."),
			FText::AsNumber(LODIndex), FText::FromString(Path), FText::AsNumber(Asset->GetNumLODs()), FText::AsNumber(Asset->GetNumLODs() - 1)));
	}
	return Super::CreateFactory(InContext, InFactory);
}

UPCGCreatePrimitiveSettingsBase* UPCGStaticMeshBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	// CreateFactory has validated the asset and LOD; this runs on the game thread (RequiresMainThread).
	UStaticMesh* Asset = StaticMesh.LoadSynchronous();
	if (!Asset)
	{
		return nullptr;
	}
	FText Error;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Cached = FStaticMeshBrushCache::Get().FindOrBuildBrushMesh(
		Asset, FVector::OneVector, PCGUtilsStaticMeshPrimitive::MakeProcessing(LODIndex), Error);
	if (!Cached)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ReadFailed", "Builder | Static Mesh: {0}."), Error), InContext);
		return nullptr;
	}
	for (const FText& Warning : Cached->Warnings)
	{
		PCGLog::LogWarningOnGraph(Warning, InContext);
	}
	if (bWarnIfNotClosed)
	{
		const int32 Open = PCGUtilsStaticMeshPrimitive::CountBoundaryEdges(Cached->Mesh);
		if (Open > 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NotClosed",
				"Builder | Static Mesh: Static Mesh '{0}' (LOD {1}) is not closed: {2} boundary edges. A union or other boolean with it may give poor results; it is used as it is."),
				FText::FromString(Asset->GetPathName()), FText::AsNumber(LODIndex), FText::AsNumber(Open)), InContext);
		}
	}

	UPCGCreatePrimitiveStaticMeshSettings* Result = PCGUtilsAsyncObjects::NewObject<UPCGCreatePrimitiveStaticMeshSettings>(InContext);
	if (!Result)
	{
		return nullptr;
	}
	Result->MeshPath = FSoftObjectPath(Asset);
	Result->LODIndex = LODIndex;
	Result->ContentHash = PCGUtilsStaticMeshPrimitive::HashMeshContent(Cached->Mesh);
	for (UMaterialInterface* Material : Cached->ResolveMaterials())
	{
		Result->Materials.Add(Material);
	}
	Result->CachedMesh = Cached;
	return Result;
}

#undef LOCTEXT_NAMESPACE
