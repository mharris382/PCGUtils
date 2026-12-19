// Copyright Max Harris

#include "Elements/Attributes/PCGDynMeshEdgeSeams.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshEditor.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshNormalsFunctions.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshEdgeSeams"

namespace
{
	// Palette entries, in this order. Saved graphs store the settings, not the index, so the order may change freely.
	constexpr int32 EdgeSeamsSetSharpAlias = 0;
	constexpr int32 EdgeSeamsClearSharpAlias = 1;
	constexpr int32 EdgeSeamsSetUVAlias = 2;
	constexpr int32 EdgeSeamsClearUVAlias = 3;
	// Normals target (2026-12-18): index = EdgeSeamsFirstNormalsAlias + the EPCGDynMeshNormalsMode value.
	constexpr int32 EdgeSeamsFirstNormalsAlias = 4;

#if WITH_EDITOR
	FText EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode Mode)
	{
		switch (Mode)
		{
		case EPCGDynMeshNormalsMode::Flip: return LOCTEXT("FlipNormalsTitle", "DynMesh | Flip Normals");
		case EPCGDynMeshNormalsMode::AutoRepair: return LOCTEXT("AutoRepairNormalsTitle", "DynMesh | Auto Repair Normals");
		case EPCGDynMeshNormalsMode::PerVertex: return LOCTEXT("PerVertexNormalsTitle", "DynMesh | Set Per Vertex Normals");
		case EPCGDynMeshNormalsMode::PerFace: return LOCTEXT("PerFaceNormalsTitle", "DynMesh | Set Per Face Normals");
		case EPCGDynMeshNormalsMode::ComputeSplit: return LOCTEXT("ComputeSplitNormalsTitle", "DynMesh | Compute Split Normals");
		case EPCGDynMeshNormalsMode::DiscardTangents: return LOCTEXT("DiscardTangentsTitle", "DynMesh | Discard Tangents");
		case EPCGDynMeshNormalsMode::Recompute:
		default: return LOCTEXT("RecomputeNormalsTitle", "DynMesh | Recompute Normals");
		}
	}
#endif

	/** The mode's name in messages, without the family prefix. */
	const TCHAR* EdgeSeamsNormalsModeName(EPCGDynMeshNormalsMode Mode)
	{
		switch (Mode)
		{
		case EPCGDynMeshNormalsMode::Flip: return TEXT("Flip Normals");
		case EPCGDynMeshNormalsMode::AutoRepair: return TEXT("Auto Repair Normals");
		case EPCGDynMeshNormalsMode::PerVertex: return TEXT("Set Per Vertex Normals");
		case EPCGDynMeshNormalsMode::PerFace: return TEXT("Set Per Face Normals");
		case EPCGDynMeshNormalsMode::ComputeSplit: return TEXT("Compute Split Normals");
		case EPCGDynMeshNormalsMode::DiscardTangents: return TEXT("Discard Tangents");
		case EPCGDynMeshNormalsMode::Recompute:
		default: return TEXT("Recompute Normals");
		}
	}
}

UPCGDynMeshEdgeSeamsSettings::UPCGDynMeshEdgeSeamsSettings()
{
	// The node works on edges, so a Selector is asked for edges unless the user picks another domain. A face Selector
	// evaluated as edges gives every edge of its faces; set Selector Domain to Triangle for the face rule instead.
	SelectionFactoryEvaluationDomain = EPCGUtilsDynMeshSelectionElementType::Edge;
}

