// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"
#include "Templates/Function.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsBase.h"
#include "Details/PCGUtilsFittingDetails.h"
#include "PCGDynMeshRealizeBuilders.generated.h"

namespace PCGDynMeshRealizeBuildersConstants
{
	inline const FName SeedsPin = TEXT("Seeds");
}

/**
 * How a materializer splits the Builder expressions it evaluates into output Dynamic Mesh data.
 *
 * The two axes are independent: whether seeds are kept apart, and whether Builders are kept apart. Splitting
 * by Builder also removes the need to merge material arrays, since each output then holds exactly one
 * Builder's geometry and its material IDs already index that Builder's own array.
 */
UENUM()
enum class EPCGUtilsDynMeshBuilderOutputMode : uint8
{
	/** One DynMesh per seed point, with every connected Builder composed into it. */
	PerSeed,

	/** One DynMesh for everything: every Builder, for every seed, appended together. */
	Single,

	/** One DynMesh per connected Builder, each holding that Builder's result for every seed. */
	PerBuilder,

	/** One DynMesh per Builder per seed - the finest split, Builders x seeds outputs. */
	PerBuilderPerSeed
};

/** Whether Copy Builders places its Builders on seed points or realises each Builder as authored. */
UENUM()
enum class EPCGUtilsDynMeshRealizeBuildersMode : uint8
{
	/** Every Builder is fitted to and placed at every point on the Seeds pin (the original behaviour). */
	SeedPoints UMETA(DisplayName="Seed Points"),

	/**
	 * Hidden since 2026-12-16: Builder | To DynMesh does this with only the settings that apply. Kept so saved nodes
	 * load and run unchanged.
	 * No Seeds pin. Each Builder becomes a DynMesh as authored, like Blender's Realize Instances: its leaves keep their
	 * authored size (Scale To Fit, Justification, Padding and Orientation do not apply), its origin sits where Space says.
	 */
	NoSeeds UMETA(DisplayName="No Seeds", Hidden)
};

/** What DynMesh | Copy Builders puts on its output pin. */
UENUM()
enum class EPCGUtilsDynMeshCopyBuildersOutput : uint8
{
	/** DynMesh data: the copies as triangles. */
	DynMesh,
	/**
	 * Builders: each output that would have been a DynMesh comes out as a Builder holding those copies as one shape,
	 * to fit onto other seeds or feed into other Builder nodes.
	 */
	Builder
};

/** What DynMesh | Copy Builders does with a seed point's scale. */
UENUM()
enum class EPCGUtilsDynMeshSeedScaleHandling : uint8
{
	/**
	 * The seed's scale is multiplied into its Bounds Min and Bounds Max and the seed is then treated as unscaled, as
	 * the Apply Scale To Bounds node does. Builders fit the box the seed shows in the level, and sizes such as a
	 * padding or a bevel stay in cm. An axis a Builder does not fit (Scale To Fit None) reads no bounds, so the Builder
	 * is scaled by the seed on that axis instead. A negative scale no longer mirrors the result.
	 */
	ApplyToBounds UMETA(DisplayName="Apply To Bounds"),

	/**
	 * Builders fit the seed's unscaled bounds and the built mesh is then scaled by the seed's scale, so padding,
	 * bevels and anything else sized in cm stretch with it. The behaviour before 2026-12-11.
	 */
	ScaleMesh UMETA(DisplayName="Scale Mesh")
};

