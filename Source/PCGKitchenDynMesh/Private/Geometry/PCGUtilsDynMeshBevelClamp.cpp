// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshBevelClamp.h"
#include "Operations/MeshBevel.h"

namespace PCGUtilsDynMeshBevelClamp
{
	void FBevel::InitializeFromTriangleEdges(const UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<int32> TriangleEdges,
		TFunctionRef<bool(int32)> IsCornerVertex)
	{
		FMeshBevel::InitializeFromTriangleEdges(Mesh, TriangleEdges, IsCornerVertex);
		for (FBevelVertex& Vertex : Vertices)
		{
			if (Vertex.VertexType != EBevelVertexType::TerminatorVertex || Vertex.IncomingBevelMeshEdges.Num() != 1) { continue; }
			// The same test as FMeshBevel::BuildTerminatorVertex, which sets NewGroupID only when it finds another group.
			const UE::Geometry::FIndex2i EdgeTriangles = Mesh.GetEdgeT(Vertex.IncomingBevelMeshEdges[0]);
			const UE::Geometry::FIndex2i EdgeGroups(Mesh.GetTriangleGroup(EdgeTriangles.A), Mesh.GetTriangleGroup(EdgeTriangles.B));
			const bool bHasOtherGroup = Vertex.SortedTriangles.ContainsByPredicate([&Mesh, &EdgeGroups](int32 TriangleID)
			{
				return !EdgeGroups.Contains(Mesh.GetTriangleGroup(TriangleID));
			});
			// Negative: the engine allocates a new group when it appends the face.
			if (!bHasOtherGroup) { Vertex.NewGroupID = -1; }
		}
	}

	void FBevel::GetCornerTriangles(const UE::Geometry::FDynamicMesh3& Mesh, TArray<int32>& OutTriangles) const
	{
		OutTriangles.Reset();
		for (const FBevelVertex& Vertex : Vertices)
		{
			// Terminator vertices also own new faces (the triangle or quad closing a strip's end); those stay with the strip.
			if (Vertex.VertexType != EBevelVertexType::JunctionVertex || Vertex.Wedges.Num() <= 2) { continue; }
			for (const int32 TriangleID : Vertex.NewTriangles) { if (Mesh.IsTriangle(TriangleID)) { OutTriangles.Add(TriangleID); } }
		}
	}

	bool Apply(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<int32> Edges, const FOptions& Options,
		TArray<int32>& OutTriangles, FResult* OutResult, TArray<int32>* OutCornerTriangles)
	{
		if (OutCornerTriangles) { OutCornerTriangles->Reset(); }
		TArray<int32> Active;
		// First-seen order, as AddUnique gave, without its quadratic scan over a merged mesh's many edges.
		TSet<int32> Seen; Seen.Reserve(Edges.Num()); Active.Reserve(Edges.Num());
		for (int32 E : Edges)
		{
			bool bAlreadySeen = false;
			if (Mesh.IsEdge(E) && (!Options.bValidate || !Mesh.IsBoundaryEdge(E))) { Seen.Add(E, &bAlreadySeen); if (!bAlreadySeen) { Active.Add(E); } }
		}
		OutTriangles.Reset();
		int32 Skipped = 0, Evaluations = 0;
		FResult Last;
		while (!Active.IsEmpty())
		{
			PCGUtilsDynMeshAmountClamp::FSelectionGraph Graph; TSet<int32> Vertices;
			for (int32 E : Active)
			{
				const auto V = Mesh.GetEdgeV(E); Graph.Edges.Add({V.A,V.B}); Vertices.Add(V.A); Vertices.Add(V.B);
			}
			Graph.Vertices = Vertices.Array(); Graph.Vertices.Sort();
			FBevel Template; int32 Samples = 0;
			// Resolve requires every evaluation of one edge set to give the same triangle IDs, so any successful
			// evaluation's corner faces are the resolved mesh's corner faces.
			TArray<int32> Corners;
			auto Evaluate = [&](double Amount, PCGUtilsDynMeshAmountClamp::FSample& Sample)
			{
				FBevel Other;
				FBevel& Bevel = Samples++ == 0 ? Template : Other;
				Bevel.InsetDistance = Amount; Bevel.NumSubdivisions = Options.Subdivisions; Bevel.RoundWeight = Options.RoundWeight;
				Bevel.MaterialIDMode = Options.bInferMaterialID ? UE::Geometry::FMeshBevel::EMaterialIDMode::InferMaterialID : UE::Geometry::FMeshBevel::EMaterialIDMode::ConstantMaterialID;
				Bevel.SetConstantMaterialID = Options.MaterialID;
				Bevel.InitializeFromTriangleEdges(Sample.Mesh, Active, [&Sample](int32 V)
				{ return Sample.Mesh.HasTriangleGroups() && Sample.Mesh.IsGroupJunctionVertex(V); });
				if (!Bevel.Apply(Sample.Mesh, nullptr)) { return false; }
				if (OutCornerTriangles) { Bevel.GetCornerTriangles(Sample.Mesh, Corners); }
				Sample.AddedTriangles = MoveTemp(Bevel.NewTriangles); Sample.ResultTriangles = Sample.AddedTriangles; return true;
			};
			PCGUtilsDynMeshAmountClamp::FSample Resolved; FResult Result;
			PCGUtilsDynMeshAmountClamp::FOptions Limits; Limits.MinimumAmount = Options.MinimumDistance;
			Limits.RequestedVertexAmounts = Options.VertexDistances;
			Limits.bComposeOnly = !Options.bValidate;
			if (!PCGUtilsDynMeshAmountClamp::Resolve(Mesh, Graph, Options.Distance, Options.Mode, Evaluate, Resolved, Result, Limits)) { return false; }
			Evaluations += Result.Evaluations;
			if (!Result.bCouldNotFindSafeAmount)
			{
				if (Result.bUsedRegionalTemplate) { Template.RefreshAttributes(Resolved.Mesh); }
				Mesh = MoveTemp(Resolved.Mesh); OutTriangles = MoveTemp(Resolved.ResultTriangles);
				if (OutCornerTriangles) { *OutCornerTriangles = MoveTemp(Corners); }
				Result.SkippedEdges = Skipped; Result.Evaluations = Evaluations;
				if (OutResult) { *OutResult = MoveTemp(Result); } return true;
			}
			Last = MoveTemp(Result);
			if (Options.Mode != EPCGUtilsDynMeshAmountClampMode::Regional || Last.BlockedVertices.IsEmpty()) { break; }
			// A positive-width template cannot be collapsed to zero without removing its generated faces.
			// Rebuild the native bevel from the original mesh with only the unusable incident edges omitted.
			const int32 Removed = Active.RemoveAll([&](int32 E)
			{ const auto V = Mesh.GetEdgeV(E); return Last.BlockedVertices.Contains(V.A) || Last.BlockedVertices.Contains(V.B); });
			Skipped += Removed;
			if (Removed == 0) { break; }
		}
		Last.SkippedEdges = Skipped; Last.Evaluations = Evaluations;
		if (OutResult) { *OutResult = MoveTemp(Last); }
		return true;
	}
}
