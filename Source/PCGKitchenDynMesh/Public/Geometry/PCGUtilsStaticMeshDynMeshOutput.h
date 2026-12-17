// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Conversion/PCGGetStaticMeshData.h"
#include "Geometry/PCGUtilsStaticMeshBrushCache.h"
#include "Types/StaticMeshBrushTypes.h"

struct FPCGContext;

/**
 * The DynMesh output of Get Static Mesh Data.
 *
 * Every Static Mesh is read (and, for Source Quality Simplified, simplified) once per Source Quality through
 * FStaticMeshBrushCache, at its own size; each placement's scale is a scaled copy of that entry. A self-unioned group is stored there
 * as a combined entry keyed by its meshes, their scales, their placement relative to each other and the union
 * options. A run where none of that changed copies the stored mesh instead of unioning again. The cache drops an
 * entry when a Static Mesh it was built from reports a change (reimport, edit, rebuild), so only the groups using
 * that asset are rebuilt.
 */
namespace PCGUtilsStaticMeshDynMeshOutput
{
	/**
	 * Splits the placements into the groups that each become one DynMesh. A group lists indices into Placements, in
	 * input order; groups are ordered by their first member. By Overlapping joins placements whose oriented bounding
	 * boxes, grown by OverlapPadding on every side, intersect, directly or through a chain of others.
	 */
	PCGKITCHENDYNMESH_API void GroupPlacements(TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements,
		EPCGUtilsStaticMeshMergeBehavior MergeBehavior, double OverlapPadding, TArray<TArray<int32>>& OutGroups);

	/** How each Static Mesh is read: the cache processing per asset (Render LOD clamps per asset), and the scale order. */
	struct PCGKITCHENDYNMESH_API FSourceOptions
	{
		/** Used for every asset not in PerMesh. The default reads Full Detail, as before Source Quality existed. */
		FStaticMeshBrushProcessing Default;
		TMap<const UStaticMesh*, FStaticMeshBrushProcessing> PerMesh;
		/** Process each asset at its own size and scale the result, so all scales share one simplification. */
		bool bScaleAfterProcessing = false;

		const FStaticMeshBrushProcessing& For(const UStaticMesh* StaticMesh) const
		{
			const FStaticMeshBrushProcessing* Found = PerMesh.Find(StaticMesh);
			return Found ? *Found : Default;
		}
	};

	/**
	 * The source options Settings asks for, for these placements. Adds one warning per asset whose LOD count is below
	 * a Render LOD index (the index is clamped to its last LOD).
	 */
	PCGKITCHENDYNMESH_API FSourceOptions MakeSourceOptions(const UPCGGetStaticMeshDataSettings* Settings,
		TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements, TArray<FText>& OutWarnings);

	struct FGroupMesh
	{
		/** The group's mesh in Frame space. Shared with the cache: copy it before changing it. Null when no mesh could be read. */
		TSharedPtr<const FStaticMeshBrushCachedMesh> Mesh;
		/** Frame space to world: the rotation and location of one of the group's placements, without scale. */
		FTransform Frame = FTransform::Identity;
		/** True when a self-unioned result was found in the cache instead of being built. */
		bool bFromCache = false;
	};

	/**
	 * The mesh of one group: its placements appended, then self-unioned when asked. Only self-unioned results are
	 * stored as combined cache entries; without a union the append is cheap and is redone from the per-asset entries.
	 */
	PCGKITCHENDYNMESH_API FGroupMesh FindOrBuildGroupMesh(TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements,
		TConstArrayView<int32> Group, bool bSelfUnion, const FGeometryScriptMeshSelfUnionOptions& SelfUnionOptions,
		TArray<FText>& OutWarnings, const FSourceOptions& Source = FSourceOptions());

	/**
	 * Groups the placements, builds or finds each group's mesh and adds one DynMesh data per group to the context's
	 * output, on the DynMesh pin. Logs (Verbose) how many reads, simplifications and cache hits the run cost.
	 */
	PCGKITCHENDYNMESH_API void Emit(FPCGContext* Context, const UPCGGetStaticMeshDataSettings* Settings,
		TConstArrayView<FPCGUtilsStaticMeshPlacement> Placements);
}
