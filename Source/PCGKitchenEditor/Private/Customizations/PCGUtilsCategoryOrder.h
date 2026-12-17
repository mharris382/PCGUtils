// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

class IDetailLayoutBuilder;

/**
 * Details panel layout shared by every PCGUtils node (2026-12-12):
 *   - Space (Convert To Local Space) is the first header, above Settings, on nodes that relate world-space points or
 *     paths to local-space meshes; it is hidden on every other node (2026-12-15).
 *   - Selections is the second header, straight after Settings. It holds everything about selections: the node's
 *     Selection Outputs, the Selector Domain, and under Advanced, Require Selection and the Result options.
 *   - Bone Attributes, on fracture operations, is straight after Settings (2026-12-16).
 *   - Mesh Stats is a header of its own below Debug, because it is rarely used. On DynMesh | Properties, whose whole job
 *     is mesh stats, it stays straight after Settings (and Selections).
 * Categories a node does not have are skipped. Safe to call more than once for one panel.
 */
namespace PCGUtilsCategoryOrder
{
	inline const FName SettingsCategory = TEXT("Settings");
	/** The Bones attributes a fracture operation writes: straight after Settings. */
	inline const FName BoneAttributesCategory = TEXT("Bone Attributes");
	inline const FName SelectionsCategory = TEXT("Selections");
	inline const FName MeshStatsCategory = TEXT("Mesh Stats");
	/** The island and vertex limit settings of nodes that can get heavy: straight after Selections. */
	inline const FName OptimizationsCategory = TEXT("Optimizations");
	inline const FName DebugCategory = TEXT("Debug");
	/** Convert To Local Space (UPCGUtilsSettingsBase): the first header, above Settings, on nodes that use it. */
	inline const FName SpaceCategory = TEXT("Space");

	/** Orders the categories (see above). */
	void Apply(IDetailLayoutBuilder& DetailBuilder);

	/**
	 * Orders the rows inside Selections: the node's Selection Outputs first (as the node declares them), then Selected,
	 * then every other row. HiddenProperty, when not None, is left out (the Selector Domain on a node that needs one
	 * element type).
	 */
	void ArrangeSelections(IDetailLayoutBuilder& DetailBuilder, FName HiddenProperty = NAME_None);
}
