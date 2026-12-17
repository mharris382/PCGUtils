// Copyright Max Harris

// FPCGUtilsDynMeshProcessOperation::ExecuteOnIslands: the island vertex limit, and running an operation on each island
// of a mesh on its own. See Docs/PCGUtilsDynMesh/IslandProcessing.md.

#include "Elements/PCGUtilsDynMeshProcessOperation.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGUtilsDynMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshEditor.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Helpers/PCGUtilsWorkUnits.h"
#include "PCGUtilsDynMesh.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshIslandExecute"

namespace PCGUtilsDynMeshIslandExecute
{
	using namespace UE::Geometry;

	/** One island being processed on its own. */
	struct FIslandWork
	{
		TArray<int32> BaseTriangles;
		int32 VertexCount = 0;
		/** Base element ID to the island mesh's, before the operation. */
		TMap<int32, int32> BaseToIslandTriangle;
		TMap<int32, int32> BaseToIslandVertex;
		UPCGDynamicMeshData* Data = nullptr;
		UPCGDynamicMeshSelectionData* SelectionData = nullptr;
		FGeometrySelection Selection;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		bool bProcessed = false;
	};

	/** The triangle a selected element belongs to (any one of them for a vertex), or INDEX_NONE. */
	int32 TriangleOfSelected(const FDynamicMesh3& Mesh, EGeometryElementType ElementType, uint64 Encoded)
	{
		const FGeoSelectionID ID(Encoded);
		if (ElementType == EGeometryElementType::Face)
		{
			return Mesh.IsTriangle(static_cast<int32>(ID.GeometryID)) ? static_cast<int32>(ID.GeometryID) : INDEX_NONE;
		}
		if (ElementType == EGeometryElementType::Edge)
		{
			const FMeshTriEdgeID TriEdge(ID.GeometryID);
			return Mesh.IsTriangle(static_cast<int32>(TriEdge.TriangleID)) ? static_cast<int32>(TriEdge.TriangleID) : INDEX_NONE;
		}
		const int32 VertexID = static_cast<int32>(ID.GeometryID);
		if (!Mesh.IsVertex(VertexID)) { return INDEX_NONE; }
		int32 Found = INDEX_NONE;
		Mesh.EnumerateVertexTriangles(VertexID, [&Found](int32 TriangleID) { if (Found == INDEX_NONE) { Found = TriangleID; } });
		return Found;
	}

	/** Adds a selected base element to the island's own selection, renumbered. False when it is not in the island. */
	bool AddToIslandSelection(FIslandWork& Work, EGeometryElementType ElementType, uint64 Encoded)
	{
		const FGeoSelectionID ID(Encoded);
		if (ElementType == EGeometryElementType::Face)
		{
			const int32* Triangle = Work.BaseToIslandTriangle.Find(static_cast<int32>(ID.GeometryID));
			if (!Triangle) { return false; }
			Work.Selection.Selection.Add(FGeoSelectionID::MeshTriangle(*Triangle).Encoded());
			return true;
		}
		if (ElementType == EGeometryElementType::Edge)
		{
			// The island keeps each triangle's corner order, so the edge's index within its triangle is unchanged.
			const FMeshTriEdgeID TriEdge(ID.GeometryID);
			const int32* Triangle = Work.BaseToIslandTriangle.Find(static_cast<int32>(TriEdge.TriangleID));
			if (!Triangle) { return false; }
			Work.Selection.Selection.Add(FGeoSelectionID::MeshEdge(FMeshTriEdgeID(*Triangle, TriEdge.TriEdgeIndex)).Encoded());
			return true;
		}
		const int32* Vertex = Work.BaseToIslandVertex.Find(static_cast<int32>(ID.GeometryID));
		if (!Vertex) { return false; }
		Work.Selection.Selection.Add(FGeoSelectionID::MeshVertex(*Vertex).Encoded());
		return true;
	}

