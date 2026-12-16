// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PlanarCut.h"

class FGeometryCollection;

/**
 * Finds the grout a cut left and marks it (PCGUtilsGeometryCollectionIdentity::GroutAttribute).
 *
 * The engine does not say which piece is grout, but it writes the results of one cut in a fixed order, so with island
 * splitting off the grout is known by its place among its parent's children. Splitting islands would lose that (grout in
 * several parts gives several pieces), so a cut with grout runs with it off, the pieces are marked, and the islands are
 * split afterwards with the engine's own function and the same settings. The result is the one the engine would have
 * given, with the grout marked; only the order of islands that come from one piece can differ.
 */
namespace PCGUtilsFractureGrout
{
	/** Which of a cut bone's children the engine writes the grout to. */
	enum class EGroutChild : uint8
	{
		/** Plane and Slice: the grout, then one child holding everything else. */
		First,
		/** The cell cutters (Voronoi, Uniform, Radial, Brick): every cell, then what is outside them all. */
		Last
	};

	/** The island settings to cut with: the authored ones, but off when there is grout to find first. */
	FIslandSplitSettings GetCutIslandSettings(const FIslandSplitSettings& InAuthored, float InGrout);

	/** Marks the bones from InFirstNewBone on as grout or not, then splits their islands when InAuthored asks for it. */
	void LabelAndSplit(FGeometryCollection& InOutCollection, int32 InFirstNewBone, EGroutChild InGroutChild, const FIslandSplitSettings& InAuthored);

	/** For an operation that leaves no grout: pieces cut from grout are grout. */
	void Inherit(FGeometryCollection& InOutCollection, int32 InFirstNewBone);
}
