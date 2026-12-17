// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"

struct FPCGContext;

namespace PCGUtilsPainter
{
	/** One raw Painter value per sample, in sample order. Shared and never changed once made. */
	using FPainterPointValues = TArray<FPCGUtilsDynMeshPainterValue>;

	/**
	 * A Painter's values at bare world-space samples: what Point | Paint evaluates at Point Position, with no point
	 * data behind the samples (an FPCGUtilsPainterPointsTarget with an empty @Data domain). Selector | By Painter reads
	 * its values through this.
	 *
	 * The values are kept, so one Painter is resolved once for one set of samples however many consumers ask: two
	 * Selector | By Painter nodes fed by the same Painter and combined with AND / OR against one target resolve it
	 * once. The key is the Painter data object itself (a Painter is never changed once its node has made it) plus the
	 * samples' content (a 128-bit hash of every position and normal), so a kept result can only be handed out for the
	 * very Painter and the very samples it was made for. Nothing keeps the Painter alive: it is held weakly, and its
	 * results are dropped once it is gone. The least recently used results are dropped past a fixed size.
	 *
	 * Not kept: a failed evaluation, and (in the editor) one that ran on a node that has logged a warning or an error,
	 * so the message shows on every run.
	 *
	 * Thread safe. Two threads asking for the same key at the same moment may both resolve it; both get the same
	 * values and one result is kept.
	 *
	 * @param SamplePositions  World-space position per sample.
	 * @param SampleNormals    World-space unit normal per sample; same count as SamplePositions.
	 * @return The values, one per sample; null (already logged on the graph) when there is no Painter, the counts
	 *         differ, or the Painter could not be evaluated on bare points.
	 */
	PCGKITCHENPAINTER_API TSharedPtr<const FPainterPointValues> EvaluatePainterAtPoints(
		FPCGContext* Context,
		const UPCGUtilsDynMeshPainterFactoryData* Painter,
		TConstArrayView<FVector> SamplePositions,
		TConstArrayView<FVector> SampleNormals);

	/**
	 * How many times EvaluatePainterAtPoints really resolved a Painter since startup (a kept result handed out again
	 * does not count). Lets tests show that a Painter shared by several selectors is resolved once.
	 */
	PCGKITCHENPAINTER_API int32 GetPainterPointResolveCount();

	/** Drops every kept result. Also on the console: pcgutils.PainterPointValues.Clear. */
	PCGKITCHENPAINTER_API void ClearPainterPointValues();
}