#if WITH_EDITOR
FName UPCGDynMeshEdgeSeamsSettings::GetDefaultNodeName() const
{
	if (Target == EPCGDynMeshEdgeSeamTarget::Normals)
	{
		switch (NormalsMode)
		{
		case EPCGDynMeshNormalsMode::Flip: return TEXT("DynMeshFlipNormals");
		case EPCGDynMeshNormalsMode::AutoRepair: return TEXT("DynMeshAutoRepairNormals");
		case EPCGDynMeshNormalsMode::PerVertex: return TEXT("DynMeshSetPerVertexNormals");
		case EPCGDynMeshNormalsMode::PerFace: return TEXT("DynMeshSetPerFaceNormals");
		case EPCGDynMeshNormalsMode::ComputeSplit: return TEXT("DynMeshComputeSplitNormals");
		case EPCGDynMeshNormalsMode::DiscardTangents: return TEXT("DynMeshDiscardTangents");
		case EPCGDynMeshNormalsMode::Recompute:
		default: return TEXT("DynMeshRecomputeNormals");
		}
	}
	const bool bSet = Operation == EPCGDynMeshEdgeSeamOperation::Set;
	return Target == EPCGDynMeshEdgeSeamTarget::SharpEdges
		? (bSet ? TEXT("DynMeshSetSharpEdges") : TEXT("DynMeshClearSharpEdges"))
		: (bSet ? TEXT("DynMeshSetUVSeams") : TEXT("DynMeshClearUVSeams"));
}

FText UPCGDynMeshEdgeSeamsSettings::GetDefaultNodeTitle() const
{
	if (Target == EPCGDynMeshEdgeSeamTarget::Normals) { return EdgeSeamsNormalsModeTitle(NormalsMode); }
	const bool bSet = Operation == EPCGDynMeshEdgeSeamOperation::Set;
	return Target == EPCGDynMeshEdgeSeamTarget::SharpEdges
		? (bSet ? LOCTEXT("SetSharpTitle", "DynMesh | Set Sharp Edges") : LOCTEXT("ClearSharpTitle", "DynMesh | Clear Sharp Edges"))
		: (bSet ? LOCTEXT("SetUVTitle", "DynMesh | Set UV Seams") : LOCTEXT("ClearUVTitle", "DynMesh | Clear UV Seams"));
}

FText UPCGDynMeshEdgeSeamsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Splits or welds the normal overlay (Sharp Edges) or one UV channel (UV Seams) along edges.\n\n"
		"Clear Sharp Edges welds the normals across the edges and recomputes them, so the faces shade smoothly; Set Sharp "
		"Edges splits them, so the faces shade flat at the edge. Set UV Seams cuts the UV channel (the UVs do not move until "
		"you unwrap); Clear UV Seams welds it, keeping one side's UV at each welded corner.\n\n"
		"Which edges: an edge selection as it is; a face selection like Blender's Shade Flat / Shade Smooth (Set: every edge "
		"of the faces; Clear: only edges between two selected faces, so the region's border keeps its seams); a vertex "
		"selection as the edges with both ends selected; nothing wired, every edge. Angle Threshold then keeps only edges "
		"whose faces meet at less than it (Clear) or at least it (Set).\n\n"
		"Smooth wall on Disc + Extrude: Clear Sharp Edges with Angle Threshold 60 and no Selector.\n\n"
		"Target Normals runs one of Geometry Script's normals functions instead (Normals Mode): Recompute Normals and Flip "
		"Normals follow a Selection or Selector; Auto Repair Normals, Set Per Vertex Normals, Set Per Face Normals, Compute "
		"Split Normals and Discard Tangents always process the whole mesh.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshEdgeSeamsSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{ EdgeSeamsSetSharpAlias, LOCTEXT("SetSharpAlias", "DynMesh | Set Sharp Edges"),
			LOCTEXT("SetSharpAliasTooltip", "Splits the normals along edges so the faces shade flat (hard) there.") },
		{ EdgeSeamsClearSharpAlias, LOCTEXT("ClearSharpAlias", "DynMesh | Clear Sharp Edges"),
			LOCTEXT("ClearSharpAliasTooltip", "Welds the normals across edges and recomputes them so the faces shade smoothly there.") },
		{ EdgeSeamsSetUVAlias, LOCTEXT("SetUVAlias", "DynMesh | Set UV Seams"),
			LOCTEXT("SetUVAliasTooltip", "Cuts a UV channel along edges.") },
		{ EdgeSeamsClearUVAlias, LOCTEXT("ClearUVAlias", "DynMesh | Clear UV Seams"),
			LOCTEXT("ClearUVAliasTooltip", "Welds a UV channel across edges.") },
		// Normals target (2026-12-18). The search hints carry the Geometry Script function names.
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::Recompute), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::Recompute),
			LOCTEXT("RecomputeNormalsTooltip", "Recomputes the mesh's normals, keeping its sharp edges (Geometry Script's Recompute Normals). With a Selection or Selector, only the selected elements' normals."),
			LOCTEXT("RecomputeNormalsHints", "DynMesh Recompute Normals For Mesh Selection calculate angle area weighted shading") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::Flip), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::Flip),
			LOCTEXT("FlipNormalsTooltip", "Reverses the triangles and negates their normals (Geometry Script's Flip Normals). With a Selection or Selector, only the selected triangles."),
			LOCTEXT("FlipNormalsHints", "DynMesh Flip Normals Triangle Selection reverse orientation winding invert inside out") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::AutoRepair), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::AutoRepair),
			LOCTEXT("AutoRepairNormalsTooltip", "Makes each connected part consistently oriented and facing outward (Geometry Script's Auto Repair Normals). Whole mesh."),
			LOCTEXT("AutoRepairNormalsHints", "DynMesh Auto Repair Normals orientation winding consistent outward fix") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::PerVertex), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::PerVertex),
			LOCTEXT("PerVertexNormalsTooltip", "Gives every vertex one smooth normal, removing all sharp edges (Geometry Script's Set Mesh To Per Vertex Normals). Whole mesh."),
			LOCTEXT("PerVertexNormalsHints", "DynMesh Set Mesh To Per Vertex Normals Computed smooth shading") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::PerFace), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::PerFace),
			LOCTEXT("PerFaceNormalsTooltip", "Flat shades every triangle (Geometry Script's Set Mesh To Facet Normals). Whole mesh."),
			LOCTEXT("PerFaceNormalsHints", "DynMesh Set Mesh To Facet Normals Per Face flat shading faceted") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::ComputeSplit), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::ComputeSplit),
			LOCTEXT("ComputeSplitNormalsTooltip", "Makes edges sharp by opening angle and/or PolyGroup border, then recomputes the normals (Geometry Script's Compute Split Normals). Whole mesh."),
			LOCTEXT("ComputeSplitNormalsHints", "DynMesh Compute Split Normals opening angle face group polygroup sharp hard edges auto smooth") },
		{ EdgeSeamsFirstNormalsAlias + static_cast<int32>(EPCGDynMeshNormalsMode::DiscardTangents), EdgeSeamsNormalsModeTitle(EPCGDynMeshNormalsMode::DiscardTangents),
			LOCTEXT("DiscardTangentsTooltip", "Removes the mesh's tangents (Geometry Script's Discard Tangents). Whole mesh."),
			LOCTEXT("DiscardTangentsHints", "DynMesh Discard Tangents remove clear bitangent binormal") },
	});
}

void UPCGDynMeshEdgeSeamsSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
	if (Index >= EdgeSeamsFirstNormalsAlias)
	{
		Target = EPCGDynMeshEdgeSeamTarget::Normals;
		NormalsMode = static_cast<EPCGDynMeshNormalsMode>(FMath::Clamp(Index - EdgeSeamsFirstNormalsAlias, 0,
			static_cast<int32>(EPCGDynMeshNormalsMode::DiscardTangents)));
		// Recompute and Flip work on faces; a Selector is asked for triangles unless the user picks another domain.
		SelectionFactoryEvaluationDomain = EPCGUtilsDynMeshSelectionElementType::Triangle;
		return;
	}
	Target = Index == EdgeSeamsSetUVAlias || Index == EdgeSeamsClearUVAlias ? EPCGDynMeshEdgeSeamTarget::UVSeams : EPCGDynMeshEdgeSeamTarget::SharpEdges;
	Operation = Index == EdgeSeamsClearSharpAlias || Index == EdgeSeamsClearUVAlias ? EPCGDynMeshEdgeSeamOperation::Clear : EPCGDynMeshEdgeSeamOperation::Set;
}
#endif