	/** Copies every weight layer value of the mapped vertices from one mesh to the other (layers matched by index). */
	template <typename MapType>
	void CopyWeightLayers(const FDynamicMesh3& From, FDynamicMesh3& To, const MapType& FromToVertex)
	{
		if (!From.HasAttributes() || !To.HasAttributes()) { return; }
		const int32 NumLayers = FMath::Min(From.Attributes()->NumWeightLayers(), To.Attributes()->NumWeightLayers());
		for (int32 LayerIndex = 0; LayerIndex < NumLayers; ++LayerIndex)
		{
			const FDynamicMeshWeightAttribute* FromLayer = From.Attributes()->GetWeightLayer(LayerIndex);
			FDynamicMeshWeightAttribute* ToLayer = To.Attributes()->GetWeightLayer(LayerIndex);
			for (const TPair<int32, int32>& Pair : FromToVertex)
			{
				float Value = 0.0f;
				FromLayer->GetValue(Pair.Key, &Value);
				ToLayer->SetValue(Pair.Value, &Value);
			}
		}
	}

	/** Gives To every polygroup and weight layer From has that To lacks, by name, appended in From's order. */
	void AddMissingLayers(const FDynamicMesh3& From, FDynamicMesh3& To)
	{
		if (!From.HasAttributes()) { return; }
		if (!To.HasAttributes()) { To.EnableAttributes(); }
		if (From.HasTriangleGroups() && !To.HasTriangleGroups()) { To.EnableTriangleGroups(0); }
		const FDynamicMeshAttributeSet* FromSet = From.Attributes();
		FDynamicMeshAttributeSet* ToSet = To.Attributes();
		for (int32 Index = ToSet->NumPolygroupLayers(); Index < FromSet->NumPolygroupLayers(); ++Index)
		{
			ToSet->SetNumPolygroupLayers(Index + 1);
			ToSet->GetPolygroupLayer(Index)->SetName(FromSet->GetPolygroupLayer(Index)->GetName());
		}
		for (int32 Index = ToSet->NumWeightLayers(); Index < FromSet->NumWeightLayers(); ++Index)
		{
			ToSet->SetNumWeightLayers(Index + 1);
			ToSet->GetWeightLayer(Index)->SetName(FromSet->GetWeightLayer(Index)->GetName());
		}
		if (FromSet->HasMaterialID() && !ToSet->HasMaterialID()) { ToSet->EnableMaterialID(); }
		if (FromSet->HasPrimaryColors() && !ToSet->HasPrimaryColors()) { ToSet->EnablePrimaryColors(); }
		if (FromSet->NumUVLayers() > ToSet->NumUVLayers()) { ToSet->SetNumUVLayers(FromSet->NumUVLayers()); }
		if (FromSet->NumNormalLayers() > ToSet->NumNormalLayers()) { ToSet->SetNumNormalLayers(FromSet->NumNormalLayers()); }
	}

