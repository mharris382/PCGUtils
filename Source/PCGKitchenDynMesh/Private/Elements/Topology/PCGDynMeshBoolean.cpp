// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshRoutedSelectionFactory.h"
#include "PCGUtilsCustomVersion.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Materials/MaterialInterface.h"
#include "MeshBoundaryLoops.h"
#include "Operations/MeshBoolean.h"
#include "Operations/MinimalHoleFiller.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "Spatial/SegmentTree3.h"
#include "Util/CompactMaps.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshBoolean"

namespace
{
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FMeshBoolean;

	FMeshBoolean::EBooleanOp ToBooleanOp(EGeometryScriptBooleanOperation Op)
	{
		switch (Op)
		{
		case EGeometryScriptBooleanOperation::Intersection:        return FMeshBoolean::EBooleanOp::Intersect;
		case EGeometryScriptBooleanOperation::Subtract:            return FMeshBoolean::EBooleanOp::Difference;
		case EGeometryScriptBooleanOperation::TrimInside:          return FMeshBoolean::EBooleanOp::TrimInside;
		case EGeometryScriptBooleanOperation::TrimOutside:         return FMeshBoolean::EBooleanOp::TrimOutside;
		case EGeometryScriptBooleanOperation::NewPolyGroupInside:  return FMeshBoolean::EBooleanOp::NewGroupInside;
		case EGeometryScriptBooleanOperation::NewPolyGroupOutside: return FMeshBoolean::EBooleanOp::NewGroupOutside;
		default:                                                   return FMeshBoolean::EBooleanOp::Union;
		}
	}

	/**
	 * Reproduces UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean (UE 5.8) with per-triangle source
	 * tracking enabled. FMeshBoolean fills TrackPerTriangleSourceMesh for every triangle it produces (0 = MeshA,
	 * 1 = MeshB, including subtraction cavity walls); this then extends that provenance to the hole-fill triangles
	 * the engine helper creates afterward. Both operands are already in the shared coordinate space, so the
	 * transforms are the identity - the OutputTransformSpace branch is kept only for exact parity.
	 *
	 * Returns false only when the result is empty and Options.bAllowEmptyResult is false (the engine helper
	 * leaves the target untouched in that case, and so does the caller).
	 */
	bool ComputeTrackedBoolean(
		const FDynamicMesh3& MeshA,
		const FDynamicMesh3& MeshB,
		FMeshBoolean::EBooleanOp Operation,
		const FGeometryScriptMeshBooleanOptions& Options,
		FDynamicMesh3& OutResult,
		TArray<int8>& OutTriangleSource,
		TSet<int32>* OutNewEdges = nullptr,
		TSet<int32>* OutFillTriangles = nullptr,
		TSet<int32>* OutOpenCutEdges = nullptr)
	{
		using namespace UE::Geometry;

		TArray<int> NewBoundaryEdges;
		{
			FMeshBoolean MeshBoolean(&MeshA, FTransformSRT3d::Identity(), &MeshB, FTransformSRT3d::Identity(),
				&OutResult, Operation);
			MeshBoolean.bPutResultInInputSpace = true;
			MeshBoolean.bSimplifyAlongNewEdges = Options.bSimplifyOutput;
			MeshBoolean.TrackPerTriangleSourceMesh.Emplace();
			MeshBoolean.bTrackAllNewEdges = OutNewEdges != nullptr;
			MeshBoolean.Compute(); // bSuccess is intentionally ignored, matching Geometry Script.
			NewBoundaryEdges = MoveTemp(MeshBoolean.CreatedBoundaryEdges);
			if (OutNewEdges) { *OutNewEdges = MoveTemp(MeshBoolean.AllNewEdges); }
			if (OutOpenCutEdges) { OutOpenCutEdges->Append(NewBoundaryEdges); }
			OutTriangleSource = MoveTemp(MeshBoolean.TrackPerTriangleSourceMesh.GetValue());
		}

		if (!Options.bAllowEmptyResult && OutResult.TriangleCount() == 0)
		{
			return false;
		}

		if (Options.OutputTransformSpace == EGeometryScriptBooleanOutputSpace::TargetTransformSpace ||
			Options.OutputTransformSpace == EGeometryScriptBooleanOutputSpace::ToolTransformSpace)
		{
			MeshTransforms::ApplyTransformInverse(OutResult, FTransformSRT3d::Identity(), true);
		}

		auto GrowSource = [&OutTriangleSource](int32 Num)
		{
			if (OutTriangleSource.Num() < Num) { OutTriangleSource.SetNumZeroed(Num); }
		};
		GrowSource(OutResult.MaxTriangleID());

		if (NewBoundaryEdges.Num() > 0 && Options.bFillHoles)
		{
			FMeshBoundaryLoops OpenBoundary(&OutResult, false);
			TSet<int> ConsiderEdges(NewBoundaryEdges);
			OpenBoundary.EdgeFilterFunc = [&ConsiderEdges](int EID) { return ConsiderEdges.Contains(EID); };
			OpenBoundary.Compute();

			for (FEdgeLoop& Loop : OpenBoundary.Loops)
			{
				// Attribute the fill to whichever operand owns most of the loop's rim. Each edge is still a
				// boundary edge here, so it has exactly one adjacent (already attributed) triangle.
				int32 Votes[2] = { 0, 0 };
				for (const int32 EID : Loop.Edges)
				{
					if (!OutResult.IsEdge(EID)) { continue; }
					const FIndex2i EdgeTris = OutResult.GetEdgeT(EID);
					const int32 TID = (EdgeTris.A != FDynamicMesh3::InvalidID) ? EdgeTris.A : EdgeTris.B;
					if (TID != FDynamicMesh3::InvalidID && OutResult.IsTriangle(TID) && OutTriangleSource.IsValidIndex(TID))
					{
						++Votes[OutTriangleSource[TID] != 0 ? 1 : 0];
					}
				}
				const int8 FillSource = (Votes[1] > Votes[0]) ? 1 : 0; // Tie resolves to InA, deterministically.

				FMinimalHoleFiller Filler(&OutResult, Loop);
				Filler.Fill();

				for (const int32 NewTID : Filler.NewTriangles)
				{
					if (!OutResult.IsTriangle(NewTID)) { continue; }
					GrowSource(NewTID + 1);
					OutTriangleSource[NewTID] = FillSource;
					if (OutFillTriangles) { OutFillTriangles->Add(NewTID); }
				}
			}
			GrowSource(OutResult.MaxTriangleID());
		}

		return true;
	}

