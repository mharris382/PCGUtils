// Copyright Max Harris
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Factories/PCGUtilsDynMeshFactoryData.h"
#include "Factories/PCGUtilsDynMeshOperation.h"

#include "PCGUtilsDynMeshBuilderFactory.generated.h"

class UDynamicMesh;
class UPCGBasePointData;
class UPCGDynamicMeshData;
class UPCGDynamicMeshSelectionData;

namespace PCGUtilsDynMeshBuilderFactoryConstants
{
	/** User-facing pin label for a single Builder expression. `Factory` never appears on a graph surface. */
	inline const FName OutputPin = TEXT("Builder");

	/** Multi-input pin label for future combining/binary Builder nodes. */
	inline const FName BuildersInputPin = TEXT("Builders");
}

/**
 * Where a Builder realised with no seed point lands (DynMesh | Copy Builders in No Seeds mode, DynMesh | To Points and
 * DynMesh | Apply Points By Vertex ID on a Builder). The words are the plugin's usual World / Actor Local pair.
 *
 * The result is DynMesh data, so its vertices are always in the PCG target actor's local frame (the module default);
 * the choice decides where the Builder's own origin sits in that frame.
 */
UENUM()
enum class EPCGUtilsDynMeshBuilderSpace : uint8
{
	/**
	 * The Builder's origin is the PCG actor's origin: the mesh follows the actor, including its rotation and scale. Its
	 * vertices are the Builder's own coordinates, unchanged.
	 */
	ActorLocal UMETA(DisplayName="Actor Local"),

	/**
	 * The Builder's origin is the world origin, axis-aligned and unscaled: moving, turning or scaling the actor does
	 * not move the mesh in the world. Realised exactly like a seed point at the world origin.
	 */
	World UMETA(DisplayName="World")
};

USTRUCT(meta=(PCG_DataTypeDisplayName="DynMesh Builder"))
struct FPCGUtilsDynMeshBuilderFactoryDataTypeInfo : public FPCGUtilsDynMeshFactoryDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENDYNMESH_API);
	/** DynMesh data dropped on a Builder pin gets DynMesh | To Builder inserted (PCGUtilsConversions). */
	PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(PCGKITCHENDYNMESH_API);
	/**
	 * A Builder dropped on a DynMesh pin gets Builder | To DynMesh inserted. Asked from this side because the DynMesh
	 * type is the engine's. The engine never converts into a pin of several types (DynMesh or Selection).
	 */
	PCGKITCHENDYNMESH_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType,
		TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override;
};

/**
 * Everything a Builder expression is given when a materializer realizes it for one seed.
 *
 * ARCHITECTURE WARNING: `Context` is the *materializer's* execution context (Create Primitive, a future
 * Build Dynamic Mesh node, ...). It exists for object allocation, logging, and engine calls that require an
 * execution context. A deferred operation must NEVER call `Context->GetInputSettings<...>()` through it - the
 * settings reachable that way belong to the materializer's node, not to the node that authored the operation.
 * Everything a deferred operation needs must be captured while its own PCG node was executing.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshBuildContext
{
	FPCGContext* Context = nullptr;

	/** The seed's transform, already converted into the space the Builder chain is expected to produce. */
	FTransform SeedTransform = FTransform::Identity;

	/** The seed's own local-space (unscaled) bounds. */
	FBox SeedLocalBounds = FBox(ForceInit);

	/**
	 * The seed's own scale when it was multiplied into SeedLocalBounds instead of left on SeedTransform (Copy Builders'
	 * Seed Scale: Apply To Bounds), one otherwise. A leaf applies it on every axis it does not fit to the bounds, so a
	 * Builder that fits nothing still takes the seed's scale. Never negative: Apply To Bounds does not mirror.
	 */
	FVector UnfittedSeedScale = FVector::OneVector;

	/** Where a subtree that fits nothing to the seed's bounds is carried to: SeedTransform with the whole seed scale. */
	FTransform GetUnfittedSeedTransform() const
	{
		return FTransform(SeedTransform.GetRotation(), SeedTransform.GetLocation(), SeedTransform.GetScale3D() * UnfittedSeedScale);
	}

	/** Source point data and index for the seed being realized, for future attribute-driven Builders. */
	const UPCGBasePointData* SeedData = nullptr;
	int32 SeedIndex = INDEX_NONE;

	/** Scoped placement target. Original seed identity remains available for attribute evaluation. */
	bool bHasFittingTarget = false;
	FTransform FittingTransform = FTransform::Identity;
	FBox FittingBounds = FBox(ForceInit);
	const FTransform& GetFittingTransform() const { return bHasFittingTarget ? FittingTransform : SeedTransform; }
	const FBox& GetFittingBounds() const { return bHasFittingTarget ? FittingBounds : SeedLocalBounds; }

	/**
	 * Realised with no seed point: the Builder as authored. SeedTransform is then the Builder's origin in the
	 * target-actor-local frame (identity for Actor Local, the world origin for World) and SeedLocalBounds the fallback
	 * box (PCGUtilsDynMeshBuilderRealization::GetAuthoredFallbackBounds). A leaf builds at its authored size: its Local
	 * Transform applies, its Scale To Fit, Justification, Padding and Orientation do not. A Refit/Retarget scope (a
	 * fitting target) still fits, which is what a Refit with a Target asks for.
	 */
	bool bAuthored = false;
	EPCGUtilsDynMeshBuilderSpace AuthoredSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/** True when leaves build at their authored size: no seed, and no fitting target scoped by a Refit. */
	bool IsAuthored() const { return bAuthored && !bHasFittingTarget; }
};