	/** Builds the island's own mesh from its base triangles: same attributes, same PolyGroup IDs, same corner order. */
	void ExtractIsland(const FDynamicMesh3& Base, FIslandWork& Work, FDynamicMesh3& OutIsland)
	{
		OutIsland.EnableMatchingAttributes(Base);
		FDynamicMeshEditor Editor(&OutIsland);
		FMeshIndexMappings Maps;
		FDynamicMeshEditResult Result;
		Editor.AppendTriangles(&Base, Work.BaseTriangles, Maps, Result, /*bComputeTriangleMap=*/true);

		Work.BaseToIslandTriangle.Reserve(Work.BaseTriangles.Num());
		for (const int32 BaseTriangle : Work.BaseTriangles)
		{
			Work.BaseToIslandTriangle.Add(BaseTriangle, Maps.GetNewTriangle(BaseTriangle));
		}
		for (const int32 BaseTriangle : Work.BaseTriangles)
		{
			const FIndex3i BaseCorners = Base.GetTriangle(BaseTriangle);
			const FIndex3i IslandCorners = OutIsland.GetTriangle(Work.BaseToIslandTriangle[BaseTriangle]);
			for (int32 Corner = 0; Corner < 3; ++Corner) { Work.BaseToIslandVertex.Add(BaseCorners[Corner], IslandCorners[Corner]); }
		}
		CopyWeightLayers(Base, OutIsland, Work.BaseToIslandVertex);

		// AppendTriangles gives the island new PolyGroup IDs. Put the base's back, and start the island's group counter
		// at the base's, so a group the operation allocates is recognisably new (see the rejoin).
		if (Base.HasTriangleGroups() && OutIsland.HasTriangleGroups() && OutIsland.TriangleCount() > 0)
		{
			for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle)
			{
				OutIsland.SetTriangleGroup(Pair.Value, Base.GetTriangleGroup(Pair.Key));
			}
			const int32 First = *OutIsland.TriangleIndicesItr().begin();
			const int32 FirstGroup = OutIsland.GetTriangleGroup(First);
			if (Base.MaxGroupID() > 0) { OutIsland.SetTriangleGroup(First, Base.MaxGroupID() - 1); }
			OutIsland.SetTriangleGroup(First, FirstGroup);
		}
	}

	/** True when Island still has exactly the triangles it was extracted with: same IDs, same vertices, nothing added. */
	bool HasSameTopology(const FDynamicMesh3& Base, const FIslandWork& Work, const FDynamicMesh3& Island)
	{
		if (Island.TriangleCount() != Work.BaseTriangles.Num() || Island.VertexCount() != Work.BaseToIslandVertex.Num()) { return false; }
		for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle)
		{
			if (!Island.IsTriangle(Pair.Value)) { return false; }
			const FIndex3i BaseCorners = Base.GetTriangle(Pair.Key);
			const FIndex3i IslandCorners = Island.GetTriangle(Pair.Value);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				if (Work.BaseToIslandVertex.FindRef(BaseCorners[Corner], INDEX_NONE) != IslandCorners[Corner]) { return false; }
			}
		}
		return true;
	}

	/** Copies an overlay's triangles from the island to the same triangles of the base. Skipped when nothing differs. */
	template <int32 Dim>
	void WriteBackOverlay(const TDynamicMeshOverlay<float, Dim>* From, TDynamicMeshOverlay<float, Dim>* To, const TMap<int32, int32>& BaseToIslandTriangle)
	{
		if (!From || !To) { return; }
		bool bSame = true;
		for (const TPair<int32, int32>& Pair : BaseToIslandTriangle)
		{
			const bool bSet = From->IsSetTriangle(Pair.Value);
			if (bSet != To->IsSetTriangle(Pair.Key)) { bSame = false; break; }
			if (!bSet) { continue; }
			const FIndex3i FromElements = From->GetTriangle(Pair.Value);
			const FIndex3i ToElements = To->GetTriangle(Pair.Key);
			for (int32 Corner = 0; Corner < 3 && bSame; ++Corner)
			{
				float A[Dim], B[Dim];
				From->GetElement(FromElements[Corner], A);
				To->GetElement(ToElements[Corner], B);
				bSame = FMemory::Memcmp(A, B, sizeof(A)) == 0;
			}
			if (!bSame) { break; }
		}
		if (bSame) { return; }
		for (const TPair<int32, int32>& Pair : BaseToIslandTriangle) { To->UnsetTriangle(Pair.Key, true); }
		TMap<int32, int32> ElementMap;
		for (const TPair<int32, int32>& Pair : BaseToIslandTriangle)
		{
			if (!From->IsSetTriangle(Pair.Value)) { continue; }
			const FIndex3i FromElements = From->GetTriangle(Pair.Value);
			FIndex3i NewElements;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32* Found = ElementMap.Find(FromElements[Corner]);
				if (!Found)
				{
					float Value[Dim];
					From->GetElement(FromElements[Corner], Value);
					Found = &ElementMap.Add(FromElements[Corner], To->AppendElement(Value));
				}
				NewElements[Corner] = *Found;
			}
			To->SetTriangle(Pair.Key, NewElements);
		}
	}

	/** Writes an island whose topology is unchanged back onto its own triangles and vertices of the base. */
	void WriteBackInPlace(FDynamicMesh3& Base, const FIslandWork& Work, const FDynamicMesh3& Island, int32 FirstNewGroup)
	{
		for (const TPair<int32, int32>& Pair : Work.BaseToIslandVertex)
		{
			Base.SetVertex(Pair.Key, Island.GetVertex(Pair.Value));
		}
		if (Base.HasTriangleGroups() && Island.HasTriangleGroups())
		{
			// A group the operation allocated on this island gets an ID no other island has.
			TMap<int32, int32> NewGroups;
			for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle)
			{
				int32 GroupID = Island.GetTriangleGroup(Pair.Value);
				if (GroupID >= FirstNewGroup)
				{
					int32* Mapped = NewGroups.Find(GroupID);
					GroupID = Mapped ? *Mapped : NewGroups.Add(GroupID, Base.AllocateTriangleGroup());
				}
				if (Base.GetTriangleGroup(Pair.Key) != GroupID) { Base.SetTriangleGroup(Pair.Key, GroupID); }
			}
		}
		if (!Base.HasAttributes() || !Island.HasAttributes()) { return; }
		const FDynamicMeshAttributeSet* From = Island.Attributes();
		FDynamicMeshAttributeSet* To = Base.Attributes();
		if (From->HasMaterialID() && To->HasMaterialID())
		{
			for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle)
			{
				To->GetMaterialID()->SetValue(Pair.Key, From->GetMaterialID()->GetValue(Pair.Value));
			}
		}
		for (int32 Layer = 0; Layer < FMath::Min(From->NumPolygroupLayers(), To->NumPolygroupLayers()); ++Layer)
		{
			for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle)
			{
				To->GetPolygroupLayer(Layer)->SetValue(Pair.Key, From->GetPolygroupLayer(Layer)->GetValue(Pair.Value));
			}
		}
		TArray<TPair<int32, int32>> IslandToBaseVertex;
		IslandToBaseVertex.Reserve(Work.BaseToIslandVertex.Num());
		for (const TPair<int32, int32>& Pair : Work.BaseToIslandVertex) { IslandToBaseVertex.Emplace(Pair.Value, Pair.Key); }
		CopyWeightLayers(Island, Base, IslandToBaseVertex);
		for (int32 Layer = 0; Layer < FMath::Min(From->NumNormalLayers(), To->NumNormalLayers()); ++Layer)
		{
			WriteBackOverlay<3>(From->GetNormalLayer(Layer), To->GetNormalLayer(Layer), Work.BaseToIslandTriangle);
		}
		for (int32 Layer = 0; Layer < FMath::Min(From->NumUVLayers(), To->NumUVLayers()); ++Layer)
		{
			WriteBackOverlay<2>(From->GetUVLayer(Layer), To->GetUVLayer(Layer), Work.BaseToIslandTriangle);
		}
		if (From->HasPrimaryColors() && To->HasPrimaryColors())
		{
			WriteBackOverlay<4>(From->PrimaryColors(), To->PrimaryColors(), Work.BaseToIslandTriangle);
		}
	}
}