	/** Deletes every triangle whose normalized source (0/1) equals RemoveValue. The caller compacts. */
	void RemoveTrianglesBySource(FDynamicMesh3& Mesh, const TArray<int8>& Source, int8 RemoveValue)
	{
		TArray<int32> ToRemove;
		for (const int32 TID : Mesh.TriangleIndicesItr())
		{
			// A valid result triangle always has a source; an unattributed one (should not occur) stays with InA.
			const int8 Normalized = (Source.IsValidIndex(TID) && Source[TID] != 0) ? 1 : 0;
			if (Normalized == RemoveValue) { ToRemove.Add(TID); }
		}
		for (const int32 TID : ToRemove)
		{
			Mesh.RemoveTriangle(TID, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
		}
		// Compaction is performed by the caller, after mapping any result selectors.
	}

	// Membership is stored in each consumer domain: converting rim vertices inclusively to edges would
	// also select diagonals across the cavity. Keep the Boolean's actual edges instead.
	class FBooleanResultSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FBooleanResultSelectionOperation(const UPCGDynMeshBooleanSelectionFactoryData* InSelector) : Selector(InSelector) {}
		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& Evaluation) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(Evaluation) || !Selector || !Selector->ReferenceMesh) { return false; }
			const FDynamicMesh3* Reference = Selector->ReferenceMesh->GetDynamicMesh()->GetMeshPtr();
			FDynamicMesh3::FSameAsOptions Options;
			Options.bCheckEdgeIDs = true;
			bMatches = PCGUtilsDynMeshSelectionRouting::GetMatchDistance(Evaluation.MeshData, Selector->RouteMesh ? Selector->RouteMesh.Get() : Selector->ReferenceMesh.Get()) != INDEX_NONE &&
				(Reference == &Evaluation.Mesh || Reference->IsSameAs(Evaluation.Mesh, Options));
			return true; // Another result mesh is an empty match, never an application of stale element IDs.
		}
		virtual bool TestElement(int32 ID) const override
		{
			if (!bMatches) { return false; }
			switch (SelectionContext->Domain.ElementType)
			{
			case UE::Geometry::EGeometryElementType::Vertex: return Selector->VertexIDs.Contains(ID);
			case UE::Geometry::EGeometryElementType::Edge: return Selector->EdgeIDs.Contains(ID);
			default: return Selector->TriangleIDs.Contains(ID);
			}
		}
	private:
		const UPCGDynMeshBooleanSelectionFactoryData* Selector;
		bool bMatches = false;
	};

	struct FBooleanResultRegions
	{
		TSet<int32> RimEdges;
		TSet<int32> EffectedTriangles;
	};

	/**
	 * The intersection rim of a Boolean result: the edges where the two operands meet. FMeshBoolean's AllNewEdges
	 * cannot be used for this. It lists every edge the Boolean created, which includes the edges it only inserted to
	 * re-triangulate each cut face (from a new rim vertex back to the face's old corners). Those lie flat inside an
	 * unchanged surface and mean nothing to whoever processes the result.
	 *
	 * An edge is on the rim when the faces either side of it come from different places (InA, InB, or a hole fill),
	 * or when it is a cut boundary the Boolean left open (not welded, not filled).
	 */
	void BooleanFindRim(const FDynamicMesh3& Result, const TArray<int8>& TriangleSource, const TSet<int32>& FillTriangles,
		const TSet<int32>& OpenCutEdges, bool bSingleMesh, TSet<int32>& OutRim)
	{
		auto Origin = [&](int32 TID)
		{
			if (FillTriangles.Contains(TID)) { return 2; }
			return (!bSingleMesh && TriangleSource.IsValidIndex(TID) && TriangleSource[TID] != 0) ? 1 : 0;
		};
		for (const int32 EID : Result.EdgeIndicesItr())
		{
			const UE::Geometry::FIndex2i T = Result.GetEdgeT(EID);
			if (T.B == FDynamicMesh3::InvalidID)
			{
				if (OpenCutEdges.Contains(EID)) { OutRim.Add(EID); }
			}
			else if (Origin(T.A) != Origin(T.B))
			{
				OutRim.Add(EID);
			}
		}
	}

	bool BooleanSourceTriangleUnchanged(const FDynamicMesh3& Before, const FDynamicMesh3& After, int32 TID)
	{
		if (!Before.IsTriangle(TID) || Before.GetTriangle(TID) != After.GetTriangle(TID)) { return false; }
		const UE::Geometry::FIndex3i Tri = After.GetTriangle(TID);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			if (!Before.GetVertex(Tri[Corner]).Equals(After.GetVertex(Tri[Corner]), 1.e-7)) { return false; }
		}
		return true;
	}

	// Retain surviving parts of earlier rims, including edges split by a later cutter. An indexed segment
	// query keeps this O(E log R), rather than comparing every output edge with every previous rim edge.
	void BooleanCarryRim(const UPCGDynMeshBooleanSelectionFactoryData& Previous, const FDynamicMesh3& Result, TSet<int32>& Rim)
	{
		using namespace UE::Geometry;
		if (Previous.RimEdgeIDs.IsEmpty()) { return; }
		const FDynamicMesh3& Before = *Previous.ReferenceMesh->GetDynamicMesh()->GetMeshPtr();
		FSegmentTree3 Tree;
		Tree.Build(Previous.RimEdgeIDs, [&Before](int32 EID)
		{
			const FIndex2i EV = Before.GetEdgeV(EID);
			return FSegment3d(Before.GetVertex(EV.A), Before.GetVertex(EV.B));
		}, Previous.RimEdgeIDs.Num());
		IMeshSpatial::FQueryOptions Query;
		Query.MaxDistance = 1.e-5;
		auto OnRim = [&Tree, &Query](const FVector3d& P)
		{
			FSegmentTree3::FSegment Nearest;
			return Tree.FindNearestSegment(P, Nearest, Query);
		};
		for (int32 EID : Result.EdgeIndicesItr())
		{
			const FIndex2i EV = Result.GetEdgeV(EID);
			const FVector3d A = Result.GetVertex(EV.A), B = Result.GetVertex(EV.B);
			if (OnRim(A) && OnRim(B) && OnRim((A + B) * 0.5)) { Rim.Add(EID); }
		}
	}

	void BooleanEmitSelectors(const UPCGDynamicMeshData* Reference, const FBooleanResultRegions& Regions,
		bool bOverlap, bool bEffected, bool bIncludeAdjacentVertices, FName OverlapTag, FName EffectedTag, FPCGContext* Context,
		FPCGUtilsDynMeshProcessOutcome& Outcome, const UPCGDynamicMeshData* RouteMesh = nullptr)
	{
		using namespace UE::Geometry;
		const FDynamicMesh3& Mesh = *Reference->GetDynamicMesh()->GetMeshPtr();
		for (bool bRim : { true, false })
		{
			if (bRim ? !bOverlap : !bEffected) { continue; }
			auto* Selector = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshBooleanSelectionFactoryData>(Context);
			Selector->ReferenceMesh = Reference;
			Selector->RouteMesh = RouteMesh ? RouteMesh : Reference;
			Selector->bOverlapping = bRim;
			for (int32 EID : Regions.RimEdges) { if (Mesh.IsEdge(EID)) { Selector->RimEdgeIDs.Add(EID); } }
			if (bRim)
			{
				for (int32 EID : Regions.RimEdges)
				{
					if (!Mesh.IsEdge(EID)) { continue; }
					Selector->EdgeIDs.Add(EID);
					const FIndex2i V = Mesh.GetEdgeV(EID), T = Mesh.GetEdgeT(EID);
					Selector->VertexIDs.Add(V.A); Selector->VertexIDs.Add(V.B);
					if (Mesh.IsTriangle(T.A)) { Selector->TriangleIDs.Add(T.A); }
					if (Mesh.IsTriangle(T.B)) { Selector->TriangleIDs.Add(T.B); }
				}
				if (bIncludeAdjacentVertices)
				{
					// Triangle -> vertex conversion includes these corners. Make that broader vertex region
					// explicit and optional, without expanding the edge selection used by bevel operations.
					for (int32 TID : Selector->TriangleIDs)
					{
						const FIndex3i V = Mesh.GetTriangle(TID);
						for (int32 Corner = 0; Corner < 3; ++Corner) { Selector->VertexIDs.Add(V[Corner]); }
					}
				}
			}
			else
			{
				for (int32 TID : Regions.EffectedTriangles)
				{
					if (!Mesh.IsTriangle(TID)) { continue; }
					Selector->TriangleIDs.Add(TID);
					const FIndex3i V = Mesh.GetTriangle(TID), E = Mesh.GetTriEdges(TID);
					for (int32 C = 0; C < 3; ++C) { Selector->VertexIDs.Add(V[C]); Selector->EdgeIDs.Add(E[C]); }
				}
				// The affected region always includes the rim, even when only edge/vertex topology changed.
				for (int32 EID : Regions.RimEdges)
				{
					if (!Mesh.IsEdge(EID)) { continue; }
					const FIndex2i V = Mesh.GetEdgeV(EID);
					Selector->EdgeIDs.Add(EID); Selector->VertexIDs.Add(V.A); Selector->VertexIDs.Add(V.B);
				}
			}
			FPCGUtilsDynMeshAuxiliaryDataOutput& Output = Outcome.AuxiliaryDataOutputs.Emplace_GetRef();
			Output.Pin = PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
			Output.Data = Selector;
			const FName Tag = bRim ? OverlapTag : EffectedTag;
			if (!Tag.IsNone()) { Output.Tags.Add(Tag.ToString()); }
		}
	}

	void BooleanCompactRegions(FDynamicMesh3& Mesh, FBooleanResultRegions& Regions)
	{
		using namespace UE::Geometry;
		TArray<FIndex2i> RimVertices;
		for (int32 EID : Regions.RimEdges) { if (Mesh.IsEdge(EID)) { RimVertices.Add(Mesh.GetEdgeV(EID)); } }
		TSet<int32> SurvivingTriangles;
		for (int32 TID : Regions.EffectedTriangles) { if (Mesh.IsTriangle(TID)) { SurvivingTriangles.Add(TID); } }
		FCompactMaps Maps;
		Mesh.CompactInPlace(&Maps);
		TSet<int32> Triangles;
		for (int32 TID : SurvivingTriangles)
		{
			if (TID < Maps.NumTriangleMappings())
			{
				const int32 NewTID = Maps.GetTriangleMapping(TID);
				if (Mesh.IsTriangle(NewTID)) { Triangles.Add(NewTID); }
			}
		}
		Regions.EffectedTriangles = MoveTemp(Triangles);
		Regions.RimEdges.Reset();
		for (const FIndex2i& V : RimVertices)
		{
			const int32 A = Maps.GetVertexMapping(V.A), B = Maps.GetVertexMapping(V.B);
			if (Mesh.IsVertex(A) && Mesh.IsVertex(B))
			{
				const int32 EID = Mesh.FindEdge(A, B);
				if (Mesh.IsEdge(EID)) { Regions.RimEdges.Add(EID); }
			}
		}
	}

	/**
	 * Writes one Boolean application's regions to the node's layer on the result (see PCGUtilsDynMeshBooleanLayerValues).
	 * A fold's later application keeps what earlier ones wrote on the faces that survived from InA, so the final layer
	 * holds every operand's regions, as the snapshot Selectors combined them.
	 */
	void BooleanStampLayer(FDynamicMesh3& Result, const FDynamicMesh3& MeshA, const TArray<int8>& TriangleSource,
		const TSet<int32>& FillTriangles, const TSet<int32>& OpenCutEdges, bool bSingleMesh, bool bNewGroups,
		bool bIncludeSplitFaces, bool bContinuesFold, FName LayerName)
	{
		using namespace UE::Geometry;
		if (LayerName.IsNone()) { return; }
		FDynamicMeshPolygroupAttribute* Layer = PCGUtilsDynMeshRegionLayers::FindOrAddLayer(Result, LayerName);
		for (const int32 TID : Result.TriangleIndicesItr())
		{
			const int32 Earlier = bContinuesFold ? Layer->GetValue(TID) : 0;
			int32 Value = 0;
			if (FillTriangles.Contains(TID)) { Value = PCGUtilsDynMeshBooleanLayerValues::HoleFill; }
			else if (!bSingleMesh && TriangleSource.IsValidIndex(TID) && TriangleSource[TID] == 1) { Value = PCGUtilsDynMeshBooleanLayerValues::Operand; }
			else if (bNewGroups && Result.HasTriangleGroups() && Result.GetTriangleGroup(TID) >= MeshA.MaxGroupID()) { Value = PCGUtilsDynMeshBooleanLayerValues::NewGroup; }
			else if (Earlier != 0) { Value = Earlier; }
			else if (bIncludeSplitFaces && !BooleanSourceTriangleUnchanged(MeshA, Result, TID)) { Value = PCGUtilsDynMeshBooleanLayerValues::SplitFace; }
			Layer->SetValue(TID, Value);
		}
		for (const int32 EID : OpenCutEdges)
		{
			if (!Result.IsEdge(EID)) { continue; }
			const FIndex2i T = Result.GetEdgeT(EID);
			if (T.B == FDynamicMesh3::InvalidID && Result.IsTriangle(T.A) && Layer->GetValue(T.A) == 0)
			{
				Layer->SetValue(T.A, PCGUtilsDynMeshBooleanLayerValues::OpenCutFace);
			}
		}
	}

	class FDynMeshBooleanOperation final : public FPCGUtilsDynMeshProcessOperation
	{
	public:
		EGeometryScriptBooleanOperation BooleanOperation = EGeometryScriptBooleanOperation::Intersection;
		FGeometryScriptMeshBooleanOptions BooleanOptions;
		FGeometryScriptMeshSelfUnionOptions SelfUnionOptions;
		bool bAssignOperandPolygroup = false;
		bool bSelfUnionOperand = false;
		bool bSeparateContributions = false;
		int32 OperandPolygroup = 0;
		FName ContributionPinB;
		bool bOutputSelectors = false;
		/** Any named Selection Output is enabled: the layer is written whatever the legacy combined pin does. */
		bool bNamedOutputs = false;
		/** Write value 5 (split faces): Include Split Faces or the Split Faces output. */
		bool bStampSplitFaces = false;
		/** Snapshot (legacy) Selectors on concrete inputs; Builders always write the layer. */
		bool bLegacySnapshot = false;
		FName LayerName;
		bool bOverlap = true;
		bool bEffected = true;
		bool bIncludeAdjacentVertices = false;
		bool bIncludeSplitFaces = false;
		FName OverlapTag;
		FName EffectedTag;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			UDynamicMesh* Target = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
			if (!Target) { return false; }
			if (!Invocation.OperandMeshData) { return true; } // Missing operand: primary passes through unchanged.
			const UDynamicMesh* SourceOperand = Invocation.OperandMeshData->GetDynamicMesh();
			if (!SourceOperand) { return false; }

			const bool bGroupOperand = !bSeparateContributions && bAssignOperandPolygroup &&
				(BooleanOperation == EGeometryScriptBooleanOperation::Union || BooleanOperation == EGeometryScriptBooleanOperation::Subtract);
			const int GroupOperand = OperandPolygroup;

			// The Geometry Script boolean API only reads its tool, despite taking a non-const pointer.
			UDynamicMesh* Operand = const_cast<UDynamicMesh*>(SourceOperand);
			if (bGroupOperand || bSelfUnionOperand)
			{
				Operand = PCGUtilsAsyncObjects::NewObject<UDynamicMesh>(Invocation.Context);
				Operand->SetMesh(UE::Geometry::FDynamicMesh3(*SourceOperand->GetMeshPtr()));
				if (bSelfUnionOperand)
				{
					UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshSelfUnion(Operand, SelfUnionOptions);
				}
				if (bGroupOperand)
				{
					// Group after self-union so any repair faces also belong to this operand. The engine boolean
					// remaps the tool's group to a fresh target group, retaining the primary's existing groups.
					Operand->EditMesh([GroupOperand](UE::Geometry::FDynamicMesh3& Mesh)
					{
						if (!Mesh.HasTriangleGroups()) { Mesh.EnableTriangleGroups(GroupOperand); }
						for (int32 TriangleID : Mesh.TriangleIndicesItr()) { Mesh.SetTriangleGroup(TriangleID, GroupOperand); }
					});
					Target->EditMesh([GroupOperand](UE::Geometry::FDynamicMesh3& Mesh)
					{
						if (!Mesh.HasTriangleGroups()) { Mesh.EnableTriangleGroups(GroupOperand); }
					});
				}
			}

			OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Clear;

			// A Builder decorator ignores companion data, so in a Builder chain the regions always go on the mesh.
			const bool bSnapshot = bOutputSelectors && bLegacySnapshot && !Invocation.bDeferred;
			const bool bStamp = (bOutputSelectors && !bSnapshot) || bNamedOutputs;
			const bool bTrack = bOutputSelectors || bNamedOutputs;

			const bool bSingleMesh = FMeshBoolean::OperatesOnSingleMesh(ToBooleanOp(BooleanOperation));

			// Normal mode, or a single-mesh operation whose result is entirely InA-derived: run the vanilla
			// Geometry Script boolean straight into the working mesh. In separated mode the executor routes that
			// working mesh onto "Out A" and nothing is emitted on "Out B".
			if ((!bSeparateContributions || bSingleMesh) && !bTrack)
			{
				UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Target, FTransform::Identity,
					Operand, FTransform::Identity, BooleanOperation, BooleanOptions);
				return true;
			}

			// One tracked Boolean for result selectors and/or contribution partitions.
			const UE::Geometry::FDynamicMesh3* MeshAPtr = Target->GetMeshPtr();
			const UE::Geometry::FDynamicMesh3* MeshBPtr = Operand->GetMeshPtr();
			if (!MeshAPtr || !MeshBPtr) { return false; }

			UE::Geometry::FDynamicMesh3 ResultMesh;
			TArray<int8> TriangleSource;
			FBooleanResultRegions Regions;
			TSet<int32> FillTriangles;
			TSet<int32> OpenCutEdges;
			if (!ComputeTrackedBoolean(*MeshAPtr, *MeshBPtr, ToBooleanOp(BooleanOperation),
				BooleanOptions, ResultMesh, TriangleSource, /*OutNewEdges=*/nullptr,
				bTrack ? &FillTriangles : nullptr, bTrack ? &OpenCutEdges : nullptr))
			{
				// Engine parity: an empty result with Allow Empty Result disabled leaves the primary untouched.
				PCGLog::LogWarningOnGraph(LOCTEXT("EmptyResult",
					"DynMesh Boolean produced an empty result and Allow Empty Result is disabled; the primary mesh passes through unchanged."),
					Invocation.Context);
				if (bSnapshot)
				{
					// Rejected empty result is a no-op; retain regions from earlier sequential applications.
					if (Invocation.PreviousOperandOutcome) { OutOutcome.AuxiliaryDataOutputs = Invocation.PreviousOperandOutcome->AuxiliaryDataOutputs; }
					if (OutOutcome.AuxiliaryDataOutputs.IsEmpty()) { BooleanEmitSelectors(Invocation.MeshData, {}, bOverlap, bEffected, bIncludeAdjacentVertices, OverlapTag, EffectedTag, Invocation.Context, OutOutcome); }
				}
				else if (bStamp && !Invocation.bContinuesFold && !LayerName.IsNone())
				{
					// Nothing changed, so nothing is selected; a fold's later operand keeps the earlier regions instead.
					Target->EditMesh([this](UE::Geometry::FDynamicMesh3& Mesh)
					{
						UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = PCGUtilsDynMeshRegionLayers::FindOrAddLayer(Mesh, LayerName);
						for (const int32 TID : Mesh.TriangleIndicesItr()) { Layer->SetValue(TID, 0); }
					});
				}
				return true;
			}

			if (bOutputSelectors)
			{
				const bool bNewGroups = BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupInside ||
					BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupOutside;
				BooleanFindRim(ResultMesh, TriangleSource, FillTriangles, OpenCutEdges, bSingleMesh, Regions.RimEdges);
				// NewGroup operations cut the mesh without removing or adding faces. Their rim is the interface
				// of the new groups and the retained groups; pre-existing group boundaries are never selected.
				if (bNewGroups)
				{
					for (int32 EID : ResultMesh.EdgeIndicesItr())
					{
						const auto T = ResultMesh.GetEdgeT(EID);
						if (ResultMesh.IsTriangle(T.A) && ResultMesh.IsTriangle(T.B) &&
							(ResultMesh.GetTriangleGroup(T.A) >= MeshAPtr->MaxGroupID()) !=
							(ResultMesh.GetTriangleGroup(T.B) >= MeshAPtr->MaxGroupID())) { Regions.RimEdges.Add(EID); }
					}
				}
				TSet<int32> PreviousTriangles;
				if (bSnapshot && Invocation.PreviousOperandOutcome)
				{
					for (const auto& Aux : Invocation.PreviousOperandOutcome->AuxiliaryDataOutputs)
					{
						const auto* Previous = Cast<UPCGDynMeshBooleanSelectionFactoryData>(Aux.Data);
						if (!Previous || !Previous->ReferenceMesh) { continue; }
						FDynamicMesh3::FSameAsOptions SameOptions;
						SameOptions.bCheckEdgeIDs = true;
						if (!Previous->ReferenceMesh->GetDynamicMesh()->GetMeshPtr()->IsSameAs(*MeshAPtr, SameOptions)) { continue; }
						if (Previous->bOverlapping || !bOverlap) { BooleanCarryRim(*Previous, ResultMesh, Regions.RimEdges); }
						if (!Previous->bOverlapping) { PreviousTriangles.Append(Previous->TriangleIDs); }
					}
				}
				for (int32 TID : ResultMesh.TriangleIndicesItr())
				{
					if ((!bSingleMesh && TriangleSource.IsValidIndex(TID) && TriangleSource[TID] == 1) ||
						FillTriangles.Contains(TID) || PreviousTriangles.Contains(TID) ||
						(bIncludeSplitFaces && !BooleanSourceTriangleUnchanged(*MeshAPtr, ResultMesh, TID)) ||
						(bNewGroups && ResultMesh.GetTriangleGroup(TID) >= MeshAPtr->MaxGroupID()))
					{ Regions.EffectedTriangles.Add(TID); }
				}
			}

			if (bStamp)
			{
				const bool bNewGroups = BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupInside ||
					BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupOutside;
				BooleanStampLayer(ResultMesh, *MeshAPtr, TriangleSource, FillTriangles, OpenCutEdges, bSingleMesh, bNewGroups,
					bStampSplitFaces, Invocation.bContinuesFold, LayerName);
			}

			if (!bSeparateContributions || bSingleMesh)
			{
				Target->SetMesh(MoveTemp(ResultMesh));
				if (!bSnapshot) { return true; }
				const auto* Reference = Invocation.bLastOperand ? Invocation.MeshData : CastChecked<UPCGDynamicMeshData>(Invocation.MeshData->DuplicateData(Invocation.Context));
				BooleanEmitSelectors(Reference, Regions, bOverlap, bEffected, bIncludeAdjacentVertices, OverlapTag, EffectedTag, Invocation.Context, OutOutcome, Invocation.MeshData);
				return true;
			}

			UE::Geometry::FDynamicMesh3 MeshA(ResultMesh);
			RemoveTrianglesBySource(MeshA, TriangleSource, /*RemoveValue=*/1);
			UE::Geometry::FDynamicMesh3 MeshB(ResultMesh);
			RemoveTrianglesBySource(MeshB, TriangleSource, /*RemoveValue=*/0);

			FBooleanResultRegions RegionsA = Regions, RegionsB = Regions;
			BooleanCompactRegions(MeshA, RegionsA);
			BooleanCompactRegions(MeshB, RegionsB);
			Target->SetMesh(MoveTemp(MeshA));
			if (bSnapshot)
			{
				const auto* Reference = Invocation.bLastOperand ? Invocation.MeshData : CastChecked<UPCGDynamicMeshData>(Invocation.MeshData->DuplicateData(Invocation.Context));
				BooleanEmitSelectors(Reference, RegionsA, bOverlap, bEffected, bIncludeAdjacentVertices, OverlapTag, EffectedTag, Invocation.Context, OutOutcome, Invocation.MeshData);
			}

			if (MeshB.TriangleCount() > 0)
			{
				TArray<UMaterialInterface*> Materials;
				Materials.Reserve(Invocation.MeshData->GetMaterials().Num());
				for (const TObjectPtr<UMaterialInterface>& Material : Invocation.MeshData->GetMaterials())
				{
					Materials.Add(Material);
				}
				// Out B is what is left of InB: it keeps InB's metadata (every domain, @Data included) and target actor.
				UPCGDynamicMeshData* BData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Invocation.Context);
				BData->InitializeFromData(Invocation.OperandMeshData);
				BData->Initialize(MoveTemp(MeshB), Materials);
				OutOutcome.AuxiliaryMeshOutputs.Add({ ContributionPinB, BData });
				if (bSnapshot) { BooleanEmitSelectors(BData, RegionsB, bOverlap, bEffected, bIncludeAdjacentVertices, OverlapTag, EffectedTag, Invocation.Context, OutOutcome); }
			}
			return true;
		}
	};
}

