// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessOperation.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"

#include "PCGUtilsDynMeshProcessBuilderFactory.generated.h"

class UPCGUtilsDynMeshSelectionFactoryData;

/**
 * What a process decorator hands the next node of a Builder chain as its active selection.
 *
 * The rule is parity: realising at the end must give the same mesh as realising first and running the same nodes on
 * the mesh. On a realised mesh a process node's main output is the bare mesh, or a DynMesh Selection when Output
 * Selection Data is on, so the next node starts from the whole mesh unless that selection was emitted. A Builder chain
 * therefore hands on exactly that and nothing else.
 */
enum class EPCGUtilsDynMeshBuilderSelectionHandoff : uint8
{
	/** Hand on no selection: the next node starts from the whole mesh. Output Selection Data off (the default). */
	None,

	/** Hand on what the immediate node would emit on its Out pin with Output Selection Data on. */
	OutputSelectionData,

	/**
	 * Before FPCGUtilsCustomVersion::BuilderSelectionParity: hand on the operation's result faces (Replace) or the
	 * selection it was restricted to (Preserve), whatever Output Selection Data says. Kept only for nodes saved before
	 * then (Pass Selection On In Builders). It made a Builder chain differ from the same nodes on a realised mesh.
	 */
	Legacy
};

/**
 * The generic unary Builder decorator: one child Builder expression, one reusable process operation, an
 * optional Selector, and the captured generic selection policy of the process node that authored it.
 *
 * Emitted by FPCGUtilsDynMeshProcessBaseElement when a migrated process receives a Builder on its main input.
 * The process node itself does no geometry work at that point - it only captures its own configuration.
 *
 * ARCHITECTURE NOTES for future maintainers:
 *
 * - `Operation` is a native immutable object rather than a UObject. It captures no live `FPCGContext*` (which would
 *   be stale by evaluation time), and the engine objects it holds (which GC cannot see in a native object) are the
 *   ones it reports in GatherReferencedObjects, kept alive by OperationObjects here. Factory data declares
 *   `CanBeSerialized() == false`, so nothing ever tries to persist it either.
 * - Evaluation must not read the *materializer's* settings. Everything the decorator needs - Policy,
 *   Operation, Selector - was captured while the authoring node executed.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Builders")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshProcessBuilderFactoryData : public UPCGUtilsDynMeshBuilderFactoryData
{
	GENERATED_BODY()

public:
	/** The Builder expression this decorator wraps. */
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> ChildBuilder;

	/**
	 * Optional reference Builder (eg DynMesh | Mirror's Mirror Object). Evaluated for the same seed as ChildBuilder and
	 * handed to the operation read-only as Invocation.ReferenceMeshData / ReferenceBuilderFrame; never emitted.
	 */
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData> ReferenceBuilder;

	/** Optional Selector captured from the authoring node's Selector pin. */
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData> Selector;

	/**
	 * The authoring node's inline Selectors (UPCGUtilsDynMeshProcessBaseSettings::CreateInlineSelectors), captured
	 * while it executed and ANDed with the child's selection and Selector at realisation. Also data dependencies.
	 */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors;

	/** The reusable geometry algorithm, fully configured by the authoring node. */
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation;

	/** The engine objects Operation holds (Set Material's materials), kept alive with this Builder. */
	UPROPERTY()
	TArray<TObjectPtr<const UObject>> OperationObjects;

	/** The authoring node's generic selection behaviour, captured so it is never rediscovered from a context. */
	FPCGUtilsDynMeshProcessSelectionPolicy Policy;

	/** What this node hands the next node of the chain as its active selection. Captured from the authoring node. */
	EPCGUtilsDynMeshBuilderSelectionHandoff SelectionHandoff = EPCGUtilsDynMeshBuilderSelectionHandoff::None;

	/** CRC of the authoring node's configuration, folded into this decorator's cache identity. */
	UPROPERTY()
	uint32 OperationConfigCrc = 0;

	/** Node title of the authoring process, used only to make deferred-evaluation errors identifiable. */
	UPROPERTY()
	FName ProcessLabel;

	/** The child's: the operation changes its mesh, not how it is placed. None with a reference Builder to line up with. */
	virtual bool GetCarriedFitting(FPCGUtilsFittingDetails& OutFitting) const override
	{
		return ChildBuilder && !ReferenceBuilder && ChildBuilder->GetCarriedFitting(OutFitting);
	}

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
