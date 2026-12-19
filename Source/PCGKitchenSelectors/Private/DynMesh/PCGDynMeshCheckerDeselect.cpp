// Copyright Max Harris

#include "DynMesh/PCGDynMeshCheckerDeselect.h"
#include "PCGUtilsSettingsBase.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshCheckerDeselect"

namespace PCGUtilsDynMeshCheckerDeselect
{
	/** Calls Visit for every element of the same type that touches ElementID. */
	template <typename VisitType>
	void ForEachNeighbour(const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType ElementType, int32 ElementID, VisitType&& Visit)
	{
		using namespace UE::Geometry;
		switch (ElementType)
		{
		case EGeometryElementType::Vertex:
			for (const int32 Other : Mesh.VtxVerticesItr(ElementID))
			{
				Visit(Other);
			}
			break;
		case EGeometryElementType::Edge:
		{
			const FIndex2i Ends = Mesh.GetEdgeV(ElementID);
			for (int32 End = 0; End < 2; ++End)
			{
				for (const int32 Other : Mesh.VtxEdgesItr(Ends[End]))
				{
					if (Other != ElementID)
					{
						Visit(Other);
					}
				}
			}
			break;
		}
		case EGeometryElementType::Face:
		{
			const FIndex3i Neighbours = Mesh.GetTriNeighbourTris(ElementID);
			for (int32 Side = 0; Side < 3; ++Side)
			{
				if (Neighbours[Side] != FDynamicMesh3::InvalidID)
				{
					Visit(Neighbours[Side]);
				}
			}
			break;
		}
		default:
			break;
		}
	}

	void Apply(const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType ElementType,
		const TSet<int32>& Selection, int32 Selected, int32 Deselected, int32 Offset, TSet<int32>& OutKept)
	{
		OutKept.Reset();
		Selected = FMath::Max(Selected, 1);
		Deselected = FMath::Max(Deselected, 0);
		const int32 Period = Selected + Deselected;

		// Lowest ID first, so the start of every group, and so the whole pattern, depends only on the mesh.
		TArray<int32> Ordered = Selection.Array();
		Ordered.Sort();

		TSet<int32> Visited;
		Visited.Reserve(Ordered.Num());
		TArray<int32> Frontier, Next;
		for (const int32 Start : Ordered)
		{
			if (Visited.Contains(Start))
			{
				continue;
			}
			Visited.Add(Start);
			Frontier.Reset();
			Frontier.Add(Start);
			for (int32 Step = 0; !Frontier.IsEmpty(); ++Step)
			{
				// Mod of a possibly negative number, kept in 0 .. Period - 1.
				const int32 Place = (((Step + Offset) % Period) + Period) % Period;
				Next.Reset();
				for (const int32 ElementID : Frontier)
				{
					if (Place < Selected)
					{
						OutKept.Add(ElementID);
					}
					ForEachNeighbour(Mesh, ElementType, ElementID, [&Selection, &Visited, &Next](int32 Other)
					{
						if (Selection.Contains(Other) && !Visited.Contains(Other))
						{
							Visited.Add(Other);
							Next.Add(Other);
						}
					});
				}
				Swap(Frontier, Next);
			}
		}
	}
}

