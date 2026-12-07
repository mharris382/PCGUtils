// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"

/**
 * Serialization version for PCGUtils settings objects. Settings bases call Ar.UsingCustomVersion(GUID) in
 * Serialize, and PostLoad compares GetLinkerCustomVersion(GUID) against an entry here to decide whether a
 * one-off data migration still has to run. Append entries; never reorder or remove them.
 */
struct PCGUTILSCORE_API FPCGUtilsCustomVersion
{
	enum Type : int32
	{
		/** Assets saved before PCGUtils recorded a version. */
		BeforeCustomVersionWasAdded = 0,

		/** Constant settings became Constant-or-Attribute input shorthands (Extrude Faces' Distance first). */
		InputShorthands,

		/** Extrude To Paths gained By Shape matching as its default; older nodes keep By Vertex ID. */
		ExtrudeToPathsByShape,

		/** Extrude Faces' Direction Mode moved to a PCGUtils enum that adds Per Face Normal. */
		ExtrudePerFaceNormal,

		/** Get Actor Bake Save Parameters gained Save Parameters Source; older nodes keep Bake Settings Required. */
		SaveParametersSource,

		/** Extrude Along Path gained Corner Mode with Mitre as its default; older nodes keep Legacy. */
		ExtrudeAlongPathMitre,

		/**
		 * Inside a Builder chain a DynMesh process hands the next node only what it would emit on a realised mesh (its
		 * selection only with Output Selection Data on). Older Builder-capable process nodes keep handing on their result
		 * faces or the selection they were restricted to (Pass Selection On In Builders).
		 */
		BuilderSelectionParity,

		/**
		 * Planar Cut's and Boolean's Selection Outputs read a region layer the node writes on the mesh, so they work in
		 * Builder chains and after moves. Older nodes with Output Selectors on keep their snapshot selectors on realised
		 * meshes (Snapshot Selection Outputs (Legacy)).
		 */
		RegionLayerSelectionOutputs,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	static const FGuid GUID;

private:
	FPCGUtilsCustomVersion() = delete;
};
