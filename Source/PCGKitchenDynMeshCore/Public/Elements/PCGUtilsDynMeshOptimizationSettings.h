// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGUtilsDynMeshOptimizationSettings.generated.h"

/**
 * The Optimizations header of a DynMesh node whose cost can grow far faster than its input (Bevel Edges). A node opts
 * in by holding one of these and returning it from UPCGUtilsDynMeshProcessBaseSettings::GetOptimizationSettings; the
 * process base then does the work, for a DynMesh input and for a Builder alike.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FPCGUtilsDynMeshOptimizationSettings
{
	GENERATED_BODY()

	/**
	 * Run the operation on each island of the mesh separately, several at once, then put the mesh back together. An
	 * island is a part of the mesh that shares no vertex with the rest, such as each mesh of a merged set. Islands
	 * with nothing selected are not processed at all. The result is the same shape; vertex and triangle IDs of the
	 * processed islands change. Off: the whole mesh is processed in one go.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(PCG_Overridable))
	bool bProcessIslandsInParallel = true;

	/** Cancel the operation, with an error, instead of running it on an island with more vertices than Island Max Vertex Limit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bEnforceMaxVertexLimit = true;

	/**
	 * The most vertices one island may have for the operation to run on it. An island over the limit cancels the
	 * operation for that input, with an error naming the island and its size, so a heavy input cannot lock the editor
	 * for minutes. Only islands the operation would work on count. Untick to run whatever the size.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(PCG_Overridable, EditCondition="bEnforceMaxVertexLimit", ClampMin="1"))
	int32 IslandMaxVertexLimit = 100000;

	/**
	 * The defaults for a node whose time grows in step with its input (Smooth, Inset, Extrude, Subdivide): islands in
	 * parallel, and the vertex limit there to turn on but off. The limit starts on only where an input can blow up
	 * (Bevel Edges).
	 */
	static FPCGUtilsDynMeshOptimizationSettings WithoutLimit()
	{
		FPCGUtilsDynMeshOptimizationSettings Settings;
		Settings.bEnforceMaxVertexLimit = false;
		return Settings;
	}
};

/** FPCGUtilsDynMeshOptimizationSettings as captured on a process operation while its node runs. */
struct FPCGUtilsDynMeshIslandOptions
{
	/** The node opted in. Off: the operation always runs once on the whole mesh, with no limit. */
	bool bEnabled = false;
	bool bProcessIslandsInParallel = true;
	bool bEnforceMaxVertexLimit = true;
	int32 IslandMaxVertexLimit = 100000;
	/** The node's title, for messages. */
	FString NodeLabel;
};
