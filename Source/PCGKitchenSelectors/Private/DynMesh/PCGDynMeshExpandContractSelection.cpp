// Copyright Max Harris

#include "DynMesh/PCGDynMeshExpandContractSelection.h"
#include "PCGUtilsSettingsBase.h"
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
	bool ExpandContractSelectionSteps(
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

	/**
	 * How many plain contract steps remove each element of Incoming (1 for the outline, 2 for the ring inside it...), by
	 * running the node's own single contract step until nothing is left. An element still there after MaxSteps gets
	 * MaxSteps + 1.
	 */
	bool ContractDepths(UDynamicMesh* MutableMesh, const UE::Geometry::FDynamicMesh3& Mesh,
		const UE::Geometry::FGeometrySelection& Incoming, EGeometryScriptIndexType IndexType, int32 MaxSteps,
		TMap<int32, int32>& OutDepth)
	{
		TArray<int32> CurrentIDs;
		if (!ToElementIDs(Mesh, Incoming, IndexType, CurrentIDs))
		{
			return false;
		}
		const bool bVertices = Incoming.ElementType == UE::Geometry::EGeometryElementType::Vertex;
		FPCGUtilsAdjacency Adjacency;
		TBitArray<> Selected;
		if (bVertices)
		{
			PCGUtilsDynMeshAdjacency::BuildVertexAdjacency(Mesh, Adjacency);
			Selected.Init(false, Adjacency.Num());
			for (const int32 ID : CurrentIDs) { if (Mesh.IsVertex(ID)) { Selected[ID] = true; } }
		}
		UE::Geometry::FGeometrySelection Current = Incoming;
		for (int32 Step = 1; Step <= MaxSteps && !CurrentIDs.IsEmpty(); ++Step)
		{
			TArray<int32> NextIDs;
			if (bVertices)
			{
				PCGUtilsAdjacencyOps::Contract(Adjacency, Selected, 1, /*bFromBoundary=*/false, PCGUtilsAdjacencyOps::FStepFilter());
				for (TConstSetBitIterator<> It(Selected); It; ++It) { NextIDs.Add(It.GetIndex()); }
			}
			else
			{
				if (!ExpandContractOnce(MutableMesh, Mesh, Current, 1, /*bContract=*/true, false, IndexType, NextIDs))
				{
					return false;
				}
			}
			const TSet<int32> Next(NextIDs);
			for (const int32 ID : CurrentIDs)
			{
				if (!Next.Contains(ID)) { OutDepth.Add(ID, Step); }
			}
			if (NextIDs.Num() == CurrentIDs.Num())
			{
				break; // Nothing more comes off (a closed selection with no boundary).
			}
			CurrentIDs = MoveTemp(NextIDs);
			if (!bVertices) { IDsToSelection(Mesh, Incoming.ElementType, CurrentIDs, Current); }
		}
		for (const int32 ID : CurrentIDs) { OutDepth.FindOrAdd(ID, MaxSteps + 1); }
		return true;
	}

	/** Calls Visit for every element of the same type that shares a vertex with ElementID (an edge, for vertices). */
	template<typename VisitFn>
	void ForEachNeighbour(const UE::Geometry::FDynamicMesh3& Mesh, UE::Geometry::EGeometryElementType Type, int32 ElementID, VisitFn&& Visit)
	{
		using namespace UE::Geometry;
		if (Type == EGeometryElementType::Vertex)
		{
			for (const int32 Other : Mesh.VtxVerticesItr(ElementID)) { Visit(Other); }
			return;
		}
		FIndex3i Corners(IndexConstants::InvalidID, IndexConstants::InvalidID, IndexConstants::InvalidID);
		if (Type == EGeometryElementType::Edge)
		{
			const FIndex2i V = Mesh.GetEdgeV(ElementID);
			Corners = FIndex3i(V.A, V.B, IndexConstants::InvalidID);
		}
		else
		{
			Corners = Mesh.GetTriangle(ElementID);
		}
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			if (Corners[Corner] == IndexConstants::InvalidID) { continue; }
			if (Type == EGeometryElementType::Edge)
			{
				for (const int32 Other : Mesh.VtxEdgesItr(Corners[Corner])) { if (Other != ElementID) { Visit(Other); } }
			}
			else
			{
				Mesh.EnumerateVertexTriangles(Corners[Corner], [&](int32 Other) { if (Other != ElementID) { Visit(Other); } });
			}
		}
	}

	/**
	 * Min Thickness: the elements of Incoming that must stay so no part of it is contracted thinner than MinThickness.
	 *
	 * Each element's depth is how many contract steps remove it. Climbing from an element to its deepest neighbour, again
	 * and again, ends on the ridge in the middle of the part it belongs to, at depth R. A part with ridge depth R keeps
	 * the elements deeper than L on both sides of its ridge: 2 (R - L) - 1 elements across a one-element ridge, 2 (R - L)
	 * across a two-element one. L = R - ceil((MinThickness + 1) / 2) keeps at least MinThickness (at most one more), and
	 * Iterations still caps L. A part already thinner than MinThickness has L <= 0 and loses nothing.
	 */
	bool ThicknessProtected(const UPCGDynamicMeshData* MeshData, const UE::Geometry::FGeometrySelection& Incoming,
		const UPCGDynMeshExpandContractSelectionFactoryData& Factory, TSet<int32>& OutKept)
	{
		const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
		EGeometryScriptIndexType IndexType = EGeometryScriptIndexType::Any;
		if (!Mesh || !GetIndexType(Incoming.ElementType, IndexType))
		{
			return false;
		}
		const int32 KeepEachSide = (Factory.MinThickness + 2) / 2; // ceil((MinThickness + 1) / 2)
		// Deep enough for every ridge a limit can matter for: a part whose ridge is deeper than Iterations + KeepEachSide
		// loses the full Iterations anyway.
		const int32 MaxSteps = Factory.Iterations + KeepEachSide + 1;
		TMap<int32, int32> Depth;
		if (!ContractDepths(const_cast<UDynamicMesh*>(DynamicMesh), *Mesh, Incoming, IndexType, MaxSteps, Depth))
		{
			return false;
		}

		// Ridge depth per element, deepest first, so each element's deeper neighbours are already resolved.
		TArray<TPair<int32, int32>> ByDepth;
		ByDepth.Reserve(Depth.Num());
		for (const TPair<int32, int32>& Pair : Depth) { ByDepth.Emplace(Pair.Value, Pair.Key); }
		ByDepth.Sort([](const TPair<int32, int32>& A, const TPair<int32, int32>& B) { return A.Key > B.Key; });
		TMap<int32, int32> Ridge;
		Ridge.Reserve(ByDepth.Num());
		for (const TPair<int32, int32>& Entry : ByDepth)
		{
			const int32 ElementID = Entry.Value;
			const int32 D = Entry.Key;
			int32 BestDepth = D;
			int32 BestRidge = D; // no deeper neighbour: this element is on a ridge
			ForEachNeighbour(*Mesh, Incoming.ElementType, ElementID, [&](int32 Other)
			{
				const int32* OtherDepth = Depth.Find(Other);
				if (!OtherDepth || *OtherDepth <= D) { return; }
				const int32 OtherRidge = Ridge.FindRef(Other);
				if (*OtherDepth > BestDepth || (*OtherDepth == BestDepth && OtherRidge > BestRidge))
				{
					BestDepth = *OtherDepth;
					BestRidge = OtherRidge;
				}
			});
			Ridge.Add(ElementID, BestRidge);
		}

		for (const TPair<int32, int32>& Pair : Depth)
		{
			const int32 MayLose = FMath::Clamp(Ridge.FindRef(Pair.Key) - KeepEachSide, 0, Factory.Iterations);
			if (Pair.Value > MayLose) { OutKept.Add(Pair.Key); }
		}
		return true;
	}

	/** ExpandContractSelectionSteps, then Min Thickness: a contract never removes an element that keeps a part thick enough. */
	bool ExpandContractSelection(
		const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FGeometrySelection& IncomingSelection,
		const UPCGDynMeshExpandContractSelectionFactoryData& Factory,
		TArray<int32>& OutIDs)
	{
		if (!ExpandContractSelectionSteps(MeshData, IncomingSelection, Factory, OutIDs))
		{
			return false;
		}
		if (!Factory.bContract || Factory.MinThickness <= 0 || Factory.Iterations <= 0 || IncomingSelection.IsEmpty())
		{
			return true;
		}
		TSet<int32> Kept;
		if (!ThicknessProtected(MeshData, IncomingSelection, Factory, Kept))
		{
			return false;
		}
		const TSet<int32> Already(OutIDs);
		for (const int32 ID : Kept)
		{
			if (!Already.Contains(ID)) { OutIDs.Add(ID); }
		}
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
	return PCGUtilsPaletteSearch::WithClassKeywords(this, Presets);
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
		if (bContract && MinThickness > 0)
		{
			int32 LocalMinThickness = MinThickness;
			Ar << LocalMinThickness;
		}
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
	Factory->MinThickness = MinThickness;
	Factory->bRandom = bRandom;
	Factory->Random = Random;
	return Factory;
}

#undef LOCTEXT_NAMESPACE
