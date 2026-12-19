// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshOptimizationSettings.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Selections/GeometrySelection.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"


class UPCGDynamicMeshData;
enum class EPCGUtilsDynMeshTransformSpace : uint8;
namespace UE::Geometry { class FDynamicMesh3; }
class UPCGDynamicMeshSelectionData;
struct FPCGContext;
class UPCGData;
struct FPCGUtilsDynMeshProcessOutcome;
struct FPCGUtilsDynMeshBuildContext;
class FPCGUtilsDynMeshBuilderOperation;

namespace PCGUtilsDynMeshProcess
{
	/** Maps the user-facing Selector evaluation domain onto the Geometry element type it means. */
	PCGKITCHENDYNMESH_API UE::Geometry::EGeometryElementType ToGeometryElementType(
		EPCGUtilsDynMeshSelectionElementType Domain);
}

/**
 * Immutable snapshot of the generic selection behaviour a process needs at evaluation time.
 *
 * Deferred evaluation happens from a *materializer's* context, where the original process node's settings are
 * unreachable. Everything the shared resolver needs is therefore captured here while the process node itself
 * is executing, rather than rediscovered later.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessSelectionPolicy
{
	/** The operation cannot run without a selection (materialized Selection data or a connected Selector). */
	bool bRequiresSelection = false;

	/** The operation only accepts selections in one element domain; incoming selections are converted to it. */
	bool bRequiresSpecificDomain = false;
	UE::Geometry::EGeometryElementType RequiredDomain = UE::Geometry::EGeometryElementType::Face;

	/**
	 * With bRequiresSpecificDomain: the operation takes triangles or vertices, whichever the selection is about. A face
	 * rule (or triangle selection) is resolved per triangle, a vertex or edge one per vertex, and one that says nothing in
	 * RequiredDomain. The Selector decides when there is one, otherwise the incoming selection.
	 */
	bool bUseSelectionOwnDomain = false;

	/** Inclusive (any incident element) vs restrictive (all incident elements) domain conversion. */
	bool bAllowPartialDomainInclusion = true;

	/** Domain a connected Selector is evaluated in when the operation requires no specific domain. */
	EPCGUtilsDynMeshSelectionElementType SelectorEvaluationDomain =
		EPCGUtilsDynMeshSelectionElementType::Triangle;
};

/**
 * What a process did to the selection it ran on. Read by FPCGUtilsDynMeshProcessFunctions::BuildOutputSelection,
 * which decides what the node emits with Output Selection Data on, both on its immediate Out pin and to the next node
 * of a Builder chain. With Output Selection Data off neither mode hands a selection on (EPCGUtilsDynMeshBuilderSelectionHandoff);
 * the result faces reach the next node through the Result Selector instead.
 */
enum class EPCGUtilsDynMeshProcessSelectionOutcome : uint8
{
	/** Topology preserving: the effective selection that entered the operation is still valid afterwards. */
	Preserve,

	/** The operation invalidated the incoming selection (elements deleted/renumbered) and produced none. */
	Clear,

	/** The operation produced its own selection; see FPCGUtilsDynMeshProcessOutcome::NewSelectionData. */
	Replace
};

