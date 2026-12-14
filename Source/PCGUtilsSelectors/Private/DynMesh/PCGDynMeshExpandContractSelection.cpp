// Copyright Max Harris

#include "DynMesh/PCGDynMeshExpandContractSelection.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Adjacency/PCGUtilsAdjacency.h"
#include "Geometry/PCGUtilsDynMeshAdjacency.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Selections/PCGDynamicMeshSelectionFilterBase.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshSelectionFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshExpandContractSelection"

namespace
{
	bool GetIndexType(
		UE::Geometry::EGeometryElementType ElementType,
		EGeometryScriptIndexType& OutIndexType)
	{
		switch (ElementType)
		{
		case UE::Geometry::EGeometryElementType::Vertex:
			OutIndexType = EGeometryScriptIndexType::Vertex;
			return true;
		case UE::Geometry::EGeometryElementType::Edge:
			OutIndexType = EGeometryScriptIndexType::Edge;
			return true;
		case UE::Geometry::EGeometryElementType::Face:
			OutIndexType = EGeometryScriptIndexType::Triangle;
			return true;
		default:
			return false;
		}
	}

	void AddElementToSelection(
		const UE::Geometry::FDynamicMesh3& Mesh,
		UE::Geometry::EGeometryElementType ElementType,
		int32 ElementID,
		UE::Geometry::FGeometrySelection& OutSelection)
	{
		using namespace UE::Geometry;
		switch (ElementType)
		{
		case EGeometryElementType::Vertex:
			if (Mesh.IsVertex(ElementID))
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshVertex(ElementID).Encoded());
			}
			break;
		case EGeometryElementType::Edge:
			if (Mesh.IsEdge(ElementID))
			{
				PCGDynamicMeshSelectionFilterHelpers::AddEdgeToSelection(Mesh, ElementID, OutSelection);
			}
			break;
		case EGeometryElementType::Face:
			if (Mesh.IsTriangle(ElementID))
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshTriangle(ElementID).Encoded());
			}
			break;
		default:
			break;
		}
	}

	/** The element IDs of Selection, in ElementType. False when the selection cannot be read in that type. */
	bool ToElementIDs(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection& Selection,
		EGeometryScriptIndexType IndexType, TArray<int32>& OutIDs)
	{
		OutIDs.Reset();
		if (Selection.IsEmpty())
		{
			return true;
		}
		FGeometryScriptMeshSelection ScriptSelection;
		ScriptSelection.SetSelection(Selection);
		return ScriptSelection.ConvertToMeshIndexArray(Mesh, OutIDs, IndexType) == IndexType;
	}

	/** One Geometry Script expand / contract of Iterations steps, read back in the incoming element type. */
	bool ExpandContractOnce(UDynamicMesh* DynamicMesh, const UE::Geometry::FDynamicMesh3& Mesh,
		const UE::Geometry::FGeometrySelection& IncomingSelection, int32 Iterations, bool bContract,
		bool bOnlyExpandToFaceNeighbours, EGeometryScriptIndexType IndexType, TArray<int32>& OutIDs)
	{
		FGeometryScriptMeshSelection ScriptSelection;
		ScriptSelection.SetSelection(IncomingSelection);
		FGeometryScriptMeshSelection ScriptResult;
		UGeometryScriptLibrary_MeshSelectionFunctions::ExpandContractMeshSelection(
			DynamicMesh, ScriptSelection, ScriptResult, Iterations, bContract, bOnlyExpandToFaceNeighbours);
		OutIDs.Reset();
		return ScriptResult.IsEmpty() || ScriptResult.ConvertToMeshIndexArray(Mesh, OutIDs, IndexType) == IndexType;
	}

	void IDsToSelection(const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType ElementType,
		TConstArrayView<int32> IDs, UE::Geometry::FGeometrySelection& OutSelection)
	{
		OutSelection = UE::Geometry::FGeometrySelection();
		OutSelection.InitializeTypes(ElementType, UE::Geometry::EGeometryTopologyType::Triangle);
		for (const int32 ID : IDs)
		{
			AddElementToSelection(Mesh, ElementType, ID, OutSelection);
		}
	}

	/**
	 * Expands or contracts IncomingSelection by Iterations steps. With Random, each step is one Geometry Script step
	 * whose changes (the elements it adds, or removes) are cut down to a random pick before the next step starts.
	 */
	bool ExpandContractSelection(
		const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FGeometrySelection& IncomingSelection,
		const UPCGDynMeshExpandContractSelectionFactoryData& Factory,
		TArray<int32>& OutIDs)
	{
		const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
		EGeometryScriptIndexType IndexType = EGeometryScriptIndexType::Any;
		if (!Mesh || IncomingSelection.TopologyType != UE::Geometry::EGeometryTopologyType::Triangle ||
			!GetIndexType(IncomingSelection.ElementType, IndexType))
		{
			return false;
		}

		UDynamicMesh* MutableMesh = const_cast<UDynamicMesh*>(DynamicMesh);
		if (IncomingSelection.IsEmpty() || Factory.Iterations <= 0)
		{
			return ToElementIDs(*Mesh, IncomingSelection, IndexType, OutIDs);
		}
		if (IncomingSelection.ElementType == UE::Geometry::EGeometryElementType::Vertex)
		{
			// Vertices run on the shared neighbour graph (PCGUtilsAdjacencyOps), the same code voxel cells use. The rule is
			// Geometry Script's: Expand adds every vertex one edge away; Contract removes every vertex with an unselected
			// vertex one edge away.
			TArray<int32> SeedIDs;
			if (!ToElementIDs(*Mesh, IncomingSelection, IndexType, SeedIDs))
			{
				return false;
			}
			FPCGUtilsAdjacency Adjacency;
			PCGUtilsDynMeshAdjacency::BuildVertexAdjacency(*Mesh, Adjacency);
			TBitArray<> Selected(false, Adjacency.Num());
			for (const int32 ID : SeedIDs)
			{
				if (Mesh->IsVertex(ID))
				{
					Selected[ID] = true;
				}
			}
			PCGUtilsAdjacencyOps::FStepFilter StepFilter;
			if (Factory.bRandom)
			{
				StepFilter = [&Factory](int32 Step, TArray<int32>& InOutChanged)
				{
					PCGUtilsRandomSubset::Pick(Factory.Random, Step, InOutChanged);
				};
			}
			if (Factory.bContract)
			{
				PCGUtilsAdjacencyOps::Contract(Adjacency, Selected, Factory.Iterations, /*bFromBoundary=*/false, StepFilter);
			}
			else
			{
				PCGUtilsAdjacencyOps::Expand(Adjacency, Selected, Factory.Iterations, StepFilter);
			}
			OutIDs.Reset();
			for (TConstSetBitIterator<> It(Selected); It; ++It)
			{
				OutIDs.Add(It.GetIndex());
			}
			return true;
		}
		if (!Factory.bRandom)
		{
			return ExpandContractOnce(MutableMesh, *Mesh, IncomingSelection, Factory.Iterations, Factory.bContract,
				Factory.bOnlyExpandToFaceNeighbours, IndexType, OutIDs);
		}

		TArray<int32> CurrentIDs;
		if (!ToElementIDs(*Mesh, IncomingSelection, IndexType, CurrentIDs))
		{
			return false;
		}
		UE::Geometry::FGeometrySelection Current = IncomingSelection;
		for (int32 Step = 0; Step < Factory.Iterations && !Current.IsEmpty(); ++Step)
		{
			TArray<int32> NextIDs;
			if (!ExpandContractOnce(MutableMesh, *Mesh, Current, 1, Factory.bContract,
				Factory.bOnlyExpandToFaceNeighbours, IndexType, NextIDs))
			{
				return false;
			}

			const TSet<int32> CurrentSet(CurrentIDs);
			const TSet<int32> NextSet(NextIDs);
			TArray<int32> Changed;
			for (const int32 ID : Factory.bContract ? CurrentIDs : NextIDs)
			{
				if (!(Factory.bContract ? NextSet : CurrentSet).Contains(ID))
				{
					Changed.AddUnique(ID);
				}
			}
			if (Changed.IsEmpty())
			{
				break;
			}

			PCGUtilsRandomSubset::Pick(Factory.Random, Step, Changed);
			if (Factory.bContract)
			{
				const TSet<int32> Removed(Changed);
				CurrentIDs.RemoveAll([&Removed](int32 ID) { return Removed.Contains(ID); });
			}
			else
			{
				for (const int32 ID : Changed)
				{
					CurrentIDs.AddUnique(ID);
				}
			}
			IDsToSelection(*Mesh, IncomingSelection.ElementType, CurrentIDs, Current);
		}
		OutIDs = MoveTemp(CurrentIDs);
		return true;
	}

	class FExpandContractSelectorOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FExpandContractSelectorOperation(const UPCGDynMeshExpandContractSelectionFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) ||
				!Factory || !Factory->SeedFactory || !InSelectionContext.MeshData ||
				!Factory->SeedFactory->SupportsDomain(InSelectionContext.Domain))
			{
				return false;
			}

			TSharedPtr<FPCGUtilsDynMeshSelectionOperation> SeedOperation = Factory->SeedFactory->CreateOperation(Context);
			if (!SeedOperation || !SeedOperation->Initialize(InSelectionContext))
			{
				return false;
			}

			const UE::Geometry::FDynamicMesh3& Mesh = InSelectionContext.Mesh;
			UE::Geometry::FGeometrySelection SeedSelection;
			SeedSelection.InitializeTypes(InSelectionContext.Domain.ElementType, InSelectionContext.Domain.TopologyType);
			auto AddIfSelected = [&](int32 ElementID)
			{
				if (SeedOperation->TestElement(ElementID))
				{
					AddElementToSelection(Mesh, InSelectionContext.Domain.ElementType, ElementID, SeedSelection);
				}
			};
			if (InSelectionContext.Domain.ElementType == UE::Geometry::EGeometryElementType::Vertex)
			{
				for (const int32 ID : Mesh.VertexIndicesItr()) { AddIfSelected(ID); }
			}
			else if (InSelectionContext.Domain.ElementType == UE::Geometry::EGeometryElementType::Edge)
			{
				for (const int32 ID : Mesh.EdgeIndicesItr()) { AddIfSelected(ID); }
			}
			else
			{
				for (const int32 ID : Mesh.TriangleIndicesItr()) { AddIfSelected(ID); }
			}

			TArray<int32> ResultIDs;
			if (!ExpandContractSelection(InSelectionContext.MeshData, SeedSelection, *Factory, ResultIDs))
			{
				return false;
			}
			ResultElementIDs.Append(ResultIDs);
			return true;
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return ResultElementIDs.Contains(ElementID);
		}

	private:
		TObjectPtr<const UPCGDynMeshExpandContractSelectionFactoryData> Factory;
		TSet<int32> ResultElementIDs;
	};
}