/**
 * The materialization point of the Builder pipeline: evaluates every connected Builder expression once per
 * seed point and emits the resulting geometry as DynMesh data.
 *
 * Nothing upstream of this node has touched geometry - a Builder chain is a description of a shape, and this
 * is where that description becomes triangles. Several Builders on the pin compose a compound shape per seed:
 * a column is a bottom-aligned box, a mid-aligned cylinder, and a top-aligned box sharing one seed.
 *
 * This supersedes the Builder mode of the deprecated Create Primitive node, which was unfindable because it
 * lived behind a disabled legacy-mode checkbox on a node that did not even declare a DynMesh settings type.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh Builder Builders Build copy realize materialize evaluate create primitive instance shape seeds compound transformed materials append with"))
class PCGKITCHENDYNMESH_API UPCGDynMeshRealizeBuildersSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("RealizeBuilders"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	/** Mode adds or removes the Seeds pin. */
	using Super::GetChangeTypeForProperty;
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
	/** Seed points are world space; the mesh is made in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** Empty in the default Seed Points mode; "No Seeds" (and the Space when it is World) otherwise. */
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * Seed Points (the default, and what every graph saved before this setting existed loads as) fits and places each
	 * Builder on every seed point. No Seeds removes the Seeds pin and turns each Builder into a DynMesh as authored.
	 * Overridable; an override cannot add or remove the pin, so with No Seeds overridden on, a connected Seeds input
	 * is ignored with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshRealizeBuildersMode Mode = EPCGUtilsDynMeshRealizeBuildersMode::SeedPoints;

	/**
	 * What comes out. DynMesh (the default) gives the copies as DynMesh data. Builder gives one Builder per output
	 * instead, each holding its copies as one shape, so copies can be copied again onto other seeds or used in a
	 * larger Builder chain. The copies are made when this node runs; the Builder carries the finished mesh. Changes the
	 * output pin's type, so it cannot be overridden.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	EPCGUtilsDynMeshCopyBuildersOutput Output = EPCGUtilsDynMeshCopyBuildersOutput::DynMesh;

	/**
	 * Builder output only: how each output Builder is fitted into a seed when it is used later, exactly as the Fitting
	 * of DynMesh | To Builder. The shape's own bounds are the bounding box of its copies. Copied with No Seeds it
	 * comes out where this node made it, whatever this says.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Fitting",
		meta=(ShowOnlyInnerProperties, PCG_Overridable, EditCondition="Output == EPCGUtilsDynMeshCopyBuildersOutput::Builder", EditConditionHides))
	FPCGUtilsFittingDetails Fitting;

	/**
	 * No Seeds mode: where the Builder's own origin lands. Actor Local puts it at the PCG actor's origin, so the mesh
	 * moves, turns and scales with the actor (its vertices are the Builder's own coordinates). World puts it at the
	 * world origin, axis-aligned and unscaled, as a seed point there would be (with a turned, non-uniformly scaled
	 * actor this inherits the seed placement's single-transform approximation).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds", EditConditionHides))
	EPCGUtilsDynMeshBuilderSpace Space = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/**
	 * What a seed point's scale does. Apply To Bounds (the default) fits the Builders to the scaled box, and
	 * scales a Builder by the seed only on the axes it does not fit, so no Apply Scale To Bounds node is needed in front of this one. Scale Mesh fits the unscaled
	 * bounds and scales the built mesh, which is what nodes saved before 2026-12-11 keep doing.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshRealizeBuildersMode::SeedPoints", EditConditionHides))
	EPCGUtilsDynMeshSeedScaleHandling SeedScale = EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds;

	/**
	 * Off on new nodes, and shown only while it is on. On: the whole Builder chain runs again for every seed, with the first
	 * shape fitted before the nodes after it run, so a bevel keeps its width. Off: each Builder is one finished mesh that is
	 * fitted as a whole. Nodes saved before 2026-12-18 load with this on and keep their result; untick it to switch.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Rerun Builder Chain (Legacy)", EditCondition="bRerunBuilderChain", EditConditionHides, HideEditConditionToggle))
	bool bRerunBuilderChain = false;

	/** Nodes saved before Seed Scale existed load as Scale Mesh, and older ones with Rerun Builder Chain on: what they did. */
	virtual void Serialize(FArchive& Ar) override;

	/**
	 * How the evaluated Builders are split across output DynMesh data.
	 *
	 * Per Seed (the default) gives one shape per seed, which is what lets downstream nodes treat each result
	 * as its own object - and what makes a DynMesh-local transform mean something per seed. Single merges
	 * everything and is cheaper downstream when the seeds are only ever consumed as one piece of geometry.
	 *
	 * With No Seeds there is one implicit seed, so Per Seed and Single both give one DynMesh holding every Builder
	 * (tagged with the union of the Builders' tags), and Per Builder and Per Builder Per Seed both give one DynMesh per
	 * Builder (tagged with that Builder's tags).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshBuilderOutputMode OutputMode = EPCGUtilsDynMeshBuilderOutputMode::PerSeed;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertSeedsToLocalSpace = true;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshRealizeBuildersElement : public IPCGElement
{
public:
	/** Resolving the target actor for local-space conversion requires the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/**
 * The shared Builder materialization, so the deprecated Create Primitive node and this one cannot drift.
 * Reads the Builders and Seeds pins off Context and writes DynMesh data to the default output pin.
 */