/**
 * The realized value of a Builder expression: a PCG DynMesh result that may carry an active selection.
 *
 * `MeshData` is the authoritative realized mesh container, so materials and every other PCG DynMesh concern
 * stay attached correctly - there is deliberately no second, parallel material-array system here.
 *
 * The mesh is *private to the subtree currently being evaluated*: a leaf allocates it and each decorator above
 * is free to mutate it in place. Do not clone geometry between decorators.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshBuildResult
{
	UPCGDynamicMeshData* MeshData = nullptr;

	/** Optional active selection. When present it always references `MeshData`. */
	const UPCGDynamicMeshSelectionData* SelectionData = nullptr;

	/**
	 * The active selection was handed on only because a node saved before FPCGUtilsCustomVersion::BuilderSelectionParity
	 * passes its selection on (Pass Selection On In Builders). The realised graph such a chain stands for hands on the
	 * bare mesh, so a node that refuses selections (Boolean, Planar Boolean) ignores this one, as it always did.
	 * Cleared whenever the selection or the mesh is replaced.
	 */
	bool bLegacySelection = false;

	/**
	 * Where this subtree's content sits: the rigid frame a leaf placed its primitive at, after fitting and
	 * alignment resolved against the seed. Expressed in the same space as the geometry (target-actor-local).
	 *
	 * This is what makes "the builder's own space" a thing a downstream decorator can transform in. Without
	 * it, scaling a Builder scales its vertices away from the actor origin instead of making the shape bigger
	 * where it stands, and building a column out of two boxes needs four primitives instead of two.
	 *
	 * Deliberately rigid: a pivot has a position and an orientation, not a size. Scaling a Builder about its
	 * own frame therefore leaves the frame exactly where it was, which is what makes repeated builder-local
	 * transforms compose predictably.
	 */
	bool bHasBuilderFrame = false;
	FTransform BuilderFrame = FTransform::Identity;

	/**
	 * Set by a Boolean or Planar Boolean whose InB was fitted to its InA: InA's box, in the frame it was measured in. The
	 * next InB of the same sequence fits that box too, not the box of the result so far.
	 */
	FBox OperandFrameBounds = FBox(ForceInit);

	bool IsValid() const;
	bool HasSelection() const { return SelectionData != nullptr; }

	/**
	 * The result expressed as the PCG data a process would have received on its main input:
	 * the selection when one is active, otherwise the bare mesh. Feed this to
	 * `FPCGUtilsDynMeshProcessFunctions::ResolveInput()`.
	 */
	const UPCGData* GetProcessInputData() const;

	/** Replaces the realized mesh, dropping any selection that referenced the previous one. */
	void SetMeshData(UPCGDynamicMeshData* InMeshData);

	/** Drops the active selection without touching the mesh. */
	void ClearSelection() { SelectionData = nullptr; bLegacySelection = false; }

	/** Sets the active selection. It must already reference `MeshData`. */
	void SetSelectionData(const UPCGDynamicMeshSelectionData* InSelectionData);

	/** Records where this subtree's content was placed. Only the rotation and location are kept. */
	void SetBuilderFrame(const FTransform& InFrame);

	/**
	 * Carries the recorded frame along with a transform already applied to the whole geometry, so the frame
	 * keeps tracking the content it describes. A no-op when no frame has been recorded.
	 */
	void MoveBuilderFrame(const FTransform& GeometryTransform);
};