#if WITH_EDITOR
FText UPCGDynMeshBooleanSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Boolean");
}

FText UPCGDynMeshBooleanSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Boolean operation on whole DynMeshes or deferred Builders. One result per InA mesh: each InA is combined with every InB in input order (Subtract: A - B1 - B2; Intersection: what is inside A and every B), except Union with several InA, where Union Matching adds each InB to one InA (First Overlapping by bounds, or By Index). With Builders, InB is first fitted to InA's bounds by its own fitting settings. InA passes through unchanged when no InB applies to it. Partial input selections are unsupported. Output Selectors adds one pin carrying tagged selectors for downstream beveling, painting, and Selection Logic: Overlapping is the intersection rim itself, Effected is the geometry the operation added (operand faces, cavity walls, hole fills) plus the rim. Edges and vertices the Boolean only inserted to re-triangulate cut faces are in neither unless Include Split Faces is on. The selectors read a PolyGroup layer the Boolean writes on its result, so they work in Builder chains and after a Transform; Remesh loses it. Union and Subtract can place operand faces in a fresh PolyGroup. Separate Operand Contributions splits the result into Out A and Out B by triangle provenance and also requires concrete meshes. Both meshes must already share the same coordinate space.");
}
#endif

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshBooleanSettings::CreateProcessOperation(FPCGContext*) const
{
	TSharedPtr<FDynMeshBooleanOperation> Operation = MakeShared<FDynMeshBooleanOperation>();
	Operation->bOutputSelectors = bOutputSelectors;
	Operation->bLegacySnapshot = bLegacySnapshotSelectors;
	Operation->LayerName = GetSelectionLayerName();
	Operation->bOverlap = bOverlappingSelector;
	Operation->bIncludeAdjacentVertices = bIncludeAdjacentVertices;
	Operation->bEffected = bEffectedSelector && IsEffectedSelectorRelevant();
	Operation->bIncludeSplitFaces = bIncludeSplitFaces;
	Operation->bNamedOutputs = HasEnabledSelectorOutputs();
	Operation->bStampSplitFaces = bIncludeSplitFaces || (SplitFacesOutput.bEnabled && Operation->bNamedOutputs);
	Operation->OverlapTag = OverlappingSelectorTag;
	Operation->EffectedTag = EffectedSelectorTag;
	Operation->BooleanOperation = BooleanOperation;
	Operation->BooleanOptions = BooleanOperationOptions;
	Operation->SelfUnionOptions = OperandSelfUnionOptions;
	Operation->bAssignOperandPolygroup = bAssignOperandPolygroup;
	Operation->bSelfUnionOperand = bSelfUnionOperand;
	Operation->bSeparateContributions = bSeparateOperandContributions;
	Operation->OperandPolygroup = OperandPolygroup;
	Operation->ContributionPinB = PCGDynMeshBooleanConstants::OutputContributionPinB;
	return Operation;
}

