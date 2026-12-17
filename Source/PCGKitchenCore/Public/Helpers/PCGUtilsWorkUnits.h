// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

struct FPCGContext;

/**
 * Running one operation on each independent part of one input (the islands of a mesh, the pieces of a Geometry
 * Collection, the parts of any neighbour graph): the shared "split, run, merge" loop's middle step. The caller splits
 * its data into units before, and merges the results after; what a unit is stays the domain's business.
 *
 * Parts of a neighbour graph come from PCGUtilsAdjacencyOps::LabelComponents and GroupByComponent.
 */
namespace PCGUtilsWorkUnits
{
	struct FRunResult
	{
		/** Every unit that ran returned true, and none was skipped. */
		bool bSucceeded = true;
		/** How many units ran. Fewer than asked when the first one failed. */
		int32 NumRun = 0;
		/** The lowest unit that returned false, or INDEX_NONE. */
		int32 FirstFailed = INDEX_NONE;
		/** The units after the first ran in parallel. */
		bool bRanInParallel = false;
	};

	/**
	 * Runs Body(Index) for each of Num units. The first unit runs alone: a failure every unit would repeat (a missing
	 * @Data value, a bad setting) is then reported once and the rest are not started. The others run through
	 * PCGUtilsParallelInputs::ForEach, in parallel when bParallel is true and that function's own rules allow it, so
	 * a body follows the rules in PCGUtilsParallelInputs.h (allocate with PCGUtilsAsyncObjects::NewObject, log with an
	 * explicit context, touch no shared mutable state).
	 *
	 * A unit failing after the first does not stop the others: they are already running. The caller decides what a
	 * failed unit means for the whole input.
	 */
	PCGKITCHENCORE_API FRunResult Run(FPCGContext* Context, int32 Num, bool bParallel, TFunctionRef<bool(int32 Index)> Body);
}
