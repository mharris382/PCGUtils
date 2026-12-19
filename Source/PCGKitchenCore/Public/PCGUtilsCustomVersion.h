// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"

/**
 * Serialization version for PCGUtils settings objects. Settings bases call Ar.UsingCustomVersion(GUID) in
 * Serialize, and PostLoad compares GetLinkerCustomVersion(GUID) against an entry here to decide whether a
 * one-off data migration still has to run. Append entries; never reorder or remove them.
 */
struct PCGKITCHENCORE_API FPCGUtilsCustomVersion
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

		/**
		 * The Star's Per Face PolyGroup mode gives each wall column its own group (all walls shared group 0 before), so
		 * PolyGroup edges separate the walls. Older Stars keep the shared wall group (Shared Wall PolyGroup (Legacy)).
		 */
		StarWallColumnGroups,

		/**
		 * Assign Result PolyGroup / Output Result Selector write only the named result layer and leave the default
		 * PolyGroups alone. Older topology nodes with either on keep putting the result faces into one fresh default
		 * group (Result Faces Share One PolyGroup).
		 */
		ResultKeepsDefaultGroups,

		/**
		 * Get Static Mesh Data's Output Mode (Points or DynMesh on one "Out" pin) became two independent switches with
		 * their own pins (Points, DynMesh). Older nodes get the switch matching their mode and their "Out" wires move to
		 * the matching pin.
		 */
		GetStaticMeshDataOutputSwitches,

		/**
		 * DynMesh process nodes gained the Selected output and topology nodes' Result output became on by default
		 * (2026-12-09). Older nodes load with both off, unless they saved Result on, so their pins do not change.
		 */
		SelectorOutputsOnByDefault,

		/**
		 * GC | Transform Bones gained Random Ranges mode as its default (2026-12-09). Older nodes load in From Points mode,
		 * so their Points pin and its wires stay.
		 */
		TransformBonesRandomRanges,

		/**
		 * Topology nodes' Variation Curve (IterationCurve) became an FPCGUtilsFloatCurveInput: an inline curve (default) or
		 * an overridable Curve Float asset (2026-12-09). Older saves hold a plain FRuntimeFloatCurve under the same name;
		 * FPCGUtilsFloatCurveInput::SerializeFromMismatchedTag converts it as it is read (keys into Local Curve, a set
		 * External Curve into Curve Asset with Use Local Curve off). The conversion lives in the struct because only there
		 * are the old bytes readable; this entry marks saves made in the new form, and gates nothing yet.
		 */
		FloatCurveInputs,

		/**
		 * DynMesh | Boolean matches InB to InA by its own rules (one result per InA; Union adds each InB to one InA) and
		 * ignores Mode (2026-12-09). Older nodes load with Pairing Mode (Legacy) on, keeping Mode's pairing except where it
		 * duplicated InA.
		 */
		BooleanOperandMatching,

		/**
		 * Get Static Mesh Data's Merge Behavior defaults to All (2026-12-09). Older nodes, which never wrote the old default
		 * None, load with None.
		 */
		GetStaticMeshDataMergeAll,

		/**
		 * Painter falloffs became FPCGUtilsCurveControls (2026-12-10). Painter | Distance's separate Exponent, Steepness
		 * and Falloff Curve properties are copied into its Falloff struct in PostLoad for older saves. (The Falloff enum
		 * itself, on every painter, and Axis Gradient's Curve asset convert in FPCGUtilsCurveControls::SerializeFromMismatchedTag.)
		 */
		CurveControls,

		/**
		 * DynMesh process nodes' Selected output became off by default, and so did Result on topology nodes whose result is
		 * not a meaningful new region (Subdivide) (2026-12-10). Nodes saved from SelectorOutputsOnByDefault up to this
		 * version never wrote the then-default "on", so they load with it on again and keep their pins.
		 */
		SelectorOutputsMeaningfulDefaults,

		/**
		 * Builders' Scale To Fit defaults to None (2026-12-10). Builder nodes saved before this never wrote the old default
		 * Uniform, so they load with Uniform and keep fitting their seeds.
		 */
		BuilderScaleToFitOffByDefault,

		/**
		 * Builder | Refit overrides only the fitting settings ticked on it (2026-12-11). Refit nodes saved before this
		 * replaced the whole fitting, so they load with every override on.
		 */
		RefitOptInOverrides,

		/**
		 * DynMesh | Array places copies with the shared inline transform (move, rotate, scale) (2026-12-11). Nodes saved
		 * before this carry their offset settings over unchanged.
		 */
		ArrayInlineTransform,

		/**
		 * DynMesh | To GC: Split Islands became one top-level toggle with its other settings grouped under it
		 * (2026-12-11). Nodes saved before this keep their saved values.
		 */
		GCSplitIslandsToggle,

		/**
		 * DynMesh | Bevel Edges: Filter By Face Angle is on by default (2026-12-11). Nodes saved before this never wrote
		 * the old default (off), so they load with it off.
		 */
		BevelFaceAngleFilterOnByDefault,

		/**
		 * DynMesh | Copy Builders applies each seed's scale to its bounds by default (2026-12-11). Nodes saved before
		 * this keep scaling the built mesh by the seed's scale.
		 */
		RealizeBuildersScaleToBounds,

		/**
		 * DynMesh | Extrude To Paths: Rebuild matching added and made the default (2026-12-11). Nodes saved before this
		 * never wrote the old default (By Shape), so they load as By Shape.
		 */
		ExtrudeToPathsRebuildDefault,

		/**
		 * DynMesh | Path To Mesh stores the mesh in the PCG target actor's local space by default (2026-12-11). Nodes
		 * saved before this never wrote the old default (off), so they load with it off.
		 */
		PathToMeshActorLocalByDefault,

		/**
		 * Bake Settings (2026-12-12): Group Label defaults to empty (was "DefaultGroup") and Save Folder Mode defaults
		 * to Local Folder. Bake Settings saved before this keep "DefaultGroup" and the Global Folder, so their baked
		 * assets keep their names and folders. Write Save Parameters saved before this maps Save Parameters Source,
		 * Default Save Path onto Check Actor Bake Settings, Require Actor Bake Settings and its own Bake Settings.
		 */
		BakeSettingsLocalFolderAndNoGroup,

		/**
		 * Select | From Vertex IDs / From Triangle IDs and Painter | By Vertex ID match points to meshes by Mesh ID
		 * (2026-12-13). Nodes saved before this load with Mesh ID Attribute None, so they keep using every point for
		 * every mesh (the Select nodes) or pairing datasets with meshes in order (the Painter).
		 */
		PointIDNodesMatchMeshID,

		/**
		 * DynMesh | Transform: Offset, Rotation and Scale are separate input shorthands and Pivot + Orientation replace
		 * Space (2026-12-14). Nodes saved before this have their Transform split into the three constants and their
		 * Space mapped to the Pivot and Orientation that give the same result.
		 */
		TransformDynMeshShorthands,

		/**
		 * Selector | By Painter's Threshold became a constant-or-attribute point shorthand (2026-12-14). Older saves hold
		 * a plain double under the same name; FPCGUtilsPointShorthandDouble::SerializeFromMismatchedTag loads it into the
		 * constant as it is read, and the override pin keeps the label Threshold. The conversion lives in the struct
		 * because only there are the old bytes readable; this entry marks saves made in the new form, and gates nothing.
		 */
		ByPainterThresholdShorthand,

		/**
		 * Builder | To DynMesh is a plain conversion without settings and gives one DynMesh per Builder (2026-12-18).
		 * Nodes saved before this keep merging all their Builders into one DynMesh unless they were set not to.
		 */
		FromBuilderOnePerBuilder,

		/**
		 * Copy Builders and Extrude Along Path place a Builder as a finished mesh with fitting settings (2026-12-18).
		 * Nodes saved before this keep running the whole Builder chain for every seed (Rerun Builder Chain (Legacy)).
		 */
		BuildersPlaceFinishedMesh,

		/**
		 * The gradient painters have separate relative distances (Start / End Distance Relative, Inner Radius / Radius
		 * Relative), used when Distances Relative To Bounds is on (2026-12-18). Nodes saved before this with it on have
		 * their distances copied into them.
		 */
		GradientRelativeDistances,

		/**
		 * Select | Triangles, Face Normal: the normal is the one triangles face along; it was the opposite (2026-12-18).
		 * Nodes saved before this have their Reference Normal negated, so they select the same triangles.
		 */
		SelectTrianglesFaceNormal,

		/**
		 * The gradient painters have one Origin Alignment along Axis instead of one per box axis, no Range Fit, and Start /
		 * End Distance are called Start / End Offset (2026-12-18). Nodes saved before this take the alignment of the box
		 * axis their Axis mostly follows; their Start and End Distance wires move to the offsets.
		 */
		GradientSingleAlignment,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	static const FGuid GUID;

private:
	FPCGUtilsCustomVersion() = delete;
};