TArray<FPCGPinProperties> UPCGDynMeshBooleanSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (bSeparateOperandContributions)
	{
		Pins.Emplace(PCGDynMeshBooleanConstants::OutputContributionPinA, FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh), true, true,
			LOCTEXT("OutAPin", "The part of the boolean result originating from InA. For Subtract, the surviving InA shell. Carries InA's material slots."));
		Pins.Emplace(PCGDynMeshBooleanConstants::OutputContributionPinB, FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh), true, true,
			LOCTEXT("OutBPin", "The part of the boolean result originating from InB, including generated cut and cavity surfaces. Empty for single-mesh operations (Trim*, New PolyGroup*) and when InB supplies no data."));
	}
	else { Pins = Super::OutputPinProperties(); }
	if (bOutputSelectors)
	{
		// Legacy combined pin: layer-backed Selectors are the bound (gold) type; snapshot ones keep the plain type.
		Pins.Emplace(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin,
			bLegacySnapshotSelectors ? FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId() : FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(),
			true, true,
			LOCTEXT("SelectorPin", "Legacy: one tagged selector per region category for all Boolean results. Filter by category tag before connecting to a Selector input. Untick Combined Selector Pin (Legacy) to use the named outputs instead."));
	}
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGDataTypeIdentifier UPCGDynMeshBooleanSettings::GetCurrentPinTypesID(const UPCGPin* Pin) const
{
	if (Pin && Pin->IsOutputPin() && Pin->Properties.Label == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin)
	{ return Pin->Properties.AllowedTypes; }
	return Super::GetCurrentPinTypesID(Pin);
}