#if WITH_EDITOR
FText UPCGDynMeshExpandContractSelectionSettings::GetUndecoratedNodeTitle() const
{
	return bContract
		? LOCTEXT("ContractTitle", "Select | Contract")
		: LOCTEXT("ExpandTitle", "Select | Expand");
}

FText UPCGDynMeshExpandContractSelectionSettings::GetNodeTooltipText() const
{
	return bContract
		? LOCTEXT("ContractTooltip", "Shrinks an incoming DynMesh selection by removing connected boundary elements for each iteration. Selection Domain sets the element type it works in (the input is converted to it); Random removes only a random share each step.")
		: LOCTEXT("ExpandTooltip", "Grows an incoming DynMesh selection to connected neighbouring elements for each iteration. Selection Domain sets the element type it works in (the input is converted to it); Random adds only a random share each step.");
}

EPCGChangeType UPCGDynMeshExpandContractSelectionSettings::GetChangeTypeForProperty(
	FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	// The compact title is Expand or Contract, plus the Selection Domain glyph.
	const FName Name = PropertyChangedEvent.GetMemberPropertyName();
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExpandContractSelectionSettings, bContract) ||
		Name == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExpandContractSelectionSettings, SelectionDomain))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGPreConfiguredSettingsInfo>
UPCGDynMeshExpandContractSelectionSettings::GetPreconfiguredInfo() const
{
	TArray<FPCGPreConfiguredSettingsInfo> Presets = MakeRepresentationPresets(
		LOCTEXT("ExpandDisplayName", "Select | Expand"), 0, 1);
	Presets.Append(MakeRepresentationPresets(
		LOCTEXT("ContractDisplayName", "Select | Contract"), 2, 3));
	return Presets;
}

