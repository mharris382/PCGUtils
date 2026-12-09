// Copyright Max Harris

// Builder parity harness: runs one chain of DynMesh process nodes two ways and compares the meshes.
//
//   As a Builder:   Leaf -> node 1 -> node 2 -> ... -> Realize Builders   (one deferred chain, realised at the end)
//   Realised first: Leaf -> Realize Builders -> node 1 -> node 2 -> ...   (the same nodes run on the mesh)
//
// With FOptions::bNoSeeds both Realize Builders run in No Seeds mode (FOptions::Space, FOptions::ExecutionSource for the
// actor) and there is one implicit seed: the seedless chain must equal the chain run on the seedless-realised leaf.
//
// Both must give the same mesh for every seed: same triangles at the same positions, the same open edges, the same
// PolyGroup partition, and the same faces in every Result selection a step emits. Each step's Selector is wired
// the same way in both runs: a fixed Selector, or the Result pin of an earlier step of that same run.
//
// Reuse it from any test in this module or one that depends on it (the Painter module's tests do): build the steps,
// call Run, and assert Report.Matches(). Exported only in builds with dev automation tests.

#pragma once

#include "CoreMinimal.h"
#include "PCGData.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

class UPCGUtilsDynMeshBuilderFactoryData;
class UPCGSettings;
class UPCGUtilsDynMeshProcessBaseSettings;
class UPCGUtilsDynMeshSelectionFactoryData;
class UPCGComponent;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGUtilsDynMeshBuilderParity
{
	/**
	 * One node in the chain, with what is wired into its Selector pin. Usually a DynMesh process; any node whose main
	 * input takes DynMesh and a Builder works (DynMesh | Realize Selection, whose Selector pin is its Selectors pin).
	 */
	struct FStep
	{
		UPCGSettings* Settings = nullptr;

		/** A fixed Selector on the node's first Selector-typed input pin (null for none). Ignored when SelectorFromResultOfStep is set. */
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;

		/** Index of an earlier step whose Result pin feeds this step's Selector pin, in each run separately. */
		int32 SelectorFromResultOfStep = INDEX_NONE;
		/** With SelectorFromResultOfStep: the earlier step's output pin to take it from instead of Result (eg Selector). */
		FName SelectorSourcePin = NAME_None;
		/** With SelectorFromResultOfStep: only a Selector carrying this tag (eg Cut). Empty: the first one. */
		FString SelectorSourceTag;

		/** More inputs, the same in both runs, each with its Pin set (a Painter on Paint Vertex Color's Painter pin, say). */
		TArray<FPCGTaggedData> ExtraInputs;

		/**
		 * Builder inputs on other pins (a Boolean's operand, say), each with its Pin set: given as they are to the Builder
		 * run, and realised for every seed (in seed order) for the realised-first run, so each seed meets its own copy.
		 */
		TArray<FPCGTaggedData> ExtraBuilderInputs;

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
		/** Also compare the colour of every corner of the matched triangles (colour overlay, else vertex colours). */
		bool bCompareVertexColors = false;
		/**
		 * Selection Outputs to compare: for every step, each Selector it emits on SelectorOutputPin carrying one of these
		 * tags is evaluated on the final mesh of both runs in the Vertex, Edge and Face domains, and the elements must
		 * match by position (so a Transform after the step is included).
		 */
		TArray<FString> CompareSelectorOutputTags;
		FName SelectorOutputPin = TEXT("Selector");

		/**
		 * Realise both runs with Realize Builders in No Seeds mode instead of on seed points: one implicit seed (the report
		 * has one seed entry), SeedTransforms, SeedBounds and bCheckSharedSeedRealize are ignored.
		 */
		bool bNoSeeds = false;
		/** No Seeds: where the Builder origin lands. */
		EPCGUtilsDynMeshBuilderSpace Space = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
		/**
		 * The PCG component every node and both realisations run for (its owner is the target actor), or null for none.
		 * Space World and any step that converts to or from the actor's frame need one.
		 */
		UPCGComponent* ExecutionSource = nullptr;
	};

	/** Identity; moved and turned; moved, turned on every axis and non-uniformly scaled. */
	PCGUTILSDYNMESH_API TArray<FTransform> DefaultSeeds();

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
		/** Elements each compared Selection Output selected on the Builder's mesh, keyed "step N Tag Domain". */
		TMap<FString, int32> SelectedCounts;
	};

	struct PCGUTILSDYNMESH_API FReport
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
	PCGUTILSDYNMESH_API const UPCGUtilsDynMeshBuilderFactoryData* BuildChain(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps,
		TArray<const UPCGUtilsDynMeshSelectionFactoryData*>* OutResultSelectors = nullptr, UPCGComponent* ExecutionSource = nullptr);

	/**
	 * Realize Builders in No Seeds mode on one Builder, as the node runs it (Per Seed, ExecutionSource's actor as the
	 * target actor). Returns the one mesh it emits, or null.
	 */
	PCGUTILSDYNMESH_API const class UPCGDynamicMeshData* RealizeWithoutSeeds(const UPCGUtilsDynMeshBuilderFactoryData* Builder,
		EPCGUtilsDynMeshBuilderSpace Space, UPCGComponent* ExecutionSource = nullptr);

	/** Runs one node once, every MainInputs entry on its DynMesh input pin, ExtraInputs as given. Returns its output. */
	PCGUTILSDYNMESH_API FPCGDataCollection RunNode(UPCGSettings* Settings, const TArray<FPCGTaggedData>& MainInputs,
		const TArray<FPCGTaggedData>& ExtraInputs = {}, UPCGComponent* ExecutionSource = nullptr);

	/** Runs the chain both ways for every seed and compares. Logs nothing itself. */
	PCGUTILSDYNMESH_API FReport Run(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps, const FOptions& Options = FOptions());

	/**
	 * Compares two meshes in the same frame without relying on element IDs: vertex and triangle counts, open edge
	 * count, each triangle matched by its corner positions (winding kept), and the PolyGroup partition of the
	 * matched triangles. Returns true when equal; otherwise appends a reason per failed check.
	 */
	PCGUTILSDYNMESH_API bool CompareMeshes(const UE::Geometry::FDynamicMesh3& A, const UE::Geometry::FDynamicMesh3& B, double Tolerance,
		TArray<FString>& OutDifferences);

	/** "Bevel Edges [By Normal]"-style label. */
	PCGUTILSDYNMESH_API FString DescribeStep(const FStep& Step);
}

#endif