FName UPCGDynMeshBooleanSettings::GetSelectionLayerName() const
{
	if (!SelectionLayerName.IsNone()) { return SelectionLayerName; }
	// Property overrides duplicate settings into the transient package. Always derive identity from the authoring node.
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	return FName(*(TEXT("PCGUtils.Boolean.") + Source->GetPathName()));
}

void UPCGDynMeshBooleanSettings::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar); // Registers FPCGUtilsCustomVersion on the archive.
	// Only real loads of saved data: duplication (override copies) and undo carry the current value.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BooleanOperandMatching)
	{
		bLegacyPairing = true;
	}
}

namespace
{
	/** Inclusive box overlap: boxes that only touch overlap. An empty box (empty mesh) overlaps nothing. */
	bool BooleanBoundsOverlap(const UE::Geometry::FAxisAlignedBox3d& A, const UE::Geometry::FAxisAlignedBox3d& B)
	{
		if (A.IsEmpty() || B.IsEmpty()) { return false; }
		return A.Min.X <= B.Max.X && B.Min.X <= A.Max.X &&
			A.Min.Y <= B.Max.Y && B.Min.Y <= A.Max.Y &&
			A.Min.Z <= B.Max.Z && B.Min.Z <= A.Max.Z;
	}

	UE::Geometry::FAxisAlignedBox3d BooleanMeshBounds(const FPCGTaggedData& Data)
	{
		const auto* MeshData = Cast<UPCGDynamicMeshData>(Data.Data);
		const UDynamicMesh* DynMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const FDynamicMesh3* Mesh = DynMesh ? DynMesh->GetMeshPtr() : nullptr;
		return Mesh ? Mesh->GetBounds() : UE::Geometry::FAxisAlignedBox3d::Empty();
	}
}

