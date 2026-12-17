// Copyright Max Harris

#include "Elements/Selections/PCGDynMeshPolyGroupEdgesSelection.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshPolyGroupEdgesSelection"

namespace
{
	class FPolyGroupEdgesSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FPolyGroupEdgesSelectionOperation(const UPCGDynMeshPolyGroupEdgesSelectionFactoryData& Data)
			: GroupLayerName(Data.GroupLayerName), bIncludeOpenBoundary(Data.bIncludeOpenBoundary),
			  Filter(Data.Filter), GroupA(Data.GroupA), GroupB(Data.GroupB)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& Evaluation) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(Evaluation)) { return false; }
			Layer = nullptr;
			const UE::Geometry::FDynamicMesh3& Mesh = Evaluation.Mesh;
			if (GroupLayerName.IsNone())
			{
				// UDynamicMesh always enables default groups, so "no groups" in practice means every face in one group
				// (group 0 on most imported or welded meshes). Then no edge is a border: say so, since that is almost
				// never what someone wiring this node expects.
				bool bOneGroup = Mesh.TriangleCount() > 0;
				if (bOneGroup && Mesh.HasTriangleGroups())
				{
					int32 First = INDEX_NONE;
					for (const int32 TriangleID : Mesh.TriangleIndicesItr())
					{
						const int32 Group = Mesh.GetTriangleGroup(TriangleID);
						if (First == INDEX_NONE) { First = Group; }
						else if (Group != First) { bOneGroup = false; break; }
					}
				}
				if (bOneGroup)
				{
					PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NoDefaultGroups",
						"Select | PolyGroup Edges: every face of the mesh is in one default PolyGroup (or it has none), so no edge separates two groups{0}. "
						"Give it groups first (a Builder's PolyGroup Mode, DynMesh | Set PolyGroup), or read a named layer with PolyGroup Layer Name."),
						bIncludeOpenBoundary ? LOCTEXT("OnlyBoundary", "; only open boundary edges are selected") : FText::GetEmpty()), Context);
				}
				return true;
			}
			TArray<FString> Available;
			if (Mesh.HasAttributes())
			{
				for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
				{
					const UE::Geometry::FDynamicMeshPolygroupAttribute* Candidate = Mesh.Attributes()->GetPolygroupLayer(Index);
					if (Candidate->GetName() == GroupLayerName) { Layer = Candidate; return true; }
					Available.Add(Candidate->GetName().IsNone() ? FString::Printf(TEXT("(unnamed layer %d)"), Index) : Candidate->GetName().ToString());
				}
			}
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingLayer",
				"Select | PolyGroup Edges: PolyGroup Layer Name is '{0}', but the mesh has no PolyGroup layer of that name. Layers on the mesh: {1}."),
				FText::FromName(GroupLayerName),
				Available.IsEmpty() ? LOCTEXT("NoLayers", "none") : FText::FromString(FString::Join(Available, TEXT(", ")))), Context);
			return false;
		}

		virtual bool TestElement(int32 EdgeID) const override
		{
			const UE::Geometry::FDynamicMesh3& Mesh = SelectionContext->Mesh;
			if (!Mesh.IsEdge(EdgeID)) { return false; }
			// The same border reading the named Selection Outputs' layer rules use (Boolean's Seam is Between Two Groups).
			int32 First = INDEX_NONE, Second = INDEX_NONE;
			if (!PCGUtilsDynMeshLayerRules::EdgeGroups(Mesh, EdgeID, [this](int32 TriangleID) { return Group(TriangleID); }, First, Second))
			{
				// Open boundary: one side only, so it is never "between" two groups.
				if (!bIncludeOpenBoundary) { return false; }
				switch (Filter)
				{
				case EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup: return First == GroupA;
				case EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups: return false;
				default: return true;
				}
			}
			if (First == Second) { return false; }
			switch (Filter)
			{
			case EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup:
				return PCGUtilsDynMeshLayerRules::IsBetween(First, Second, { GroupA }, {});
			case EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups:
				return PCGUtilsDynMeshLayerRules::IsBetween(First, Second, { GroupA }, { GroupB });
			default:
				return true;
			}
		}

	private:
		int32 Group(int32 TriangleID) const
		{
			return Layer ? Layer->GetValue(TriangleID) : SelectionContext->Mesh.GetTriangleGroup(TriangleID);
		}

		FName GroupLayerName;
		bool bIncludeOpenBoundary = true;
		EPCGUtilsDynMeshPolyGroupEdgeFilter Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders;
		int32 GroupA = 0;
		int32 GroupB = 1;
		const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = nullptr;
	};
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshPolyGroupEdgesSelectionFactoryData::CreateNativeOperationInternal() const
{
	return MakeShared<FPolyGroupEdgesSelectionOperation>(*this);
}

void UPCGDynMeshPolyGroupEdgesSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		FName LayerName = GroupLayerName;
		bool bBoundary = bIncludeOpenBoundary;
		uint8 LocalFilter = static_cast<uint8>(Filter);
		int32 A = GroupA;
		int32 B = GroupB;
		Ar << LayerName << bBoundary << LocalFilter << A << B;
	}
}

UPCGDynMeshPolyGroupEdgesSelectionSettings::UPCGDynMeshPolyGroupEdgesSelectionSettings()
{
	SelectionElementType = EPCGUtilsDynMeshSelectionElementType::Edge;
}

#if WITH_EDITOR
FText UPCGDynMeshPolyGroupEdgesSelectionSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Select | PolyGroup Edges");
}

FText UPCGDynMeshPolyGroupEdgesSelectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Selects the modelling edges of a mesh: edges whose two faces are in different PolyGroups, as Modeling Mode's PolyGroup selection does, plus open boundary edges by default. "
		"The diagonals that split each quad into two triangles are never selected, because both triangles of a quad share a group. Reads the default PolyGroups or a named PolyGroup layer; "
		"can keep only the outline of one group or the border between two. Edge native: vertex and face consumers get the converted result. Supports reusable Selector and materialized Selection modes.");
}
#endif

FString UPCGDynMeshPolyGroupEdgesSelectionSettings::GetAdditionalTitleInformation() const
{
	FString Info = GroupLayerName.IsNone() ? FString() : GroupLayerName.ToString();
	if (Filter != EPCGUtilsDynMeshPolyGroupEdgeFilter::AllBorders)
	{
		const FString Range = Filter == EPCGUtilsDynMeshPolyGroupEdgeFilter::TouchingGroup
			? FString::Printf(TEXT("touching %d"), GroupA) : FString::Printf(TEXT("%d | %d"), GroupA, GroupB);
		Info = Info.IsEmpty() ? Range : Info + TEXT(" ") + Range;
	}
	return Info;
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshPolyGroupEdgesSelectionSettings::CreateFactory(FPCGContext* Context, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	if (Filter == EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups && GroupA == GroupB)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SameGroups",
			"Select | PolyGroup Edges: Filter is Between Two Groups, so Group A and Group B must differ, but both are {0}. "
			"A group has no border with itself; set Group B to the group on the other side."), FText::AsNumber(GroupA)), Context);
		return nullptr;
	}
	auto* Factory = InFactory ? Cast<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>(Context);
	if (!Factory) { return nullptr; }
	Factory->GroupLayerName = GroupLayerName;
	Factory->bIncludeOpenBoundary = bIncludeOpenBoundary;
	Factory->Filter = Filter;
	Factory->GroupA = GroupA;
	Factory->GroupB = GroupB;
	Factory->Priority = Priority;
	return Super::CreateFactory(Context, Factory);
}

#undef LOCTEXT_NAMESPACE
