// Copyright Max Harris

// Builder parity harness: runs one chain of DynMesh process nodes two ways and compares the meshes.
//
//   As a Builder:   Leaf -> node 1 -> node 2 -> ... -> Realize Builders   (one deferred chain, realised at the end)
//   Realised first: Leaf -> Realize Builders -> node 1 -> node 2 -> ...   (the same nodes run on the mesh)
//
// Both must give the same mesh for every seed: same triangles at the same positions, the same open edges, the same
// PolyGroup partition, and the same faces in every Result selection a step emits. Each step's Selector is wired
// the same way in both runs: a fixed Selector, or the Result pin of an earlier step of that same run.
//
// Reuse it from any test in this module: build the steps, call Run, and assert Report.Matches().

#pragma once

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

class UPCGUtilsDynMeshBuilderFactoryData;
class UPCGUtilsDynMeshProcessBaseSettings;
class UPCGUtilsDynMeshSelectionFactoryData;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGUtilsDynMeshBuilderParity
{
	/** One process node in the chain, with what is wired into its Selector pin. */
	struct FStep
	{
		UPCGUtilsDynMeshProcessBaseSettings* Settings = nullptr;

		/** A fixed Selector on the Selector pin (null for none). Ignored when SelectorFromResultOfStep is set. */
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;

		/** Index of an earlier step whose Result pin feeds this step's Selector pin, in each run separately. */
		int32 SelectorFromResultOfStep = INDEX_NONE;

		/** For messages. Defaults to the node class and its Selector. */
		FString Label;
	};

	struct FOptions
	{
		/** Seed point transforms. Empty: DefaultSeeds(). */
		TArray<FTransform> SeedTransforms;
		/** Every seed point's local bounds. */
		FBox SeedBounds = FBox(FVector(-50.0), FVector(50.0));
		/** Position tolerance, in mesh units. */
		double Tolerance = 1.e-3;
		/**
		 * Also realise the Builder chain for all seeds from one Seeds dataset (one Realize Builders call evaluating
		 * every seed in turn) and require each seed's mesh to equal the one realised on its own. Catches state shared
		 * between seeds of one realisation.
		 */
		bool bCheckSharedSeedRealize = true;
	};

	/** Identity; moved and turned; moved, turned on every axis and non-uniformly scaled. */
	TArray<FTransform> DefaultSeeds();

	struct FSeedResult
	{
		bool bBuilderProduced = false;
		bool bImmediateProduced = false;
		int32 BuilderTriangles = 0;
		int32 ImmediateTriangles = 0;
		/**
		 * The chain failed for this seed both ways (each logged why): Realize Builders emitted an empty mesh, keeping one
		 * output per seed, where the realised node emitted nothing. Counts as a match (no geometry either way).
		 */
		bool bFailedSeedEmittedEmpty = false;
		/** Both meshes have the same vertices and triangles at the same element IDs (not required for a match). */
		bool bSameElementOrder = false;
		TArray<FString> Differences;
	};

	struct FReport
	{
		FString Chain;
		TArray<FSeedResult> Seeds;
		/** Harness-level problems: a step emitted nothing on its Result pin when asked to feed it forward, etc. */
		TArray<FString> Notes;

		/** Every seed produced the same thing both ways (including nothing both ways). */
		bool Matches() const;
		/** Neither run produced a mesh for any seed (the chain is not valid for this input; nothing compared). */
		bool BothEmpty() const;
		/** One line per differing seed, or "match". */
		FString Summary() const;
	};

	/**
	 * Runs only the Builder half: every step's node on the Builder, in order, as the graph would. Returns the final
	 * Builder (null if a step emitted none). OutResultSelectors, if given, receives each step's Result pin (or null).
	 */
	const UPCGUtilsDynMeshBuilderFactoryData* BuildChain(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps,
		TArray<const UPCGUtilsDynMeshSelectionFactoryData*>* OutResultSelectors = nullptr);

	/** Runs the chain both ways for every seed and compares. Logs nothing itself. */
	FReport Run(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps, const FOptions& Options = FOptions());

	/**
	 * Compares two meshes in the same frame without relying on element IDs: vertex and triangle counts, open edge
	 * count, each triangle matched by its corner positions (winding kept), and the PolyGroup partition of the
	 * matched triangles. Returns true when equal; otherwise appends a reason per failed check.
	 */
	bool CompareMeshes(const UE::Geometry::FDynamicMesh3& A, const UE::Geometry::FDynamicMesh3& B, double Tolerance,
		TArray<FString>& OutDifferences);

	/** "Bevel Edges [By Normal]"-style label. */
	FString DescribeStep(const FStep& Step);
}

#endif