bool UPCGDynMeshBooleanSettings::PlanOperandApplications(FPCGContext* Context, const TArray<FPCGTaggedData>& Inputs,
	const TArray<FPCGTaggedData>& Operands, TArray<FPCGUtilsDynMeshOperandApplication>& OutPlan) const
{
	const int32 NumA = Inputs.Num();
	const int32 NumB = Operands.Num();
	const bool bUnion = BooleanOperation == EGeometryScriptBooleanOperation::Union;
	if (bLegacyPairing)
	{
		// Nodes saved before the matching rules keep Mode's pairing where it made something other than a duplicate:
		// Sequentially, Every B (one result per pair), and Each A With Each B on equal counts of two or more (by index).
		// 1:1 is the same either way. Each A With Each B on 1:N emitted InA once per InB, and on N:1 Union added the one
		// InB to every InA: those take the current rules, as does a count mismatch, which was an error.
		const bool bPairwise = Mode == EPCGBooleanOperationMode::EachAWithEachB;
		const bool bPairwiseKept = bPairwise && NumA == NumB && NumA > 1;
		const bool bPairwiseNonUnionBroadcast = bPairwise && !bUnion && NumB == 1;
		if (!bPairwise || bPairwiseKept || bPairwiseNonUnionBroadcast)
		{
			return PlanByPairingMode(Mode, Context, NumA, NumB, OutPlan);
		}
	}

	OutPlan.Reset();
	OutPlan.SetNum(NumA);
	for (int32 A = 0; A < NumA; ++A) { OutPlan[A].InputIndex = A; }

	// Every operation except Union, and a Union into one InA: each InA folds every InB in input order.
	if (!bUnion || NumA == 1)
	{
		// Where nothing of InA can be inside a disjoint InB, that InB cannot change InA: Subtract removes nothing, Trim
		// Inside trims nothing, New PolyGroup Inside groups nothing. Skip those InB exactly: FMeshBoolean re-triangulates
		// InA even for a disjoint cutter, so running it would change the mesh where the result must equal InA. Not for
		// Intersection, Trim Outside or New PolyGroup Outside, where a disjoint InB empties or regroups all of InA.
		// Only realised meshes on both sides are skipped: a Builder has no bounds before it is realised.
		const bool bSkipDisjoint =
			BooleanOperation == EGeometryScriptBooleanOperation::Subtract || BooleanOperation == EGeometryScriptBooleanOperation::TrimInside ||
			BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupInside;
		auto IsMesh = [](const FPCGTaggedData& Data) { return Cast<UPCGDynamicMeshData>(Data.Data) != nullptr; };
		TArray<UE::Geometry::FAxisAlignedBox3d> BoundsB;
		if (bSkipDisjoint)
		{
			BoundsB.Reserve(NumB);
			for (const FPCGTaggedData& Operand : Operands) { BoundsB.Add(BooleanMeshBounds(Operand)); }
		}
		for (FPCGUtilsDynMeshOperandApplication& Application : OutPlan)
		{
			const FPCGTaggedData& Input = Inputs[Application.InputIndex];
			const bool bInputHasBounds = bSkipDisjoint && IsMesh(Input);
			const UE::Geometry::FAxisAlignedBox3d BoundsA = bInputHasBounds ? BooleanMeshBounds(Input) : UE::Geometry::FAxisAlignedBox3d::Empty();
			for (int32 B = 0; B < NumB; ++B)
			{
				const bool bDisjoint = bInputHasBounds && IsMesh(Operands[B]) && !BoundsA.IsEmpty() && !BoundsB[B].IsEmpty() &&
					!BooleanBoundsOverlap(BoundsA, BoundsB[B]);
				if (!bDisjoint) { Application.OperandIndices.Add(B); }
			}
		}
		return true;
	}

	if (UnionMatching == EPCGDynMeshBooleanUnionMatching::ByIndex)
	{
		if (NumA != NumB)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ByIndexCountMismatch",
				"Union Matching By Index pairs InA[i] with InB[i], so InA and InB must hold the same number of meshes: InA has {0}, InB has {1}."),
				FText::AsNumber(NumA), FText::AsNumber(NumB)), Context);
			OutPlan.Reset();
			return false;
		}
		for (int32 A = 0; A < NumA; ++A) { OutPlan[A].OperandIndices.Add(A); }
		return true;
	}

	// First Overlapping.
	if (Cast<UPCGUtilsDynMeshBuilderFactoryData>(Inputs[0].Data))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("FirstOverlappingBuilders",
			"Union Matching First Overlapping compares mesh bounds, which Builders do not have before they are realised, and InA holds {0} Builders. Use Union Matching By Index, give InA a single Builder, or realise the Builders first."),
			FText::AsNumber(NumA)), Context);
		OutPlan.Reset();
		return false;
	}
	TArray<UE::Geometry::FAxisAlignedBox3d> BoundsA;
	BoundsA.Reserve(NumA);
	for (const FPCGTaggedData& Input : Inputs) { BoundsA.Add(BooleanMeshBounds(Input)); }
	TArray<int32> Unused;
	for (int32 B = 0; B < NumB; ++B)
	{
		const UE::Geometry::FAxisAlignedBox3d BoundsB = BooleanMeshBounds(Operands[B]);
		bool bUsed = false;
		for (int32 A = 0; A < NumA; ++A)
		{
			if (!BooleanBoundsOverlap(BoundsA[A], BoundsB)) { continue; }
			OutPlan[A].OperandIndices.Add(B);
			bUsed = true;
			if (!bUnionIntoEveryOverlappingInput) { break; }
		}
		if (!bUsed) { Unused.Add(B); }
	}
	if (!Unused.IsEmpty())
	{
		TArray<FString> Indices;
		for (int32 B : Unused) { Indices.Add(FString::FromInt(B)); }
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("UnionUnusedOperands",
			"Union Matching First Overlapping: {0} of {1} InB meshes overlap no InA mesh's bounds and were not unioned into any result (InB indices: {2})."),
			FText::AsNumber(Unused.Num()), FText::AsNumber(NumB), FText::FromString(FString::Join(Indices, TEXT(", ")))), Context);
	}
	return true;
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGDynMeshBooleanSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	if (!bLegacyPairing)
	{
		Params.RemoveAll([](const FPCGSettingsOverridableParam& Param)
		{
			return Param.PropertiesNames.Contains(GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshOperandProcessBaseSettings, Mode));
		});
	}
	return Params;
}

