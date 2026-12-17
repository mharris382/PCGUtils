// Copyright Max Harris
#pragma once

#include "CoreMinimal.h"

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Whole-mesh shell operations shared by nodes that need a clean solid out of several touching or nested shells
 * (GC | To DynMesh's interior-face removal; anything else that assembles pieces).
 *
 * A shell is a connected component of triangles; it is closed when none of its edges is a boundary edge.
 */
namespace PCGUtilsDynMeshShells
{
	/**
	 * The DynMesh | Self Union node's operation, with that node's default options (UGeometryScriptLibrary_
	 * MeshBooleanFunctions::ApplyMeshSelfUnion): faces with solid on both sides are removed and the cut seams welded.
	 * Overlays (UVs, normals, colours), material ids and PolyGroup layers are kept on the faces that survive; faces
	 * split along a new seam inherit from the face they were split from. Returns false when the result is empty.
	 */
	PCGKITCHENDYNMESHCORE_API bool SelfUnion(UE::Geometry::FDynamicMesh3& InOutMesh);

	/**
	 * Joins open seams that are geometrically closed: splits edges at T-junctions (a vertex of one side lying on an
	 * edge of the other, as when neighbouring pieces were triangulated differently), then merges coincident open edge
	 * pairs, welding their attributes. Only boundary edges within Tolerance of each other are touched. Returns the
	 * number of open edges left.
	 */
	PCGKITCHENDYNMESHCORE_API int32 WeldOpenSeams(UE::Geometry::FDynamicMesh3& InOutMesh, double Tolerance);

	/** Number of boundary (open) edges in the mesh. */
	PCGKITCHENDYNMESHCORE_API int32 CountBoundaryEdges(const UE::Geometry::FDynamicMesh3& InMesh);

	/** What RemoveEnclosedShells removed and kept. */
	struct FEnclosedShellsResult
	{
		int32 NumShells = 0;
		int32 NumClosedShells = 0;
		int32 NumRemoved = 0;
		int32 NumTrianglesRemoved = 0;
	};

	/**
	 * Deletes "bubbles": closed shells lying entirely inside another closed shell. Shell C is removed when some other
	 * closed shell D has a larger enclosed volume, D's bounds contain C's, and every sampled vertex of C (up to
	 * MaxSamples, spread over C) has a winding number with respect to D of magnitude at least 0.5 (it is inside D,
	 * whichever way D faces). This removes enclosed voids (an inward-facing cavity surface) as well as enclosed solids.
	 *
	 * Never removed: open shells, and closed shells outside every other shell (separate exterior islands), including
	 * one sitting in a hole of a torus-like shell, where the winding number is 0.
	 */
	PCGKITCHENDYNMESHCORE_API FEnclosedShellsResult RemoveEnclosedShells(UE::Geometry::FDynamicMesh3& InOutMesh, int32 MaxSamples = 8);

	/** Generalized winding number of Point with respect to the triangles listed (solid-angle sum / 4pi). */
	PCGKITCHENDYNMESHCORE_API double WindingNumber(
		const UE::Geometry::FDynamicMesh3& InMesh, TConstArrayView<int32> InTriangles, const FVector3d& Point);
}
