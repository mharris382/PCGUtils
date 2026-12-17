// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshBooleanFunctions.h"

#include "StaticMeshBrushTypes.generated.h"

/**
 * How a Static Mesh Brush turns its Static Mesh into the mesh PCG receives. Applied once and cached.
 *
 * The fields' Category is the struct's own name on purpose: shown with ShowOnlyInnerProperties, the Details panel then
 * lists them under the owning property's category (the brush component's Brush header) instead of a header of their own.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushProcessing
{
	GENERATED_BODY()

	/**
	 * Which LOD of the Static Mesh to read. Reading a lower-detail render LOD is the cheapest decimation there is.
	 * The index is clamped to the LODs the asset has.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="StaticMeshBrushProcessing")
	FGeometryScriptMeshReadLOD SourceLOD;

	/** Simplify the mesh after reading it. Runs on the scaled mesh, so lengths and tolerances are in world units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="StaticMeshBrushProcessing", meta=(ScriptName="EnableSimplify", InlineEditConditionToggle))
	bool bSimplify = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="StaticMeshBrushProcessing", meta=(EditCondition="bSimplify"))
	FPCGDynMeshSimplifyParameters Simplify;

	/**
	 * Simplify only meshes with more triangles than this, after reading; 0 simplifies every mesh. Set by Get Static
	 * Mesh Data's Source Quality and not shown on brush components. Reflected (not edited) so it is part of the cache key.
	 */
	UPROPERTY()
	int32 SimplifyAboveTriangleCount = 0;

	/**
	 * Weld coincident open edges right after reading, before scaling and simplifying. Render data is split at UV seams
	 * and hard normals, so a render LOD reads as many open patches; welding closes them for unions and analysis. Set by
	 * Get Static Mesh Data and not shown on brush components. Reflected (not edited) so it is part of the cache key.
	 */
	UPROPERTY()
	bool bWeldEdges = false;
};

/** How a Static Mesh Brush Combiner merges its actor's brushes into one solid. Applied once and cached. */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FStaticMeshBrushCombineSettings
{
	GENERATED_BODY()

	/** Geometry Script self-union options for the merged brushes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Combine")
	FGeometryScriptMeshSelfUnionOptions SelfUnionOptions;

	/** Simplify the unioned result. Planar simplification is a good fit for the flat seams a union leaves behind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Combine", meta=(InlineEditConditionToggle))
	bool bSimplifyResult = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Combine", meta=(EditCondition="bSimplifyResult"))
	FPCGDynMeshSimplifyParameters ResultSimplify;
};