EPCGChangeType UPCGDynMeshBooleanSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshBooleanSettings, bLegacyPairing))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

void UPCGDynMeshBooleanSettings::PostLoad()
{
	Super::PostLoad();
	// Saved with Output Selectors on before the layer-backed Selectors: keep the snapshot Selectors on realised meshes.
	if (!HasAnyFlags(RF_ClassDefaultObject) && bOutputSelectors &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::RegionLayerSelectionOutputs)
	{
		bLegacySnapshotSelectors = true;
	}
}

void UPCGDynMeshBooleanSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	Super::AddProcessOperationToCrc(Ar);
	if (bOutputSelectors && !HasEnabledSelectorOutputs())
	{
		// The automatic name comes from the node's path, which Serialize does not see: two nodes write different layers.
		FName LayerName = GetSelectionLayerName();
		Ar << LayerName;
	}
}

void UPCGDynMeshBooleanSettings::EmitAdditionalOutputs(FPCGContext* Context) const
{
	// The operand base's by-reference passthrough skips the operation. Still emit empty selectors so a
	// downstream Selector input cannot become disconnected in effect and accidentally process the whole mesh.
	if (!bOutputSelectors) { return; }
	const bool bEffected = bEffectedSelector && IsEffectedSelectorRelevant();
	if (!bLegacySnapshotSelectors)
	{
		// One layer-backed Selector per category for every result, DynMesh or Builder, passthrough included (a mesh the
		// Boolean did not run on has no layer, so the Selector selects nothing there).
		PCGUtilsDynMeshRegionLayers::EmitSelectors(Context, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin,
			GetSelectionLayerName(), /*bOnlyBuilderTargets=*/false, {
				{ bOverlappingSelector, EPCGUtilsDynMeshRegionLayerCategory::BooleanRim, OverlappingSelectorTag, bIncludeAdjacentVertices, true, MakeOverlappingRule() },
				{ bEffected, EPCGUtilsDynMeshRegionLayerCategory::BooleanEffected, EffectedSelectorTag, false, true, MakeEffectedRule() } });
		return;
	}
	{
		// A result no operand applied to (no InB at all, or an InA the Union matching gave no InB) passed through with no
		// snapshot: give it empty ones, so no result is left without a Selector.
		TSet<const UPCGData*> Covered;
		for (const auto& Output : Context->OutputData.TaggedData)
		{
			if (const auto* Selector = Cast<UPCGDynMeshBooleanSelectionFactoryData>(Output.Data))
			{
				Covered.Add(Selector->RouteMesh ? Selector->RouteMesh.Get() : Selector->ReferenceMesh.Get());
			}
		}
		const FName MainPin = GetMainOutputPinLabel();
		const TArray<FPCGTaggedData> MeshOutputs = Context->OutputData.TaggedData;
		for (const auto& MeshOutput : MeshOutputs)
		{
			const auto* MeshData = Cast<UPCGDynamicMeshData>(MeshOutput.Data);
			if (!MeshData || MeshOutput.Pin != MainPin || Covered.Contains(MeshData)) { continue; }
			FPCGUtilsDynMeshProcessOutcome Outcome;
			BooleanEmitSelectors(MeshData, {}, bOverlappingSelector, bEffectedSelector && IsEffectedSelectorRelevant(), bIncludeAdjacentVertices, OverlappingSelectorTag, EffectedSelectorTag, Context, Outcome);
			for (const auto& Aux : Outcome.AuxiliaryDataOutputs)
			{
				auto& Output = Context->OutputData.TaggedData.Emplace_GetRef(MeshOutput);
				Output.Data = Aux.Data; Output.Pin = Aux.Pin; Output.Tags.Append(Aux.Tags);
			}
		}
	}
	UPCGDynMeshBooleanSelectionFactoryData::BundleByCategory(Context);
	// A legacy node given Builders: they have no snapshot to keep, so they get the layer-backed Selectors.
	PCGUtilsDynMeshRegionLayers::EmitSelectors(Context, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin,
		GetSelectionLayerName(), /*bOnlyBuilderTargets=*/true, {
			{ bOverlappingSelector, EPCGUtilsDynMeshRegionLayerCategory::BooleanRim, OverlappingSelectorTag, bIncludeAdjacentVertices, true, MakeOverlappingRule() },
			{ bEffected, EPCGUtilsDynMeshRegionLayerCategory::BooleanEffected, EffectedSelectorTag, false, true, MakeEffectedRule() } });
}

void UPCGDynMeshBooleanSelectionFactoryData::BundleByCategory(FPCGContext* Context)
{
	// Bundle by category, not by inherited tags or output order. Each route retains its own result identity.
	// Leave a single result's selector as-is; multi-mesh output is one datum per enabled category.
	for (bool bRim : { true, false })
	{
		TArray<int32> Indices;
		for (int32 I = 0; I < Context->OutputData.TaggedData.Num(); ++I)
		{
			const auto& Output = Context->OutputData.TaggedData[I];
			const auto* Child = Cast<UPCGDynMeshBooleanSelectionFactoryData>(Output.Data);
			if (Output.Pin == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin && Child && Child->bOverlapping == bRim) { Indices.Add(I); }
		}
		if (Indices.Num() < 2) { continue; }
		auto* Routed = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshRoutedSelectionFactoryData>(Context);
		TSet<FString> Tags;
		for (int32 I : Indices)
		{
			const auto& Output = Context->OutputData.TaggedData[I];
			const auto* Child = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(Output.Data);
			auto& Route = Routed->Routes.Emplace_GetRef(); Route.Mesh = Child->RouteMesh ? Child->RouteMesh : Child->ReferenceMesh; Route.Selector = Child;
			Routed->AddDataDependency(Child); Routed->AddDataDependency(Child->ReferenceMesh);
			Tags.Append(Output.Tags);
		}
		auto& Output = Context->OutputData.TaggedData[Indices[0]]; Output.Data = Routed; Output.Tags = MoveTemp(Tags);
		for (int32 I = Indices.Num() - 1; I > 0; --I) { Context->OutputData.TaggedData.RemoveAt(Indices[I], 1, EAllowShrinking::No); }
	}
}

bool UPCGDynMeshBooleanSettings::IsSingleMeshOperation() const
{
	return FMeshBoolean::OperatesOnSingleMesh(ToBooleanOp(BooleanOperation));
}

bool UPCGDynMeshBooleanSettings::IsNewGroupOperation() const
{
	return BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupInside ||
		BooleanOperation == EGeometryScriptBooleanOperation::NewPolyGroupOutside;
}

FPCGUtilsDynMeshLayerRule UPCGDynMeshBooleanSettings::MakeOverlappingRule() const
{
	using namespace PCGUtilsDynMeshBooleanLayerValues;
	// Faces of different origin meet (InA = untouched, open-cut or split; InB; hole fill; new group), plus the edges the
	// Boolean left open. The same edges as the BooleanRim category.
	FPCGUtilsDynMeshLayerRule Rule;
	Rule.AddInterface({ 0, OpenCutFace, SplitFace }, { Operand, HoleFill, NewGroup })
		.AddInterface({ Operand }, { HoleFill, NewGroup })
		.AddInterface({ HoleFill }, { NewGroup })
		.AddOpenEdges({ OpenCutFace });
	Rule.bAdjacentCornersInVertexDomain = bIncludeAdjacentVertices;
	return Rule;
}

