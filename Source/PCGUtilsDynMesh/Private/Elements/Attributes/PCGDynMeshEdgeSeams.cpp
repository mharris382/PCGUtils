// Copyright Max Harris

#include "Elements/Attributes/PCGDynMeshEdgeSeams.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicMeshOverlay.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshEditor.h"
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
}

UPCGDynMeshEdgeSeamsSettings::UPCGDynMeshEdgeSeamsSettings()
{
	// The node works on edges, so a Selector is asked for edges unless the user picks another domain. A face Selector
	// evaluated as edges gives every edge of its faces; set Selector Domain to Triangle for the face rule instead.
	SelectionFactoryEvaluationDomain = EPCGUtilsDynMeshProcessSelectionEvaluationDomain::Edge;
}

#if WITH_EDITOR
FName UPCGDynMeshEdgeSeamsSettings::GetDefaultNodeName() const
{
	const bool bSet = Operation == EPCGDynMeshEdgeSeamOperation::Set;
	return Target == EPCGDynMeshEdgeSeamTarget::SharpEdges
		? (bSet ? TEXT("DynMeshSetSharpEdges") : TEXT("DynMeshClearSharpEdges"))
		: (bSet ? TEXT("DynMeshSetUVSeams") : TEXT("DynMeshClearUVSeams"));
}

FText UPCGDynMeshEdgeSeamsSettings::GetDefaultNodeTitle() const
{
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
		"Smooth wall on Disc + Extrude: Clear Sharp Edges with Angle Threshold 60 and no Selector.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshEdgeSeamsSettings::GetPreconfiguredInfo() const
{
	return {
		{ EdgeSeamsSetSharpAlias, LOCTEXT("SetSharpAlias", "DynMesh | Set Sharp Edges"),
			LOCTEXT("SetSharpAliasTooltip", "Splits the normals along edges so the faces shade flat (hard) there.") },
		{ EdgeSeamsClearSharpAlias, LOCTEXT("ClearSharpAlias", "DynMesh | Clear Sharp Edges"),
			LOCTEXT("ClearSharpAliasTooltip", "Welds the normals across edges and recomputes them so the faces shade smoothly there.") },
		{ EdgeSeamsSetUVAlias, LOCTEXT("SetUVAlias", "DynMesh | Set UV Seams"),
			LOCTEXT("SetUVAliasTooltip", "Cuts a UV channel along edges.") },
		{ EdgeSeamsClearUVAlias, LOCTEXT("ClearUVAlias", "DynMesh | Clear UV Seams"),
			LOCTEXT("ClearUVAliasTooltip", "Welds a UV channel across edges.") },
	};
}

void UPCGDynMeshEdgeSeamsSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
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

#undef LOCTEXT_NAMESPACE
