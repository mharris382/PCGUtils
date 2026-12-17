// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"

/** Element normals as selection predicates read them. */
namespace PCGDynMeshSelectionNormalHelpers
{
	/**
	 * A vertex's normal: the first one the normal overlay holds for it, else its per-vertex normal, else
	 * Fallback. Not normalized.
	 */
	inline FVector3f GetVertexNormal(
		const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FDynamicMeshNormalOverlay* Overlay,
		int32 VertexID, const FVector3f& Fallback)
	{
		if (Overlay)
		{
			FVector3f Result = Fallback;
			bool bFound = false;
			Mesh.EnumerateVertexTriangles(VertexID, [&](int32 TriangleID)
			{
				if (bFound || !Overlay->IsSetTriangle(TriangleID))
				{
					return;
				}
				const UE::Geometry::FIndex3i TriangleVertices = Mesh.GetTriangle(TriangleID);
				const UE::Geometry::FIndex3i TriangleElements = Overlay->GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					if (TriangleVertices[Corner] == VertexID && Overlay->IsElement(TriangleElements[Corner]))
					{
						Result = Overlay->GetElement(TriangleElements[Corner]);
						bFound = true;
						break;
					}
				}
			});
			return Result;
		}
		return Mesh.HasVertexNormals() ? Mesh.GetVertexNormal(VertexID) : Fallback;
	}

	/** The area-weighted average of the face normals around a vertex. Zero for a vertex with no triangles. */
	inline FVector3d GetAverageFaceNormal(const UE::Geometry::FDynamicMesh3& Mesh, int32 VertexID)
	{
		FVector3d Sum = FVector3d::Zero();
		Mesh.EnumerateVertexTriangles(VertexID, [&](int32 TriangleID)
		{
			FVector3d Normal, Centroid;
			double Area = 0.0;
			Mesh.GetTriInfo(TriangleID, Normal, Area, Centroid);
			Sum += Normal * Area;
		});
		return Sum;
	}

	/**
	 * Sum of the vertex's face normals, each weighted by the corner angle at the vertex (unnormalized). Unlike
	 * area weighting this does not depend on how a flat face is triangulated: a box corner gives (1,1,1).
	 */
	inline FVector3d GetAngleWeightedFaceNormal(const UE::Geometry::FDynamicMesh3& Mesh, int32 VertexID)
	{
		FVector3d Sum = FVector3d::Zero();
		Mesh.EnumerateVertexTriangles(VertexID, [&](int32 TriangleID)
		{
			const UE::Geometry::FIndex3i Tri = Mesh.GetTriangle(TriangleID);
			const int32 Corner = Tri.IndexOf(VertexID);
			if (Corner < 0)
			{
				return;
			}
			const FVector3d P = Mesh.GetVertex(VertexID);
			FVector3d E1 = Mesh.GetVertex(Tri[(Corner + 1) % 3]) - P;
			FVector3d E2 = Mesh.GetVertex(Tri[(Corner + 2) % 3]) - P;
			if (!E1.Normalize() || !E2.Normalize())
			{
				return;
			}
			const double Angle = FMath::Acos(FMath::Clamp(E1.Dot(E2), -1.0, 1.0));
			Sum += Mesh.GetTriNormal(TriangleID) * Angle;
		});
		return Sum;
	}
}