namespace
{
	class FCheckerDeselectOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FCheckerDeselectOperation(const UPCGDynMeshCheckerDeselectFactoryData* InFactory) : Factory(InFactory) {}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) || !Factory || !Factory->SeedFactory ||
				!Factory->SeedFactory->SupportsDomain(InSelectionContext.Domain))
			{
				return false;
			}
			const TSharedPtr<FPCGUtilsDynMeshSelectionOperation> SeedOperation = Factory->SeedFactory->CreateOperation(Context);
			if (!SeedOperation || !SeedOperation->Initialize(InSelectionContext))
			{
				return false;
			}

			using namespace UE::Geometry;
			const FDynamicMesh3& Mesh = InSelectionContext.Mesh;
			const EGeometryElementType ElementType = InSelectionContext.Domain.ElementType;
			TSet<int32> Seed;
			auto AddIfSelected = [&Seed, &SeedOperation](int32 ElementID)
			{
				if (SeedOperation->TestElement(ElementID))
				{
					Seed.Add(ElementID);
				}
			};
			if (ElementType == EGeometryElementType::Vertex)
			{
				for (const int32 ID : Mesh.VertexIndicesItr()) { AddIfSelected(ID); }
			}
			else if (ElementType == EGeometryElementType::Edge)
			{
				for (const int32 ID : Mesh.EdgeIndicesItr()) { AddIfSelected(ID); }
			}
			else if (ElementType == EGeometryElementType::Face)
			{
				for (const int32 ID : Mesh.TriangleIndicesItr()) { AddIfSelected(ID); }
			}
			else
			{
				return false;
			}

			PCGUtilsDynMeshCheckerDeselect::Apply(Mesh, ElementType, Seed, Factory->Selected, Factory->Deselected, Factory->Offset, Kept);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return Kept.Contains(ElementID);
		}

	private:
		TObjectPtr<const UPCGDynMeshCheckerDeselectFactoryData> Factory;
		TSet<int32> Kept;
	};
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshCheckerDeselectFactoryData::CreateOperationInternal() const
{
	return MakeShared<FCheckerDeselectOperation>(this);
}

void UPCGDynMeshCheckerDeselectFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		int32 LocalSelected = Selected, LocalDeselected = Deselected, LocalOffset = Offset;
		uint32 ChildCrc = SeedFactory ? SeedFactory->GetOrComputeCrc(true).GetValue() : 0;
		Ar << LocalSelected << LocalDeselected << LocalOffset << ChildCrc;
	}
}

#if WITH_EDITOR
FText UPCGDynMeshCheckerDeselectSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Select | Checker");
}

FText UPCGDynMeshCheckerDeselectSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Keeps a repeating pattern of an incoming DynMesh selection and drops the rest: Selected elements kept, then "
		"Deselected dropped, repeated. Selected elements that touch form a group (vertices sharing an edge, edges sharing "
		"a vertex, triangles sharing an edge); each group is walked outward from its lowest element ID, and Offset shifts "
		"where the pattern starts. Selection Domain sets the element type it works in (the input is converted to it).");
}

FString UPCGDynMeshCheckerDeselectSettings::GetAdditionalTitleInformation() const
{
	return FString::Printf(TEXT("%d on, %d off"), Selected, Deselected);
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshCheckerDeselectSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, MakeRepresentationPresets(LOCTEXT("DisplayName", "Select | Checker"), 0, 1));
}

void UPCGDynMeshCheckerDeselectSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	if (!ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 0, 1, OperationMode))
	{
		ensureMsgf(false, TEXT("Unknown Select | Checker preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshCheckerDeselectSettings::SelectorInputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshCheckerDeselectConstants::SeedSelectorPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), false, false).SetRequiredPin();
	return Pins;
}

UPCGUtilsDynMeshSelectionFactoryData* UPCGDynMeshCheckerDeselectSettings::CreateDecoratorFactory(
	FPCGContext* InContext, const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const
{
	if (!ChildSelector)
	{
		return nullptr;
	}
	if (Selected < 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SelectedRange",
			"Select | Checker: Selected is {0}; it must be 1 or more."), FText::AsNumber(Selected)), InContext);
		return nullptr;
	}
	if (Deselected < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DeselectedRange",
			"Select | Checker: Deselected is {0}; it must be 0 or more."), FText::AsNumber(Deselected)), InContext);
		return nullptr;
	}
	UPCGDynMeshCheckerDeselectFactoryData* Factory = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshCheckerDeselectFactoryData>(InContext);
	Factory->Priority = Priority;
	Factory->SeedFactory = ChildSelector;
	Factory->Selected = Selected;
	Factory->Deselected = Deselected;
	Factory->Offset = Offset;
	return Factory;
}

#undef LOCTEXT_NAMESPACE