void UPCGDynMeshExpandContractSelectionSettings::ApplyPreconfiguredSettings(
	const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	if (ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 0, 1, OperationMode))
	{
		bContract = false;
	}
	else if (ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex, 2, 3, OperationMode))
	{
		bContract = true;
	}
	else
	{
		ensureMsgf(false, TEXT("Unknown DynMesh Expand/Contract Selection preconfiguration index: %d"),
			PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshExpandContractSelectionSettings::SelectorInputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), false, false).SetRequiredPin();
	return Pins;
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation>
UPCGDynMeshExpandContractSelectionFactoryData::CreateOperationInternal() const
{
	return MakeShared<FExpandContractSelectorOperation>(this);
}

void UPCGDynMeshExpandContractSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		int32 IterationCount = Iterations;
		bool bIsContract = bContract;
		bool bFaceNeighboursOnly = bOnlyExpandToFaceNeighbours;
		uint32 ChildCrc = SeedFactory ? SeedFactory->GetOrComputeCrc(true).GetValue() : 0;
		Ar << IterationCount;
		Ar << bIsContract;
		Ar << bFaceNeighboursOnly;
		Ar << ChildCrc;
		bool bLocalRandom = bRandom;
		Ar << bLocalRandom;
		if (bRandom)
		{
			PCGUtilsRandomSubset::AddToCrc(Ar, Random);
		}
	}
}

UPCGUtilsDynMeshSelectionFactoryData*
UPCGDynMeshExpandContractSelectionSettings::CreateDecoratorFactory(
	FPCGContext* InContext,
	const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const
{
	if (!ChildSelector)
	{
		return nullptr;
	}
	if (bRandom && !PCGUtilsRandomSubset::Validate(InContext, bContract ? TEXT("Select | Contract") : TEXT("Select | Expand"), Random))
	{
		return nullptr;
	}
	UPCGDynMeshExpandContractSelectionFactoryData* Factory =
		PCGUtilsAsyncObjects::NewObject<UPCGDynMeshExpandContractSelectionFactoryData>(InContext);
	Factory->Priority = Priority;
	Factory->SeedFactory = ChildSelector;
	Factory->Iterations = Iterations;
	Factory->bContract = bContract;
	Factory->bOnlyExpandToFaceNeighbours = bOnlyExpandToFaceNeighbours;
	Factory->bRandom = bRandom;
	Factory->Random = Random;
	return Factory;
}

#undef LOCTEXT_NAMESPACE