/** Everything a process operation is handed when it runs, in either execution mode. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessInvocation
{
	/**
	 * The evaluation context: object allocation, logging, and engine calls needing an execution context.
	 *
	 * ARCHITECTURE WARNING: in deferred mode this belongs to the *materializer*, not to the node that authored
	 * the operation. Never call `Context->GetInputSettings<...>()` from inside an operation - all settings an
	 * operation needs must be captured into it while its own PCG node was executing.
	 */
	FPCGContext* Context = nullptr;

	/** The mesh to operate on. Owned by the caller and safe to mutate in place. */
	UPCGDynamicMeshData* MeshData = nullptr;

	/** Previous successful step in a sequential operand fold; null outside that executor. */
	const FPCGUtilsDynMeshProcessOutcome* PreviousOperandOutcome = nullptr;
	/** Last application in this result's fold; companion data may reference the final mesh without a snapshot. */
	bool bLastOperand = true;
	/**
	 * A sequential operand fold's second or later application, in either mode: the mesh already carries what the earlier
	 * applications of this same node wrote (a region layer, say), and the operation adds to it instead of replacing it.
	 */
	bool bContinuesFold = false;

	/**
	 * True when a Builder decorator runs the operation while a Builder chain is realised; false on the node's own
	 * concrete inputs. Companion data (auxiliary outputs) is ignored in deferred mode, so an operation whose outputs
	 * describe the mesh must record them on the mesh itself there.
	 */
	bool bDeferred = false;

	/** Read-only second mesh supplied by an operand process. Null for unary processes. */
	const UPCGDynamicMeshData* OperandMeshData = nullptr;

	/**
	 * The effective selection (incoming selection intersected with any Selector, converted to the operation's
	 * required domain), or null for a whole-mesh application.
	 */
	const UPCGDynamicMeshSelectionData* SelectionData = nullptr;

	/**
	 * The data MeshData was derived from, for operations that need to read attributes the working copy does
	 * not carry (a Data-domain attribute, say).
	 *
	 * CAUTION: this is only distinct from MeshData in immediate mode. In deferred mode the Builder subtree's
	 * result *is* the source, so the two alias. An operation must therefore never rely on reading unmodified
	 * geometry through this pointer while writing to MeshData - snapshot what it needs first.
	 */
	const UPCGDynamicMeshData* SourceMeshData = nullptr;

	/** Ordinal and count of concrete inputs being processed by the immediate node invocation. */
	int32 InputIndex = 0;
	int32 InputCount = 1;

	/**
	 * The Builder frame of the subtree being decorated - where its content was placed. Only set in deferred
	 * mode; concrete PCG data carries no such record, so an operation that offers a builder-local mode needs
	 * a documented fallback for immediate execution.
	 */
	bool bHasBuilderFrame = false;
	FTransform BuilderFrame = FTransform::Identity;

	/**
	 * Deferred mode only: the realised result of the decorator's optional reference Builder, evaluated for the same
	 * seed (see UPCGUtilsDynMeshProcessBuilderFactoryData::ReferenceBuilder). Read-only; null when there is none.
	 */
	const UPCGDynamicMeshData* ReferenceMeshData = nullptr;
	bool bHasReferenceBuilderFrame = false;

	/**
	 * Set by ExecuteOnIslands: MeshData is one island of the input, and Execute is one of several calls for this
	 * input. An operation that sums something up for the user (a count of skipped edges, "nothing was changed") must
	 * not log it from such a call: it puts it in the outcome's IslandReport, and logs once in LogIslandReport.
	 */
	bool bIsIsland = false;
	/** With bIsIsland: which of this input's island runs this is, from 0. */
	int32 IslandIndex = 0;

	/**
	 * True on the one run per input that should log a message which would be the same for every island (a setting
	 * that has no effect, a missing attribute). Always true when the mesh is not split.
	 */
	bool LogsSharedMessages() const { return !bIsIsland || IslandIndex == 0; }
	FTransform ReferenceBuilderFrame = FTransform::Identity;

	/**
	 * Deferred mode only: the seed context the chain is being realised for, and the decorated subtree's operation, so an
	 * operation can realise its own input again for another context and compare (DynMesh | Apply Points By Vertex ID
	 * compares the subtree at this seed with the subtree as authored). Null in immediate mode. The subtree is rebuilt into
	 * new private meshes; nothing here may be mutated.
	 */
	const FPCGUtilsDynMeshBuildContext* BuildContext = nullptr;
	const FPCGUtilsDynMeshBuilderOperation* ChildBuilderOperation = nullptr;

	/**
	 * The frame of Space in this mesh's coordinates: the one answer DynMesh | Array, DynMesh | Mirror and the modifier
	 * nodes share. World: the inverse of the mesh's actor transform. Builder Local: the Builder frame, or DynMesh Local
	 * when there is none. DynMesh Local: the centre of the mesh's bounds (of BoundsMesh when given, for a node that
	 * works on a region; of MeshData otherwise). Actor Local: identity.
	 */
	FTransform ResolveSpaceFrame(EPCGUtilsDynMeshTransformSpace Space, const UE::Geometry::FDynamicMesh3* BoundsMesh = nullptr) const;
};

