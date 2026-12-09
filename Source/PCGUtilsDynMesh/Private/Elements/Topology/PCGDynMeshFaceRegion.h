// Copyright Max Harris

#pragma once

#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshModelingFunctions.h"

/** Common Geometry Script area/group semantics for Extrude and Inset, with explicit result tracking. */
namespace PCGUtilsDynMeshFaceRegion
{
	inline TArray<TArray<int32>> SplitAreas(const UE::Geometry::FDynamicMesh3& Mesh,
		const UE::Geometry::FGeometrySelection* Selection, EGeometryScriptPolyOperationArea AreaMode)
	{
		TArray<int32> Triangles;
		if (Selection)
		{
			FGeometryScriptMeshSelection ScriptSelection;
			ScriptSelection.SetSelection(*Selection);
			ScriptSelection.ConvertToMeshIndexArray(Mesh, Triangles, EGeometryScriptIndexType::Triangle);
		}
		else
		{
			for (int32 ID : Mesh.TriangleIndicesItr()) { Triangles.Add(ID); }
		}
		Triangles.Sort(); // Set iteration must not change area application or group allocation order.
		TArray<TArray<int32>> Areas;
		if (AreaMode == EGeometryScriptPolyOperationArea::PerTriangle)
		{
			for (int32 ID : Triangles) { Areas.Add(TArray<int32>{ ID }); }
		}
		else if (AreaMode == EGeometryScriptPolyOperationArea::PerPolygroup)
		{
			TMap<int32, int32> GroupToArea;
			for (int32 ID : Triangles)
			{
				const int32 Group = Mesh.GetTriangleGroup(ID);
				int32* Area = GroupToArea.Find(Group);
				if (!Area) { Area = &GroupToArea.Add(Group, Areas.AddDefaulted()); }
				Areas[*Area].Add(ID);
			}
		}
		else if (!Triangles.IsEmpty()) { Areas.Add(MoveTemp(Triangles)); }
		return Areas;
	}

	inline void ApplyCapGroups(UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>& Triangles,
		const FGeometryScriptMeshEditPolygroupOptions& Options)
	{
		if (Options.GroupMode == EGeometryScriptMeshEditPolygroupMode::PreserveExisting) { return; }
		if (!Mesh.HasTriangleGroups()) { Mesh.EnableTriangleGroups(0); }
		TMap<int32, int32> Remap;
		for (int32 ID : Triangles)
		{
			if (Options.GroupMode == EGeometryScriptMeshEditPolygroupMode::SetConstant)
			{
				Mesh.SetTriangleGroup(ID, Options.ConstantGroup);
			}
			else
			{
				const int32 Previous = Mesh.GetTriangleGroup(ID);
				int32* Group = Remap.Find(Previous);
				if (!Group) { Group = &Remap.Add(Previous, Mesh.AllocateTriangleGroup()); }
				Mesh.SetTriangleGroup(ID, *Group);
			}
		}
	}

	inline void AppendResult(const TArray<int32>& Faces, const TArray<TArray<int32>>& Border,
		EPCGUtilsDynMeshFaceRegionResult Region, TArray<int32>& OutTriangles)
	{
		if (Region != EPCGUtilsDynMeshFaceRegionResult::Border) { OutTriangles.Append(Faces); }
		if (Region != EPCGUtilsDynMeshFaceRegionResult::Faces)
		{
			for (const TArray<int32>& Loop : Border) { OutTriangles.Append(Loop); }
		}
	}

	/** Every triangle of every loop, in order. */
	inline void AppendLoops(const TArray<TArray<int32>>& Loops, TArray<int32>& OutTriangles)
	{
		for (const TArray<int32>& Loop : Loops) { OutTriangles.Append(Loop); }
	}

	/**
	 * How far the border of one area can move in before it meets itself, estimated as the shortest distance from the
	 * centroid of the area's border vertices to a border edge. Exact for convex areas that are regular about their centre
	 * (squares, regular polygons, discs); an estimate otherwise. Infinity for an area with no border (a closed shell).
	 */
	inline double InsetCollapseDistance(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>& Area)
	{
		TSet<int32> InArea(Area);
		TArray<UE::Geometry::FIndex2i> BorderEdges;
		TSet<int32> BorderVertices;
		for (const int32 TriangleID : Area)
		{
			if (!Mesh.IsTriangle(TriangleID)) { continue; }
			const UE::Geometry::FIndex3i Edges = Mesh.GetTriEdges(TriangleID);
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const UE::Geometry::FIndex2i EdgeTris = Mesh.GetEdgeT(Edges[Corner]);
				const int32 Other = EdgeTris.A == TriangleID ? EdgeTris.B : EdgeTris.A;
				if (Other == UE::Geometry::FDynamicMesh3::InvalidID || !InArea.Contains(Other))
				{
					const UE::Geometry::FIndex2i EdgeV = Mesh.GetEdgeV(Edges[Corner]);
					BorderEdges.Add(EdgeV);
					BorderVertices.Add(EdgeV.A);
					BorderVertices.Add(EdgeV.B);
				}
			}
		}
		if (BorderEdges.IsEmpty()) { return TNumericLimits<double>::Max(); }
		FVector3d Centre = FVector3d::Zero();
		for (const int32 VertexID : BorderVertices) { Centre += Mesh.GetVertex(VertexID); }
		Centre /= BorderVertices.Num();
		double Shortest = TNumericLimits<double>::Max();
		for (const UE::Geometry::FIndex2i& Edge : BorderEdges)
		{
			const FVector3d A = Mesh.GetVertex(Edge.A), B = Mesh.GetVertex(Edge.B);
			const FVector3d AB = B - A;
			const double T = FMath::Clamp((Centre - A).Dot(AB) / FMath::Max(AB.SquaredLength(), 1.e-24), 0.0, 1.0);
			Shortest = FMath::Min(Shortest, (A + AB * T - Centre).Length());
		}
		return Shortest;
	}
}
