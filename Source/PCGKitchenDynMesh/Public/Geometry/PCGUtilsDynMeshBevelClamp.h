// Copyright Max Harris

#pragma once

#include "Geometry/PCGUtilsDynMeshAmountClamp.h"
#include "Operations/MeshBevel.h"

namespace PCGUtilsDynMeshBevelClamp
{
	/** The engine bevel with access to what it tracks internally: attribute refresh and which new faces fill a corner. */
	class PCGKITCHENDYNMESH_API FBevel final : public UE::Geometry::FMeshBevel
	{
	public:
		/**
		 * The engine's setup, then one correction. Where a run of beveled edges ends inside the PolyGroups it runs along
		 * (no other group around that vertex), UE 5.8 never sets the PolyGroup of the face that closes the strip, so it
		 * was whatever the memory held and changed from run to run. Here that face gets a new PolyGroup. Hides the base
		 * function, which is not virtual: call it on an FBevel.
		 */
		void InitializeFromTriangleEdges(const UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<int32> TriangleEdges,
			TFunctionRef<bool(int32)> IsCornerVertex);

		void RefreshAttributes(UE::Geometry::FDynamicMesh3& Mesh) { ComputeNormals(Mesh); ComputeUVs(Mesh); }
		/**
		 * After Apply: the new faces of the polygons that fill each vertex where three or more beveled edges meet (junction
		 * vertices). Every other face in NewTriangles belongs to an edge strip, or closes a strip at a terminator vertex.
		 */
		void GetCornerTriangles(const UE::Geometry::FDynamicMesh3& Mesh, TArray<int32>& OutTriangles) const;
	};

	struct FOptions
	{
		double Distance = 1.0;
		double MinimumDistance = 0.001;
		EPCGUtilsDynMeshAmountClampMode Mode = EPCGUtilsDynMeshAmountClampMode::Regional;
		int32 Subdivisions = 0;
		double RoundWeight = 1.0;
		bool bInferMaterialID = false;
		int32 MaterialID = 0;
		/**
		 * Optional per-vertex distances (Vertex Scale), by vertex ID of Mesh: each edge endpoint's bevel geometry moves by
		 * its own distance, each at most Distance (pass their maximum as Distance). Endpoints not in the map use Distance.
		 */
		const TMap<int32, double>* VertexDistances = nullptr;
		/**
		 * False: compose the requested distances without the overlap validation and back-off (Bevel Edges with Clamp
		 * Overlap off and Vertex Scale on). Boundary edges are then kept, as the native bevel keeps them.
		 */
		bool bValidate = true;
	};

	using FResult = PCGUtilsDynMeshAmountClamp::FResult;

	/**
	 * Adapter from the engine Bevel to the shared amount-clamping library, using the requested clamp mode.
	 * Validate the complete result for new intersections and back off if necessary. Failed candidates never
	 * modify Mesh. If no usable width exists, Mesh passes through and OutTriangles is empty.
	 * OutCornerTriangles, when given, receives the subset of OutTriangles that fills corners (FBevel::GetCornerTriangles).
	 */
	PCGKITCHENDYNMESH_API bool Apply(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<int32> Edges,
		const FOptions& Options, TArray<int32>& OutTriangles, FResult* OutResult = nullptr, TArray<int32>* OutCornerTriangles = nullptr);
}
