// Copyright Max Harris

#pragma once

#include "Factories/PCGUtilsDynMeshDotComparison.h"

namespace UE::Geometry { class FDynamicMesh3; }

/** Geometric face-normal comparison shared by the Bevel limiter and its reusable edge selector. */
namespace PCGUtilsDynMeshFaceAngles
{
	/** Unsigned normal agreement <= cos(45 degrees): raw face turns from 45 to 135 degrees. */
	PCGUTILSDYNMESH_API FPCGUtilsDynMeshDotComparison MakeDefaultComparison();

	/** Resolve a constant or one strict @Data threshold for this mesh; errors identify the failed setting. */
	PCGUTILSDYNMESH_API bool ResolveComparison(const FPCGUtilsDynMeshDotComparison& Comparison,
		const UPCGData* MeshData, double& OutThresholdDot, FText& OutError);

	/** Boundary edges and edges incident to a degenerate face cannot pass a two-face comparison. */
	/**
	 * +1 when the surface folds convexly across the edge (a ridge: the far corner of one face lies behind the
	 * other face's plane), -1 when concave (a valley), 0 for a flat, boundary or degenerate edge. Assumes
	 * consistent winding with outward normals.
	 */
	PCGUTILSDYNMESH_API int32 ClassifyFold(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID);

	PCGUTILSDYNMESH_API bool TestEdge(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID,
		const FPCGUtilsDynMeshDotComparison& Comparison, double ThresholdDot);
}