/**
 * One additional DynMesh result an operation wants emitted on a named output pin, alongside the primary result.
 * Deliberately carries no operation-specific semantics: the producing operation picks the pin label and the data.
 * The immediate executors route each entry as tagged data on Pin, inheriting the primary output's tags. Deferred
 * Builder chains have a single-mesh result contract and never carry these - an operation that produces auxiliary
 * meshes must not advertise deferred Builder support.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshAuxiliaryMeshOutput
{
	FName Pin = NAME_None;
	UPCGDynamicMeshData* MeshData = nullptr;
};

/** Tagged companion data for an immediate result. Deferred Builders cannot emit companion data. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshAuxiliaryDataOutput
{
	FName Pin = NAME_None;
	const UPCGData* Data = nullptr;
	TSet<FString> Tags;
};

/**
 * What an operation would tell the user about one run, kept as numbers so the runs on a mesh's islands can be added
 * up and reported once for the input. Derive, fill it in Execute when Invocation.bIsIsland, and log it in the
 * operation's LogIslandReport.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshIslandReport
{
	virtual ~FPCGUtilsDynMeshIslandReport() = default;
	/** Adds Other (the same derived type, from another island of the same input) into this. */
	virtual void Merge(const FPCGUtilsDynMeshIslandReport& Other) = 0;
};

/** How the operation left the active selection. Defaults to the topology-preserving answer. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessOutcome
{
	/** Only on island runs (Invocation.bIsIsland): this run's part of the per-input summary. */
	TSharedPtr<FPCGUtilsDynMeshIslandReport> IslandReport;

	EPCGUtilsDynMeshProcessSelectionOutcome SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;

	/** Only read when SelectionOutcome is Replace. Must reference the invocation's MeshData. */
	const UPCGDynamicMeshSelectionData* NewSelectionData = nullptr;

	/**
	 * Extra DynMesh results to emit next to the primary one, each on its own named pin. Empty for the common
	 * single-output case. Entries with no Pin or no MeshData are skipped by the executor.
	 */
	TArray<FPCGUtilsDynMeshAuxiliaryMeshOutput> AuxiliaryMeshOutputs;

	/** Companion data from the final operand step, inheriting the final result tags plus each entry's tags. */
	TArray<FPCGUtilsDynMeshAuxiliaryDataOutput> AuxiliaryDataOutputs;

	/**
	 * A transform the operation applied to the geometry *as a whole*, reported so the Builder frame keeps
	 * following the content it describes.
	 *
	 * Leave at identity for anything that deforms in place (smoothing, warping, remeshing) rather than
	 * relocating the shape, and for anything that only moved part of the mesh - a partial transform says
	 * nothing about where the subtree as a whole now sits.
	 */
	FTransform GeometryTransform = FTransform::Identity;
};