FPCGElementPtr UPCGDynMeshEdgeSeamsSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshEdgeSeamsElement>();
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshEdgeSeamsSettings::CreateProcessOperation(FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshEdgeSeamsOperation> Result = MakeShared<FPCGUtilsDynMeshEdgeSeamsOperation>();
	Result->Target = Target;
	Result->Operation = Operation;
	Result->UVChannel = UVChannel;
	Result->bUseAngleThreshold = bUseAngleThreshold;
	Result->AngleThreshold = AngleThreshold;
	Result->NormalsMode = NormalsMode;
	Result->CalculateOptions = CalculateOptions;
	Result->SplitOptions = SplitOptions;
	Result->bFlipTriangleOrientation = bFlipTriangleOrientation;
	Result->bFlipNormalDirection = bFlipNormalDirection;
	return Result;
}

namespace PCGDynMeshEdgeSeams
{
	using namespace UE::Geometry;

	TSet<int32> ResolveEdges(const FDynamicMesh3& Mesh, const FGeometrySelection* Selection, EPCGDynMeshEdgeSeamOperation Operation)
	{
		TSet<int32> Edges;
		if (!Selection)
		{
			Edges.Reserve(Mesh.EdgeCount());
			for (const int32 EdgeID : Mesh.EdgeIndicesItr()) { Edges.Add(EdgeID); }
			return Edges;
		}

		switch (Selection->ElementType)
		{
		case EGeometryElementType::Edge:
			for (const uint64 Encoded : Selection->Selection)
			{
				// Each edge is listed once per side; FMeshTriEdgeID resolves either side to the same mesh edge.
				const FMeshTriEdgeID TriEdge(FGeoSelectionID(Encoded).GeometryID);
				const int32 TriangleID = static_cast<int32>(TriEdge.TriangleID);
				if (Mesh.IsTriangle(TriangleID)) { Edges.Add(Mesh.GetTriEdge(TriangleID, static_cast<int32>(TriEdge.TriEdgeIndex))); }
			}
			break;
		case EGeometryElementType::Face:
		{
			TSet<int32> Triangles;
			for (const uint64 Encoded : Selection->Selection)
			{
				const FGeoSelectionID ID(Encoded);
				if (Selection->TopologyType == EGeometryTopologyType::Polygroup)
				{
					// A PolyGroup face selection names the group: every triangle in it.
					for (const int32 TriangleID : Mesh.TriangleIndicesItr())
					{
						if (Mesh.HasTriangleGroups() && Mesh.GetTriangleGroup(TriangleID) == static_cast<int32>(ID.TopologyID)) { Triangles.Add(TriangleID); }
					}
				}
				else if (Mesh.IsTriangle(static_cast<int32>(ID.GeometryID)))
				{
					Triangles.Add(static_cast<int32>(ID.GeometryID));
				}
			}
			for (const int32 TriangleID : Triangles)
			{
				const FIndex3i TriEdges = Mesh.GetTriEdges(TriangleID);
				for (int32 Index = 0; Index < 3; ++Index)
				{
					const int32 EdgeID = TriEdges[Index];
					if (Operation == EPCGDynMeshEdgeSeamOperation::Set)
					{
						// Shade Flat: every edge of the faces.
						Edges.Add(EdgeID);
						continue;
					}
					// Shade Smooth: only between two selected faces; the region's border keeps its seams.
					const FIndex2i EdgeTriangles = Mesh.GetEdgeT(EdgeID);
					const int32 Other = EdgeTriangles.A == TriangleID ? EdgeTriangles.B : EdgeTriangles.A;
					if (Other != FDynamicMesh3::InvalidID && Triangles.Contains(Other)) { Edges.Add(EdgeID); }
				}
			}
			break;
		}
		case EGeometryElementType::Vertex:
		{
			TSet<int32> Vertices;
			for (const uint64 Encoded : Selection->Selection)
			{
				const int32 VertexID = static_cast<int32>(FGeoSelectionID(Encoded).GeometryID);
				if (Mesh.IsVertex(VertexID)) { Vertices.Add(VertexID); }
			}
			for (const int32 VertexID : Vertices)
			{
				for (const int32 EdgeID : Mesh.VtxEdgesItr(VertexID))
				{
					const FIndex2i Ends = Mesh.GetEdgeV(EdgeID);
					if (Vertices.Contains(Ends.A) && Vertices.Contains(Ends.B)) { Edges.Add(EdgeID); }
				}
			}
			break;
		}
		default:
			break;
		}
		return Edges;
	}