bool FPCGUtilsDynMeshProcessOperation::ExecuteOnIslands(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshIslandExecute;

	const FPCGUtilsDynMeshIslandOptions& Options = IslandOptions;
	UDynamicMesh* MeshObject = Options.bEnabled && Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	const FDynamicMesh3* Mesh = MeshObject ? MeshObject->GetMeshPtr() : nullptr;
	if (!Mesh || Mesh->TriangleCount() == 0)
	{
		return Execute(Invocation, OutOutcome);
	}

	const FGeometrySelection* Selection = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
	if (Selection && Selection->Selection.IsEmpty())
	{
		// Nothing to work on: the operation decides what an empty selection means.
		return Execute(Invocation, OutOutcome);
	}

	// The island record. In immediate mode the invocation's mesh is a fresh copy of the upstream data's, with the same
	// element IDs, so the upstream data's record (kept there, and reused when this node runs again) holds for it.
	TArray<FPCGUtilsDynMeshIsland> Islands;
	{
		const UDynamicMesh* SourceObject = Invocation.SourceMeshData ? Invocation.SourceMeshData->GetDynamicMesh() : nullptr;
		const FDynamicMesh3* SourceMesh = SourceObject ? SourceObject->GetMeshPtr() : nullptr;
		const bool bSourceMatches = SourceMesh && SourceMesh->TriangleCount() == Mesh->TriangleCount() &&
			SourceMesh->MaxTriangleID() == Mesh->MaxTriangleID() && SourceMesh->VertexCount() == Mesh->VertexCount();
		PCGUtilsDynMeshIslands::Get(bSourceMatches ? Invocation.SourceMeshData : Invocation.MeshData, Islands);
		Islands.RemoveAll([Mesh](const FPCGUtilsDynMeshIsland& Island) { return !Mesh->IsTriangle(Island.SeedTriangle); });
	}

	auto Cancel = [&](int32 IslandNumber, int32 NumIslands, int32 VertexCount)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("IslandOverLimit",
			"{0} input {1}: island {2} of {3} has {4} vertices, more than Island Max Vertex Limit ({5}). The operation was "
			"cancelled for this input so it does not lock the editor. Simplify or split the input mesh, raise Island Max "
			"Vertex Limit, or untick it under Optimizations to run whatever the size."),
			FText::FromString(Options.NodeLabel), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(IslandNumber),
			FText::AsNumber(NumIslands), FText::AsNumber(VertexCount), FText::AsNumber(Options.IslandMaxVertexLimit)), Invocation.Context);
		return false;
	};

	if (Islands.Num() <= 1)
	{
		if (Options.bEnforceMaxVertexLimit && Mesh->VertexCount() > Options.IslandMaxVertexLimit)
		{
			return Cancel(1, 1, Mesh->VertexCount());
		}
		return Execute(Invocation, OutOutcome);
	}

	// The islands the operation would work on: every island without a selection, otherwise those holding a selected
	// element. Each is found by walking outward from one of its elements, so untouched islands cost nothing.
	const bool bTriangleSelection = !Selection || Selection->TopologyType == EGeometryTopologyType::Triangle;
	TArray<FIslandWork> Works;
	if (!Selection || !bTriangleSelection)
	{
		Works.Reserve(Islands.Num());
		for (const FPCGUtilsDynMeshIsland& Island : Islands)
		{
			FIslandWork& Work = Works.AddDefaulted_GetRef();
			Work.BaseTriangles.Reserve(Island.TriangleCount);
			Work.VertexCount = PCGUtilsDynMeshIslands::CollectIsland(*Mesh, Island.SeedTriangle, Work.BaseTriangles);
		}
	}
	else
	{
		TSet<int32> Claimed;
		for (const uint64 Encoded : Selection->Selection)
		{
			const int32 TriangleID = TriangleOfSelected(*Mesh, Selection->ElementType, Encoded);
			if (TriangleID == INDEX_NONE || Claimed.Contains(TriangleID)) { continue; }
			FIslandWork& Work = Works.AddDefaulted_GetRef();
			Work.VertexCount = PCGUtilsDynMeshIslands::CollectIsland(*Mesh, TriangleID, Work.BaseTriangles);
			Claimed.Append(Work.BaseTriangles);
		}
	}

	if (Options.bEnforceMaxVertexLimit)
	{
		for (int32 Index = 0; Index < Works.Num(); ++Index)
		{
			if (Works[Index].VertexCount > Options.IslandMaxVertexLimit)
			{
				return Cancel(Index + 1, Islands.Num(), Works[Index].VertexCount);
			}
		}
	}

	if (!Options.bProcessIslandsInParallel || !SupportsIslandExecute() || !bTriangleSelection || Works.IsEmpty())
	{
		return Execute(Invocation, OutOutcome);
	}

	// Split. Each island gets its own mesh data (the input's metadata and materials, so @Data reads still work) and,
	// with a selection, its own renumbered selection.
	for (FIslandWork& Work : Works)
	{
		FDynamicMesh3 IslandMesh;
		ExtractIsland(*Mesh, Work, IslandMesh);
		TArray<UMaterialInterface*> Materials;
		for (UMaterialInterface* Material : Invocation.MeshData->GetMaterials()) { Materials.Add(Material); }
		Work.Data = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshData>(Invocation.Context);
		Work.Data->InitializeFromData(Invocation.MeshData);
		Work.Data->Initialize(MoveTemp(IslandMesh), Materials);
	}
	if (Selection)
	{
		for (FIslandWork& Work : Works) { Work.Selection.InitializeTypes(Selection->ElementType, Selection->TopologyType); }
		for (const uint64 Encoded : Selection->Selection)
		{
			for (FIslandWork& Work : Works)
			{
				if (AddToIslandSelection(Work, Selection->ElementType, Encoded)) { break; }
			}
		}
		for (FIslandWork& Work : Works)
		{
			Work.SelectionData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Invocation.Context);
			Work.SelectionData->Initialize(Work.Data, Work.Selection);
		}
	}

	const bool bParallel = SupportsParallelExecute() && PCGUtilsParallelInputs::IsEnabledGlobally();
	UE_LOG(LogPCGUtilsDynMesh, Verbose, TEXT("%s input %d: processing %d of %d islands separately (%s)."),
		*Options.NodeLabel, Invocation.InputIndex, Works.Num(), Islands.Num(), bParallel ? TEXT("in parallel") : TEXT("one at a time"));
	auto RunIsland = [&](int32 Index)
	{
		FIslandWork& Work = Works[Index];
		FPCGUtilsDynMeshProcessInvocation IslandInvocation = Invocation;
		IslandInvocation.MeshData = Work.Data;
		IslandInvocation.SelectionData = Work.SelectionData;
		IslandInvocation.bIsIsland = true;
		IslandInvocation.IslandIndex = Index;
		Work.bProcessed = Execute(IslandInvocation, Work.Outcome);
	};
	// The shared runner (PCGUtilsWorkUnits) runs the first island alone: a failure every island would repeat (a missing
	// @Data value, a bad setting) is then reported once, and the rest are not started.
	const PCGUtilsWorkUnits::FRunResult RunResult = PCGUtilsWorkUnits::Run(Invocation.Context, Works.Num(), bParallel, [&](int32 Index)
	{
		RunIsland(Index);
		return Works[Index].bProcessed;
	});
	if (RunResult.FirstFailed == 0) { return false; }

	// One summary for the input, not one per island.
	TSharedPtr<FPCGUtilsDynMeshIslandReport> Report;
	for (const FIslandWork& Work : Works)
	{
		if (!Work.Outcome.IslandReport) { continue; }
		if (!Report) { Report = Work.Outcome.IslandReport; }
		else { Report->Merge(*Work.Outcome.IslandReport); }
	}
	if (Report) { LogIslandReport(Invocation, *Report); }
	for (const FIslandWork& Work : Works)
	{
		// As the whole mesh failing would: the input is discarded (each failure has logged its reason).
		if (!Work.bProcessed) { return false; }
	}

	// Rejoin. An island whose topology the operation left alone is written back in place, so every element ID of the
	// mesh still means what it did. Otherwise its old triangles are removed and the result appended. Untouched islands
	// are never written.
	FGeometrySelection ResultSelection;
	bool bResultTyped = false;
	bool bAllKept = true;
	MeshObject->EditMesh([&](FDynamicMesh3& Base)
	{
		const int32 FirstNewGroup = Base.HasTriangleGroups() ? Base.MaxGroupID() : 0;
		TArray<bool> InPlace;
		InPlace.Reserve(Works.Num());
		for (const FIslandWork& Work : Works)
		{
			InPlace.Add(HasSameTopology(Base, Work, *Work.Data->GetDynamicMesh()->GetMeshPtr()));
		}
		FDynamicMeshEditor Editor(&Base);
		for (int32 Index = 0; Index < Works.Num(); ++Index)
		{
			if (!InPlace[Index]) { Editor.RemoveTriangles(Works[Index].BaseTriangles, /*bRemoveIsolatedVerts=*/true); }
		}
		for (int32 Index = 0; Index < Works.Num(); ++Index)
		{
			const FIslandWork& Work = Works[Index];
			const FDynamicMesh3& Island = *Work.Data->GetDynamicMesh()->GetMeshPtr();
			// Layers the operation added (a pass or region record) exist on every island; give them to the base too.
			AddMissingLayers(Island, Base);

			// Island element ID to the joined mesh's.
			TFunction<int32(int32)> ToBaseTriangle;
			TFunction<int32(int32)> ToBaseVertex;
			TMap<int32, int32> IslandToBaseTriangle, IslandToBaseVertex;
			FMeshIndexMappings Maps;
			if (InPlace[Index])
			{
				WriteBackInPlace(Base, Work, Island, FirstNewGroup);
				for (const TPair<int32, int32>& Pair : Work.BaseToIslandTriangle) { IslandToBaseTriangle.Add(Pair.Value, Pair.Key); }
				for (const TPair<int32, int32>& Pair : Work.BaseToIslandVertex) { IslandToBaseVertex.Add(Pair.Value, Pair.Key); }
				ToBaseTriangle = [&IslandToBaseTriangle](int32 ID) { const int32* Found = IslandToBaseTriangle.Find(ID); return Found ? *Found : INDEX_NONE; };
				ToBaseVertex = [&IslandToBaseVertex](int32 ID) { const int32* Found = IslandToBaseVertex.Find(ID); return Found ? *Found : INDEX_NONE; };
			}
			else
			{
				Editor.AppendMesh(&Island, Maps);
				if (Base.HasTriangleGroups() && Island.HasTriangleGroups())
				{
					// A PolyGroup that was on the mesh before the operation keeps its ID. One the operation allocated on
					// this island keeps the new ID AppendMesh gave it, which no other island shares.
					for (const int32 TriangleID : Island.TriangleIndicesItr())
					{
						const int32 GroupID = Island.GetTriangleGroup(TriangleID);
						if (GroupID < FirstNewGroup) { Base.SetTriangleGroup(Maps.GetNewTriangle(TriangleID), GroupID); }
					}
				}
				ToBaseTriangle = [&Maps, &Island](int32 ID) { return Island.IsTriangle(ID) ? Maps.GetNewTriangle(ID) : INDEX_NONE; };
				ToBaseVertex = [&Maps, &Island](int32 ID) { return Island.IsVertex(ID) ? Maps.GetNewVertex(ID) : INDEX_NONE; };
			}

			// This island's part of the result selection: what the operation reported, or, where it kept the selection
			// and the IDs still hold, the selection it was given.
			const FGeometrySelection* IslandResult = nullptr;
			if (Work.Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Replace && Work.Outcome.NewSelectionData)
			{
				IslandResult = &Work.Outcome.NewSelectionData->GetSelection();
				bAllKept = false;
			}
			else if (Work.Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Preserve && InPlace[Index])
			{
				IslandResult = Selection ? &Work.Selection : nullptr;
			}
			else
			{
				bAllKept = false;
			}
			if (!IslandResult || IslandResult->TopologyType != EGeometryTopologyType::Triangle) { continue; }
			if (!bResultTyped)
			{
				ResultSelection.InitializeTypes(IslandResult->ElementType, IslandResult->TopologyType);
				bResultTyped = true;
			}
			if (IslandResult->ElementType != ResultSelection.ElementType) { continue; }
			for (const uint64 Encoded : IslandResult->Selection)
			{
				const FGeoSelectionID ID(Encoded);
				if (IslandResult->ElementType == EGeometryElementType::Face)
				{
					const int32 TriangleID = ToBaseTriangle(static_cast<int32>(ID.GeometryID));
					if (TriangleID != INDEX_NONE) { ResultSelection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
				}
				else if (IslandResult->ElementType == EGeometryElementType::Edge)
				{
					const FMeshTriEdgeID TriEdge(ID.GeometryID);
					const int32 TriangleID = ToBaseTriangle(static_cast<int32>(TriEdge.TriangleID));
					if (TriangleID != INDEX_NONE) { ResultSelection.Selection.Add(FGeoSelectionID::MeshEdge(FMeshTriEdgeID(TriangleID, TriEdge.TriEdgeIndex)).Encoded()); }
				}
				else
				{
					const int32 VertexID = ToBaseVertex(static_cast<int32>(ID.GeometryID));
					if (VertexID != INDEX_NONE) { ResultSelection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded()); }
				}
			}
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);

	OutOutcome = FPCGUtilsDynMeshProcessOutcome();
	if (bAllKept)
	{
		// Every island kept its topology and its selection: the selection that came in is still right.
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;
	}
	else if (bResultTyped)
	{
		UPCGDynamicMeshSelectionData* Joined = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Invocation.Context);
		Joined->Initialize(Invocation.MeshData, MoveTemp(ResultSelection));
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Replace;
		OutOutcome.NewSelectionData = Joined;
	}
	else
	{
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