class FPCGUtilsDynMeshBuilderOperation;

/**
 * Immutable Builder configuration transported through PCG pins - one node of the deferred geometry expression
 * the PCG graph describes. Leaves create geometry, unary decorators process it, binary operations combine two
 * expressions, and a materializer evaluates the whole thing against seed context.
 *
 * Factory instances are immutable once their provider emits them; mutable, per-evaluation state belongs on the
 * non-UObject operation created by `CreateOperation()`.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Builders")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshBuilderFactoryData : public UPCGUtilsDynMeshFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo)

	/**
	 * Creates, context-binds, and prepares a runtime operation. Common initialization cannot be bypassed by
	 * subclasses. Returns null when preparation fails (already logged).
	 */
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperation(FPCGContext* InContext) const;

	/**
	 * The operation that places this Builder: what Copy Builders and Extrude Along Path use (2026-12-18). A Builder is a
	 * finished mesh that carries fitting settings (GetCarriedFitting): the mesh is built once, at its own size, and each
	 * Build fits a copy of it. So a bevel or an inset stretches with the fit, as it would on any mesh.
	 *
	 * A Boolean or Planar Boolean is one finished mesh with InA's fitting; InB is fitted to InA's box before the cut.
	 *
	 * An expression that combines several Builders another way (Merge, a Mirror Object, Retarget) has no single fitting.
	 * Its children are placed this way, each by its own fitting, and then combined.
	 *
	 * CreateOperation() is the other way to evaluate the same expression: it runs the whole chain again for every seed,
	 * fitting first, so a bevel keeps its width. Nodes saved before this use it (Rerun Builder Chain), and nothing else
	 * offers it yet.
	 */
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreatePlacementOperation(FPCGContext* InContext) const;

	/**
	 * The fitting settings this Builder's finished mesh is placed with: the ones of the shape the chain starts from, with
	 * whatever a Refit changed. False when there is no single one, because several Builders are combined.
	 */
	virtual bool GetCarriedFitting(FPCGUtilsFittingDetails& OutFitting) const { return false; }

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const;
};

/**
 * Runtime, per-seed evaluation of one node of a Builder expression. Created once by the materializer and then
 * evaluated once per seed, so per-node caches (a reference mesh, a resolved actor transform, ...) belong here
 * rather than being recomputed per seed.
 *
 * Ownership of the returned result passes to the caller: it is private to the subtree being evaluated, so a
 * decorator above may mutate it in place.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshBuilderOperation : public FPCGUtilsDynMeshOperation
{
public:
	/**
	 * One-time setup after the operation is bound to the materializer's context - this is where a decorator
	 * creates its child operations. Returning false aborts operation creation.
	 */
	virtual bool Prepare() { return true; }

	/** Realizes this expression for one seed. Returns false (already logged) when the seed produced nothing. */
	virtual bool Build(
		const FPCGUtilsDynMeshBuildContext& BuildContext, FPCGUtilsDynMeshBuildResult& OutResult) const = 0;

protected:
	friend class UPCGUtilsDynMeshBuilderFactoryData;

	/** For Prepare: the operation for a child Builder, evaluated the way this one is (rerun, or placed as a finished mesh). */
	TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateChildOperation(const UPCGUtilsDynMeshBuilderFactoryData& Child) const
	{
		return bPlaceChildren ? Child.CreatePlacementOperation(Context) : Child.CreateOperation(Context);
	}

	/** Whether child Builders are placed as finished meshes rather than rerun for each seed. */
	bool PlacesChildren() const { return bPlaceChildren; }

private:
	bool bPlaceChildren = false;
};

namespace PCGUtilsDynMeshFactories
{
	/** The set of PCG data types accepted anywhere a DynMesh Builder expression is expected. */
	PCGKITCHENDYNMESH_API const TSet<FPCGDataTypeBaseId>& GetBuilderFactoryTypes();
}