	double EdgeFaceAngle(const FDynamicMesh3& Mesh, int32 EdgeID)
	{
		const FIndex2i Triangles = Mesh.GetEdgeT(EdgeID);
		if (Triangles.B == FDynamicMesh3::InvalidID) { return -1.0; }
		const double Dot = FMath::Clamp(Mesh.GetTriNormal(Triangles.A).Dot(Mesh.GetTriNormal(Triangles.B)), -1.0, 1.0);
		return FMath::RadiansToDegrees(FMath::Acos(Dot));
	}
}

bool FPCGUtilsDynMeshEdgeSeamsOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	// Only overlay topology and values change; vertices and triangles stay as they are.
	OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	UDynamicMesh* Dynamic = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!Dynamic)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoMesh", "Edge seams: the input has no mesh."), Invocation.Context);
		return false;
	}
	if (Target == EPCGDynMeshEdgeSeamTarget::Normals)
	{
		return ExecuteNormalsMode(Invocation, Dynamic);
	}
	if (bUseAngleThreshold && (AngleThreshold < 0.0 || AngleThreshold > 180.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AngleOutOfRange",
			"Edge seams: Angle Threshold is {0} degrees; it must be between 0 and 180. The input was not changed or emitted."),
			FText::AsNumber(AngleThreshold)), Invocation.Context);
		return false;
	}

	bool bOk = true;
	Dynamic->EditMesh([&](FDynamicMesh3& Mesh)
	{
		if (Target == EPCGDynMeshEdgeSeamTarget::UVSeams)
		{
			const int32 NumLayers = Mesh.HasAttributes() ? Mesh.Attributes()->NumUVLayers() : 0;
			if (UVChannel < 0 || UVChannel >= NumLayers)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoUVChannel",
					"Edge seams: UV Channel is {0}, but the mesh has {1} UV channel(s) (valid: 0 to {2}). The input was not changed or emitted."),
					FText::AsNumber(UVChannel), FText::AsNumber(NumLayers), FText::AsNumber(NumLayers - 1)), Invocation.Context);
				bOk = false;
				return;
			}
		}
		else
		{
			if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
			FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
			if (Normals && Normals->ElementCount() == 0 && Mesh.TriangleCount() > 0)
			{
				// No normals yet: start from smooth per-vertex normals, which is what an unset overlay renders as.
				FMeshNormals::InitializeOverlayToPerVertexNormals(Normals, false);
			}
		}

		const FGeometrySelection* Selection = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
		TSet<int32> Edges = PCGDynMeshEdgeSeams::ResolveEdges(Mesh, Selection, Operation);
		if (bUseAngleThreshold)
		{
			const bool bClear = Operation == EPCGDynMeshEdgeSeamOperation::Clear;
			for (auto It = Edges.CreateIterator(); It; ++It)
			{
				const double Angle = PCGDynMeshEdgeSeams::EdgeFaceAngle(Mesh, *It);
				if (Angle < 0.0 || (bClear ? Angle >= AngleThreshold : Angle < AngleThreshold)) { It.RemoveCurrent(); }
			}
		}
		if (Edges.IsEmpty()) { return; }

		if (Target == EPCGDynMeshEdgeSeamTarget::UVSeams)
		{
			FDynamicMeshUVOverlay* UVs = Mesh.Attributes()->GetUVLayer(UVChannel);
			if (Operation == EPCGDynMeshEdgeSeamOperation::Set) { FDynamicMeshEditor::CreateSeamsAtEdges(Edges, UVs); }
			else { FDynamicMeshEditor::RemoveSeamsAtEdges(Edges, UVs); }
			return;
		}

		FDynamicMeshNormalOverlay* Normals = Mesh.Attributes()->PrimaryNormals();
		if (Operation == EPCGDynMeshEdgeSeamOperation::Set) { FDynamicMeshEditor::CreateSeamsAtEdges(Edges, Normals); }
		else { FDynamicMeshEditor::RemoveSeamsAtEdges(Edges, Normals); }

		// Every normal at the changed edges' corners: split elements still hold the shared value, welded ones one side's.
		TSet<int32> Vertices;
		for (const int32 EdgeID : Edges)
		{
			const FIndex2i Ends = Mesh.GetEdgeV(EdgeID);
			Vertices.Add(Ends.A);
			Vertices.Add(Ends.B);
		}
		TSet<int32> Elements;
		TArray<int> VertexElements;
		for (const int32 VertexID : Vertices)
		{
			VertexElements.Reset();
			Normals->GetVertexElements(VertexID, VertexElements);
			Elements.Append(VertexElements);
		}
		FMeshNormals::RecomputeOverlayElementNormals(Mesh, Elements.Array());
	}, EDynamicMeshChangeType::AttributeEdit, EDynamicMeshAttributeChangeFlags::NormalsTangents | EDynamicMeshAttributeChangeFlags::UVs, false);
	return bOk;
}

