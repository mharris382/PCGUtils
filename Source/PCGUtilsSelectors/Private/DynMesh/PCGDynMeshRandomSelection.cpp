// Copyright Max Harris

#include "DynMesh/PCGDynMeshRandomSelection.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshRandomSelection"

namespace PCGDynMeshRandomSelectionPrivate
{
	class FRandomSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FRandomSelectionOperation(const FPCGUtilsRandomSubsetSettings& InRandom) : Random(InRandom)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext))
			{
				return false;
			}

			const UE::Geometry::FDynamicMesh3& Mesh = InSelectionContext.Mesh;
			TArray<int32> Candidates;
			switch (InSelectionContext.Domain.ElementType)
			{
			case UE::Geometry::EGeometryElementType::Vertex:
				for (const int32 ID : Mesh.VertexIndicesItr()) { Candidates.Add(ID); }
				break;
			case UE::Geometry::EGeometryElementType::Edge:
				for (const int32 ID : Mesh.EdgeIndicesItr()) { Candidates.Add(ID); }
				break;
			case UE::Geometry::EGeometryElementType::Face:
				for (const int32 ID : Mesh.TriangleIndicesItr()) { Candidates.Add(ID); }
				break;
			default:
				return false;
			}

			PCGUtilsRandomSubset::Pick(Random, /*Step=*/0, Candidates);
			Selected.Append(Candidates);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return Selected.Contains(ElementID);
		}

	private:
		FPCGUtilsRandomSubsetSettings Random;
		TSet<int32> Selected;
	};
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshRandomSelectionFactoryData::CreateOperationInternal() const
{
	return MakeShared<PCGDynMeshRandomSelectionPrivate::FRandomSelectionOperation>(Random);
}

void UPCGDynMeshRandomSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		PCGUtilsRandomSubset::AddToCrc(Ar, Random);
	}
}

#if WITH_EDITOR
FText UPCGDynMeshRandomSelectionSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Select | Random");
}

FText UPCGDynMeshRandomSelectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects a seeded random Count or Percent of a mesh's vertices, edges or triangles: those of the element type "
		"it is evaluated in (the consumer's, or Selection Domain's), counted over the whole mesh. The same seed on the "
		"same mesh always picks the same elements.");
}

FString UPCGDynMeshRandomSelectionSettings::GetAdditionalTitleInformation() const
{
	return PCGUtilsRandomSubset::Describe(Random);
}
#endif

const FPCGDataTypeBaseId& UPCGDynMeshRandomSelectionSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshRandomSelectionSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	if (!PCGUtilsRandomSubset::Validate(InContext, TEXT("Select | Random"), Random))
	{
		return nullptr;
	}
	UPCGDynMeshRandomSelectionFactoryData* Factory = InFactory
		? Cast<UPCGDynMeshRandomSelectionFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGDynMeshRandomSelectionFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}
	Factory->Priority = Priority;
	Factory->Random = Random;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
