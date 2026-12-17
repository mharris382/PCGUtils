// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class FGeometryCollection;
struct FPCGUtilsFractureCutRecord;

/** Measurements of the pieces a cut made, for the Bones attributes that say where a piece came from. */
namespace PCGUtilsFracturePieces
{
	struct FFaceSample
	{
		double Area = 0.0;
		/** The face's centre moved a little into the piece, off whatever surface cut it. In the collection's space. */
		FVector Point = FVector::ZeroVector;
	};

	/** One sample per face of the bone's own geometry, skipping faces with no area. Empty for a bone with no geometry. */
	void GatherFaceSamples(const FGeometryCollection& InCollection, int32 InBone, const FTransform& InToCollection, TArray<FFaceSample>& Out);

	/** The Voronoi site whose cell a piece came from. */
	struct FPieceSite
	{
		/** Into FPCGUtilsFractureCutRecord::Diagrams. INDEX_NONE when the piece belongs to no site. */
		int32 Diagram = INDEX_NONE;
		int32 Site = INDEX_NONE;
		double Distance = 0.0;
		/** The area-weighted centre of the piece's surface, in the collection's space. */
		FVector Center = FVector::ZeroVector;
	};

	/**
	 * Finds the site of every bone from InFirstNewBone on.
	 *
	 * A Voronoi cell is convex and the whole piece lies in it, so the centre of the piece's surface does too, whatever
	 * the shape of the source: the nearest site is the cell's. That holds after grout shrinks the cell and after its
	 * islands are split. Surface noise moves faces out of the cell, so only a piece about as small as the noise
	 * amplitude can be given a neighbour's site.
	 *
	 * @param bInSkipGrout  The cut itself left grout, which is outside every cell; it gets no site.
	 */
	void FindSites(const FGeometryCollection& InCollection, int32 InFirstNewBone, const FPCGUtilsFractureCutRecord& InCut,
		bool bInSkipGrout, TArray<FPieceSite>& Out);
}