/**
 * A reusable geometry algorithm, separated from PCG element execution.
 *
 * One instance is created by the process node while *that node* is executing, capturing every setting the
 * algorithm needs. The same instance then services both execution modes:
 *
 *   Immediate: the process element runs it against the realized input mesh.
 *   Deferred:  a Builder decorator stores it and runs it when the chain is materialized for a seed.
 *
 * Implementations must be immutable and free of per-evaluation state: one operation is evaluated for every
 * seed a materializer realizes, and the same Builder expression may be consumed by several materializers.
 * Never capture a live `FPCGContext*`: it would be stale. An engine object held here is invisible to GC, so report it in
 * GatherReferencedObjects. Never hold an asset by TStrongObjectPtr: a Builder can outlive the node's execution by hours,
 * and the Material Editor cannot replace a material that has counted references.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessOperation
	: public TSharedFromThis<FPCGUtilsDynMeshProcessOperation>
{
public:
	virtual ~FPCGUtilsDynMeshProcessOperation() = default;

	/**
	 * Whether several invocations of this operation may run at the same time, on different meshes. True by
	 * default: an operation is immutable and each invocation owns its mesh. Return false when the operation keeps
	 * per-execution state shared across inputs, or when its settings make it depend on other inputs. A node whose
	 * whole class must stay serial overrides UPCGUtilsDynMeshProcessBaseSettings::SupportsParallelInputs() instead.
	 * Code reachable from Execute must allocate with PCGUtilsAsyncObjects::NewObject (Helpers/PCGUtilsParallelInputs.h).
	 */
	virtual bool SupportsParallelExecute() const { return true; }

	/**
	 * Adds to a deferred Builder decorator's cache identity what the operation captured from the authoring context
	 * rather than from its settings (the context seed, which folds in the PCG component's seed). The settings themselves
	 * are already added by UPCGUtilsDynMeshProcessBaseSettings::AddProcessOperationToCrc. Default: nothing.
	 */
	virtual void AddToConfigCrc(FArchive& Ar) const {}

	/**
	 * The engine objects (assets) the operation holds. A deferred Builder keeps them alive for as long as it exists.
	 * Data from input pins is not listed here; see GatherDeferredBuilderDependencies. Default: none.
	 */
	virtual void GatherReferencedObjects(TArray<const UObject*>& OutObjects) const {}

	/**
	 * Per-vertex amounts (Vertex Scale), for nodes that opt in with UPCGUtilsDynMeshProcessBaseSettings::
	 * GetVertexScaleModifier(). Resolved once by the process base on the game thread, right after CreateProcessOperation
	 * (CreateResolvedProcessOperation): settings validated, external curve loaded, Painter pin read. Disabled (and never
	 * read) on every other node, and on an operation made by calling CreateProcessOperation directly.
	 */
	PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleResolved VertexScale;

	/** True when Vertex Scale is on for this execution: the operation should evaluate it for the vertices it moves. */
	bool IsVertexScaleEnabled() const { return VertexScale.IsEnabled(); }

	/**
	 * Any thread, once per invocation: evaluates Vertex Scale for exactly VertexIDs (every vertex when null) of Mesh, the
	 * unmodified geometry whose vertex IDs the operation uses, paired as the invocation's input. Call it before changing the
	 * mesh. Disabled: returns true with empty values (Apply gives the amount unchanged). Logs a failure on the graph,
	 * prefixed with the input index, and returns false.
	 */
	bool EvaluateVertexScale(const FPCGUtilsDynMeshProcessInvocation& Invocation, const UE::Geometry::FDynamicMesh3& Mesh,
		const TArray<int32>* VertexIDs, PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues& OutValues) const;

	/**
	 * The node's Optimizations, for nodes that opt in with UPCGUtilsDynMeshProcessBaseSettings::GetOptimizationSettings().
	 * Captured by the process base right after CreateProcessOperation; disabled on every other node.
	 */
	FPCGUtilsDynMeshIslandOptions IslandOptions;

	/**
	 * Whether ExecuteOnIslands may run this operation on each island of the mesh on its own, in its current settings.
	 * False by default. Return true only when the result on a mesh is exactly the results on its islands put together:
	 * nothing the operation does may depend on the rest of the mesh (whole-mesh bounds or pivots, one value shared by
	 * every result face, per-vertex inputs addressed by the input's vertex IDs). Auxiliary outputs and a reported
	 * GeometryTransform are not carried. An operation that leaves the topology alone keeps every element ID, so its
	 * Preserve outcome holds; one that changes it gets new IDs on the islands it processed and must report Replace or
	 * Clear.
	 */
	virtual bool SupportsIslandExecute() const { return false; }

	/** Logs, once for the input, the summary merged from every island's IslandReport. Invocation is the whole input's. */
	virtual void LogIslandReport(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& Report) const {}

	/**
	 * What the executors call instead of Execute. With IslandOptions off it is Execute. Otherwise it enforces the
	 * island vertex limit and, when the mesh has more than one island and SupportsIslandExecute allows, runs Execute
	 * once per island that has something selected (every island without a selection), in parallel, and joins the
	 * results back into the invocation's mesh. See Docs/PCGUtilsDynMesh/IslandProcessing.md.
	 */
	bool ExecuteOnIslands(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const;

	/** Runs the algorithm. Returns false (already logged) to discard this input/seed. */
	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const = 0;
};
