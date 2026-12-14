// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshShells.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Operations/MeshResolveTJunctions.h"
#include "GeometryScript/MeshBooleanFunctions.h"
#include "Selections/MeshConnectedComponents.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace PCGUtilsDynMeshShells
{
	using namespace UE::Geometry;

	bool SelfUnion(FDynamicMesh3& InOutMesh)
	{
		if (InOutMesh.TriangleCount() == 0)
		{
			return true;
		}
		// Same call and default options as DynMesh | Self Union, so the two can never disagree.
		TStrongObjectPtr<UDynamicMesh> Transient(NewObject<UDynamicMesh>(GetTransientPackage()));
		Transient->SetMesh(MoveTemp(InOutMesh));
		const FGeometryScriptMeshSelfUnionOptions Options;
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshSelfUnion(Transient.Get(), Options);
		Transient->ProcessMesh([&InOutMesh](const FDynamicMesh3& Mesh) { InOutMesh = Mesh; });
		return InOutMesh.TriangleCount() > 0;
	}

	int32 WeldOpenSeams(FDynamicMesh3& InOutMesh, double Tolerance)
	{
		const double Distance = FMath::Max(Tolerance, UE_DOUBLE_SMALL_NUMBER);
		if (CountBoundaryEdges(InOutMesh) == 0)
		{
			return 0;
		}
		FMeshResolveTJunctions Resolve(&InOutMesh);
		Resolve.DistanceTolerance = Distance;
		Resolve.Apply();

		FMergeCoincidentMeshEdges Merge(&InOutMesh);
		Merge.MergeVertexTolerance = Distance;
		Merge.MergeSearchTolerance = Distance * 2.0;
		Merge.bWeldAttrsOnMergedEdges = true;
		Merge.Apply();
		return CountBoundaryEdges(InOutMesh);
	}

	int32 CountBoundaryEdges(const FDynamicMesh3& InMesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : InMesh.EdgeIndicesItr())
		{
			Count += InMesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
		}
		return Count;
	}

	double WindingNumber(const FDynamicMesh3& InMesh, TConstArrayView<int32> InTriangles, const FVector3d& Point)
	{
		// Van Oosterom-Strackee solid angle per triangle.
		double Sum = 0.0;
		for (const int32 TriangleID : InTriangles)
		{
			FVector3d A, B, C;
			InMesh.GetTriVertices(TriangleID, A, B, C);
			A -= Point;
			B -= Point;
			C -= Point;
			const double LA = A.Length(), LB = B.Length(), LC = C.Length();
			const double Numerator = A.Dot(B.Cross(C));
			const double Denominator = LA * LB * LC + A.Dot(B) * LC + B.Dot(C) * LA + C.Dot(A) * LB;
			Sum += 2.0 * FMath::Atan2(Numerator, Denominator);
		}
		return Sum / (4.0 * UE_DOUBLE_PI);
	}

	FEnclosedShellsResult RemoveEnclosedShells(FDynamicMesh3& InOutMesh, int32 MaxSamples)
	{
		FEnclosedShellsResult Result;
		FMeshConnectedComponents Components(&InOutMesh);
		Components.FindConnectedTriangles();
		Result.NumShells = Components.Num();
		if (Components.Num() < 2)
		{
			Result.NumClosedShells = Components.Num() == 1 && CountBoundaryEdges(InOutMesh) == 0 ? 1 : 0;
			return Result;
		}

		struct FShell
		{
			int32 Component = INDEX_NONE;
			double Volume = 0.0;
			FAxisAlignedBox3d Bounds = FAxisAlignedBox3d::Empty();
			TArray<FVector3d> Samples;
		};
		TArray<FShell> Closed;
		for (int32 Index = 0; Index < Components.Num(); ++Index)
		{
			const TArray<int32>& Triangles = Components[Index].Indices;
			bool bOpen = false;
			FShell Shell;
			Shell.Component = Index;
			TSet<int32> Vertices;
			for (const int32 TriangleID : Triangles)
			{
				const FIndex3i Edges = InOutMesh.GetTriEdges(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					bOpen |= InOutMesh.IsBoundaryEdge(Edges[Corner]);
				}
				FVector3d A, B, C;
				InOutMesh.GetTriVertices(TriangleID, A, B, C);
				Shell.Volume += A.Dot(B.Cross(C)) / 6.0;
				const FIndex3i Tri = InOutMesh.GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Vertices.Add(Tri[Corner]);
					Shell.Bounds.Contain(InOutMesh.GetVertex(Tri[Corner]));
				}
			}
			if (bOpen)
			{
				continue;
			}
			const TArray<int32> VertexList = Vertices.Array();
			const int32 Count = FMath::Min(FMath::Max(MaxSamples, 1), VertexList.Num());
			for (int32 Sample = 0; Sample < Count; ++Sample)
			{
				Shell.Samples.Add(InOutMesh.GetVertex(VertexList[(Sample * VertexList.Num()) / Count]));
			}
			Closed.Add(MoveTemp(Shell));
		}
		Result.NumClosedShells = Closed.Num();

		TArray<int32> TrianglesToRemove;
		for (const FShell& Candidate : Closed)
		{
			for (const FShell& Outer : Closed)
			{
				if (&Outer == &Candidate || FMath::Abs(Outer.Volume) <= FMath::Abs(Candidate.Volume)
					|| !Outer.Bounds.Contains(Candidate.Bounds))
				{
					continue;
				}
				const TArray<int32>& OuterTriangles = Components[Outer.Component].Indices;
				bool bInside = true;
				for (const FVector3d& Sample : Candidate.Samples)
				{
					if (FMath::Abs(WindingNumber(InOutMesh, OuterTriangles, Sample)) < 0.5)
					{
						bInside = false;
						break;
					}
				}
				if (bInside)
				{
					TrianglesToRemove.Append(Components[Candidate.Component].Indices);
					++Result.NumRemoved;
					break;
				}
			}
		}

		for (const int32 TriangleID : TrianglesToRemove)
		{
			if (InOutMesh.IsTriangle(TriangleID))
			{
				InOutMesh.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
				++Result.NumTrianglesRemoved;
			}
		}
		return Result;
	}
}