bool FPCGUtilsDynMeshEdgeSeamsOperation::ExecuteNormalsMode(
	const FPCGUtilsDynMeshProcessInvocation& Invocation, UDynamicMesh* DynamicMesh) const
{
	using namespace UE::Geometry;
	typedef UGeometryScriptLibrary_MeshNormalsFunctions FNormalsLibrary;
	const FText ModeName = FText::FromString(EdgeSeamsNormalsModeName(NormalsMode));

	const bool bHasSelection = Invocation.SelectionData != nullptr;
	const bool bSelectionAware = NormalsMode == EPCGDynMeshNormalsMode::Recompute || NormalsMode == EPCGDynMeshNormalsMode::Flip;
	if (bHasSelection && !bSelectionAware && Invocation.LogsSharedMessages())
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NormalsSelectionIgnored",
			"{0} (input {1}) always processes the whole mesh; the incoming selection or Selector was ignored. For part of a "
			"mesh use Set Sharp Edges / Clear Sharp Edges, or Recompute Normals."),
			ModeName, FText::AsNumber(Invocation.InputIndex)), Invocation.Context);
	}

	switch (NormalsMode)
	{
	case EPCGDynMeshNormalsMode::Recompute:
	{
		if (!bHasSelection)
		{
			FNormalsLibrary::RecomputeNormals(DynamicMesh, CalculateOptions);
			return true;
		}
		const FDynamicMesh3& Mesh = DynamicMesh->GetMeshRef();
		if (!Mesh.HasAttributes() || !Mesh.Attributes()->PrimaryNormals())
		{
			// Geometry Script's selection overload needs an existing overlay; say so rather than doing nothing silently.
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("RecomputeSelectionNoNormals",
				"Recompute Normals (input {0}): the mesh has no normals overlay, so there are no selected normals to "
				"recompute. The mesh is passed through unchanged; run it without a selection first."),
				FText::AsNumber(Invocation.InputIndex)), Invocation.Context);
			return true;
		}
		FGeometryScriptMeshSelection Selection;
		Selection.SetSelection(Invocation.SelectionData->GetSelection());
		FNormalsLibrary::RecomputeNormalsForMeshSelection(DynamicMesh, Selection, CalculateOptions);
		return true;
	}

	case EPCGDynMeshNormalsMode::Flip:
	{
		if (!bHasSelection && bFlipTriangleOrientation && bFlipNormalDirection)
		{
			FNormalsLibrary::FlipNormals(DynamicMesh);
			return true;
		}
		FGeometryScriptMeshSelection Selection;
		if (bHasSelection)
		{
			Selection.SetSelection(Invocation.SelectionData->GetSelection());
		}
		else
		{
			// Flip Triangle Selection Normals does nothing for an empty selection, so the whole mesh is named explicitly.
			FGeometrySelection All;
			All.ElementType = EGeometryElementType::Face;
			All.TopologyType = EGeometryTopologyType::Triangle;
			const FDynamicMesh3& Mesh = DynamicMesh->GetMeshRef();
			All.Selection.Reserve(Mesh.TriangleCount());
			for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { All.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
			Selection.SetSelection(MoveTemp(All));
		}
		FNormalsLibrary::FlipTriangleSelectionNormals(DynamicMesh, Selection, bFlipTriangleOrientation, bFlipNormalDirection);
		return true;
	}

	case EPCGDynMeshNormalsMode::AutoRepair:
		FNormalsLibrary::AutoRepairNormals(DynamicMesh);
		return true;

	case EPCGDynMeshNormalsMode::PerVertex:
		FNormalsLibrary::SetPerVertexNormals(DynamicMesh);
		return true;

	case EPCGDynMeshNormalsMode::PerFace:
		FNormalsLibrary::SetPerFaceNormals(DynamicMesh);
		return true;

	case EPCGDynMeshNormalsMode::ComputeSplit:
	{
		if (SplitOptions.bSplitByOpeningAngle && (SplitOptions.OpeningAngleDeg < 0.0f || SplitOptions.OpeningAngleDeg > 180.0f))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OpeningAngleOutOfRange",
				"Compute Split Normals (input {0}): Opening Angle Deg is {1}; it must be between 0 and 180. The input was not "
				"changed or emitted."),
				FText::AsNumber(Invocation.InputIndex), FText::AsNumber(SplitOptions.OpeningAngleDeg)), Invocation.Context);
			return false;
		}
		if (SplitOptions.bSplitByFaceGroup && !SplitOptions.GroupLayer.bDefaultLayer)
		{
			// Geometry Script returns without touching the mesh when the layer is missing; name it instead.
			const FDynamicMesh3& Mesh = DynamicMesh->GetMeshRef();
			const int32 NumLayers = Mesh.HasAttributes() ? Mesh.Attributes()->NumPolygroupLayers() : 0;
			if (SplitOptions.GroupLayer.ExtendedLayerIndex < 0 || SplitOptions.GroupLayer.ExtendedLayerIndex >= NumLayers)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SplitGroupLayerMissing",
					"Compute Split Normals (input {0}): Group Layer > Extended Layer Index is {1}, but the mesh has {2} "
					"extended PolyGroup layer(s). The input was not changed or emitted."),
					FText::AsNumber(Invocation.InputIndex), FText::AsNumber(SplitOptions.GroupLayer.ExtendedLayerIndex),
					FText::AsNumber(NumLayers)), Invocation.Context);
				return false;
			}
		}
		FNormalsLibrary::ComputeSplitNormals(DynamicMesh, SplitOptions, CalculateOptions);
		return true;
	}

	case EPCGDynMeshNormalsMode::DiscardTangents:
		FNormalsLibrary::DiscardTangents(DynamicMesh);
		return true;

	default:
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