namespace PCGUtilsDynMeshBuilderRealization
{
	/**
	 * Decides whether one Builder applies to one seed. Returning false skips that pairing entirely: the
	 * Builder is never evaluated for that seed and contributes no geometry to any output it would have
	 * shared. Seeds that select no Builder at all, and Builders that no seed selects, produce no output
	 * data rather than an empty mesh.
	 *
	 * The default - no filter - is every Builder on every seed, which is what makes several Builders on
	 * the pin compose one compound shape. A filter is what lets a caller pair specific Builders with
	 * specific seeds instead. (`DynMeshEx | Copy Builders`, removed from PCGUtilsPCGExInterop on 2026-12-10,
	 * implemented it with PCGEx match rules; it is in that plugin's git history.)
	 *
	 * Called synchronously from inside the seed loop, once per Builder per seed, in Builder pin order.
	 */
	using FSeedBuilderFilter =
		TFunction<bool(const FPCGUtilsDynMeshBuildContext& /*SeedContext*/,
			const UPCGUtilsDynMeshBuilderFactoryData& /*Builder*/)>;

	/**
	 * bRerunBuilderChain: true runs each Builder's chain for every seed (CreateOperation); false places its finished mesh
	 * (CreatePlacementOperation), which is what new Copy Builders nodes do.
	 */
	PCGKITCHENDYNMESH_API bool Realize(
		FPCGContext* Context,
		bool bConvertSeedsToLocalSpace,
		EPCGUtilsDynMeshBuilderOutputMode OutputMode,
		const FText& NodeNameForMessages,
		const FSeedBuilderFilter& SeedBuilderFilter = nullptr,
		EPCGUtilsDynMeshSeedScaleHandling SeedScale = EPCGUtilsDynMeshSeedScaleHandling::ScaleMesh,
		bool bRerunBuilderChain = true);

	/**
	 * No Seeds mode: reads the Builders pin off Context and writes each Builder, realised as authored in Space, to the
	 * default output pin. Per Builder / Per Builder Per Seed: one DynMesh per Builder, carrying that Builder's tags; Per
	 * Seed / Single: one DynMesh holding every Builder, carrying the union of their tags. A Builder that is the only
	 * content of its output keeps its realised mesh as built (vertex and triangle IDs included), so DynMesh | To Points
	 * on that Builder reads exactly the same IDs.
	 */
	PCGKITCHENDYNMESH_API bool RealizeWithoutSeeds(
		FPCGContext* Context,
		EPCGUtilsDynMeshBuilderSpace Space,
		EPCGUtilsDynMeshBuilderOutputMode OutputMode,
		const FText& NodeNameForMessages);

	/**
	 * The one seedless build context every consumer uses (No Seeds realisation, To Points and Apply Points By Vertex ID
	 * on a Builder, the editor's Builder preview), so they cannot disagree on where a Builder lands. Actor Local: the
	 * Builder origin is the identity of the target-actor-local frame. World: the world origin expressed in that frame,
	 * resolved from Context's target actor exactly as a seed at the world origin would be; with no target actor this
	 * logs a warning naming NodeNameForMessages and uses identity.
	 */
	PCGKITCHENDYNMESH_API FPCGUtilsDynMeshBuildContext MakeAuthoredBuildContext(
		FPCGContext* Context, EPCGUtilsDynMeshBuilderSpace Space, const FText& NodeNameForMessages);

	/**
	 * The seed bounds a seedless build carries for the one thing that still reads them: a Refit or Retarget with no
	 * Target, which fits to the seed. -50 to 50 on each axis about the Builder origin (a 1 m cube), the box the Builder
	 * preview used to fit everything into.
	 */
	PCGKITCHENDYNMESH_API FBox GetAuthoredFallbackBounds();

	/**
	 * Realises one Builder as authored in Space (its active selection included). Returns false, after the Builder logged
	 * why, when it produced nothing.
	 */
	PCGKITCHENDYNMESH_API bool BuildAuthored(
		FPCGContext* Context, const UPCGUtilsDynMeshBuilderFactoryData& Builder, EPCGUtilsDynMeshBuilderSpace Space,
		const FText& NodeNameForMessages, FPCGUtilsDynMeshBuildResult& OutResult);
}