FPCGUtilsDynMeshLayerRule UPCGDynMeshBooleanSettings::MakeEffectedRule() const
{
	using namespace PCGUtilsDynMeshBooleanLayerValues;
	// The added faces, plus the rim's edges and vertices but not the faces beyond it (the BooleanEffected category).
	// Split faces only with Include Split Faces: the Split Faces output also writes them to the layer.
	FPCGUtilsDynMeshLayerRule Rule;
	TArray<int32> Faces = { Operand, HoleFill, NewGroup };
	if (bIncludeSplitFaces) { Faces.Add(SplitFace); }
	Rule.AddFaces(MoveTemp(Faces));
	FPCGUtilsDynMeshLayerRule Rim = MakeOverlappingRule();
	Rule.Append(Rim, /*bFacesInFaceDomain=*/false);
	return Rule;
}

void UPCGDynMeshBooleanSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	using namespace PCGUtilsDynMeshBooleanLayerValues;
	auto Add = [&OutOutputs](const TCHAR* Id, const TCHAR* Label, FText Tooltip, const FPCGUtilsDynMeshSelectorOutputSettings& Settings,
		FPCGUtilsDynMeshLayerRule Rule, bool bAvailable = true)
	{
		FPCGUtilsDynMeshSelectorOutputDeclaration& Output = OutOutputs.AddDefaulted_GetRef();
		Output.Id = Id;
		Output.PinLabel = Label;
		Output.Tooltip = MoveTemp(Tooltip);
		Output.Settings = &Settings;
		Output.Rule = MoveTemp(Rule);
		Output.bAvailable = bAvailable;
	};
	const bool bTwoMeshes = !IsSingleMeshOperation();
	Add(TEXT("Overlapping"), TEXT("Overlapping"), LOCTEXT("OverlappingOut", "Bound Selector: the intersection rim (edges where faces of different origin meet, plus edges left open). Edges natively; vertices are the rim's ends; faces those either side."),
		OverlappingOutput, MakeOverlappingRule());
	Add(TEXT("Effected"), TEXT("Effected"), LOCTEXT("EffectedOut", "Bound Selector: the faces the Boolean added (InB faces, hole fills, new groups; split faces with Include Split Faces) plus the rim's edges and vertices."),
		EffectedOutput, MakeEffectedRule(), IsEffectedSelectorRelevant());
	Add(TEXT("InAFaces"), TEXT("InA Faces"), LOCTEXT("InAOut", "Bound Selector: every face that came from InA."),
		InAFacesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 0, OpenCutFace, SplitFace }));
	Add(TEXT("InBFaces"), TEXT("InB Faces"), LOCTEXT("InBOut", "Bound Selector: every face that came from InB (Subtract: the cavity walls)."),
		InBFacesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ Operand }), bTwoMeshes);
	Add(TEXT("HoleFill"), TEXT("Hole Fill"), LOCTEXT("HoleFillOut", "Bound Selector: the faces filling holes the Boolean opened."),
		HoleFillOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ HoleFill }));
	Add(TEXT("NewGroups"), TEXT("New Groups"), LOCTEXT("NewGroupsOut", "Bound Selector: the faces of the groups a New PolyGroup operation made."),
		NewGroupsOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ NewGroup }), IsNewGroupOperation());
	Add(TEXT("SplitFaces"), TEXT("Split Faces"), LOCTEXT("SplitOut", "Bound Selector: InA's faces the Boolean cut and re-triangulated."),
		SplitFacesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ SplitFace }));
	Add(TEXT("OpenCutEdges"), TEXT("Open Cut Edges"), LOCTEXT("OpenOut", "Bound Selector: the edges the Boolean left open as a cut boundary. Edges natively."),
		OpenCutEdgesOutput, FPCGUtilsDynMeshLayerRule().AddOpenEdges({ OpenCutFace }));
	Add(TEXT("Seam"), TEXT("Seam"), LOCTEXT("SeamOut", "Bound Selector: the edges between InA's faces and InB's faces. Edges natively."),
		SeamOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 0, OpenCutFace, SplitFace }, { Operand }), bTwoMeshes);
}

#if WITH_EDITOR
void UPCGDynMeshBooleanSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshBooleanSettings, bOutputSelectors) && !bOutputSelectors)
	{
		// Leaving the legacy combined pin: the regions it carried become named outputs with the same tags.
		if (bOverlappingSelector)
		{
			OverlappingOutput.bEnabled = true;
			OverlappingOutput.Tag = OverlappingSelectorTag;
		}
		if (bEffectedSelector && IsEffectedSelectorRelevant())
		{
			EffectedOutput.bEnabled = true;
			EffectedOutput.Tag = EffectedSelectorTag;
		}
		bLegacySnapshotSelectors = false;
	}
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshBooleanSettings, bLegacyPairing))
	{
		// Mode's override pin exists only while the legacy pairing is on.
		InitializeCachedOverridableParams(/*bReset=*/true);
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif

bool UPCGDynMeshBooleanSettings::IsEffectedSelectorRelevant() const
{
	// A Trim only removes faces. Unless it fills the holes it leaves, it adds nothing, and Effected would be the
	// Overlapping selector again.
	const bool bTrim = BooleanOperation == EGeometryScriptBooleanOperation::TrimInside || BooleanOperation == EGeometryScriptBooleanOperation::TrimOutside;
	return !bTrim || BooleanOperationOptions.bFillHoles;
}

bool UPCGDynMeshBooleanSelectionFactoryData::SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const
{
	using namespace UE::Geometry;
	return Domain.TopologyType == EGeometryTopologyType::Triangle &&
		(Domain.ElementType == EGeometryElementType::Vertex || Domain.ElementType == EGeometryElementType::Edge || Domain.ElementType == EGeometryElementType::Face);
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshBooleanSelectionFactoryData::CreateOperationInternal() const
{
	return MakeShared<FBooleanResultSelectionOperation>(this);
}

void UPCGDynMeshBooleanSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc) { return; }
	uint32 MeshCrc = ReferenceMesh ? ReferenceMesh->GetOrComputeCrc(true).GetValue() : 0;
	Ar << MeshCrc;
	uint32 Identity = ReferenceMesh ? ReferenceMesh->GetUniqueID() : 0;
	Ar << Identity;
	uint32 RouteIdentity = RouteMesh ? RouteMesh->GetUniqueID() : 0;
	Ar << RouteIdentity;
	bool bRim = bOverlapping;
	Ar << bRim;
	for (const TSet<int32>* IDs : { &VertexIDs, &EdgeIDs, &RimEdgeIDs, &TriangleIDs })
	{
		TArray<int32> Sorted = IDs->Array(); Sorted.Sort(); Ar << Sorted;
	}
}

FString UPCGDynMeshBooleanSettings::GetAdditionalTitleInformation() const
{
	// The display name, not GetValueAsString: the latter returns the fully-qualified
	// "EGeometryScriptBooleanOperation::Union", which sits under a title that already says Boolean and roughly
	// doubles the node's width for no information. A subtitle pays for itself in pixels, so keep it to the part
	// the title does not already tell you.
	FString Info = UEnum::GetDisplayValueAsText(BooleanOperation).ToString();
	if (bSeparateOperandContributions)
	{
		Info += TEXT(" (Separated)");
	}
	return Info;
}

#undef LOCTEXT_NAMESPACE
