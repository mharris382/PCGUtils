#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Elements/PCGUtilsDynMeshProcessOperation.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selections/GeometrySelection.h"

#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGUtilsDynMeshProcessBase.generated.h"

class UPCGDynamicMeshData;
class UPCGDynamicMeshSelectionData;
class UPCGUtilsDynMeshSelectionFactoryData;
class UPCGUtilsDynMeshBuilderFactoryData;
class UPCGUtilsDynMeshProcessBuilderFactoryData;
class UPCGData;
struct FPCGUtilsDynMeshFreeProperties;
struct FPCGUtilsDynMeshComputedProperties;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGUtilsDynMeshProcessConstants
{
	inline const FName InputPin = TEXT("In");
	inline const FName SelectionFactoryInputPin = TEXT("Selector");
	inline const FName OutputPin = TEXT("Out");
	/** The bound Selector a node with a Selector input emits: the Selector it used, bound to the data it used it on. */
	inline const FName SelectedOutputPin = TEXT("Selected");
	/** Replaces the main input and the Selector on a read-only node with Use Bound Selector on. */
	inline const FName BoundSelectorInputPin = TEXT("Bound Selector");
}

/**
 * Common settings contract for operations that consume either DynMesh data or DynMesh Selection data.
 * The optional Selector is resolved against each input and intersects an incoming materialized selection.
 *
 * A process that has been migrated to the reusable-operation model (see CreateProcessOperation) additionally
 * accepts a DynMesh Builder on its main input and answers with a Builder, deferring the geometry work until a
 * materializer evaluates the chain for a seed. Opt into that with SupportsDeferredBuilderProcessing().
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshProcessBaseSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
	UPCGUtilsDynMeshProcessBaseSettings();

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::DynMeshCategoryForClass(GetClass());
	}
	using Super::GetChangeTypeForProperty;
	/** Structural when an opted-in Vertex Scale's Source changes (it adds or removes the Painter pin). */
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	/** Every DynMesh process shares the family color; see PCGUtilsDynMeshNodeColor. */
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	/**
	 * Override when ProcessMesh requires selection inputs in one element domain.
	 * Return true and set OutElementType to Vertex, Edge, or Face. The base converts selection-data inputs before
	 * ProcessMesh. A complete Dynamic Mesh input has no selection domain and is never affected by this requirement.
	 * The default returns false, preserving the incoming domain and all existing process behavior.
	 */
	virtual bool GetRequiredSelectionDomain(
		UE::Geometry::EGeometryElementType& OutElementType) const
	{
		return false;
	}

	/**
	 * With a required selection domain: true when the operation takes triangles or vertices, whichever the selection is
	 * about, and the required domain is only for a Selector that does not say. See
	 * FPCGUtilsDynMeshProcessSelectionPolicy::bUseSelectionOwnDomain.
	 */
	virtual bool UsesSelectionOwnDomain() const { return false; }

	/**
	 * Override for operations that cannot run without a selection. A materialized Selection input or a connected
	 * Selector satisfies the requirement; a bare DynMesh without a Selector produces a graph warning and is skipped.
	 */
	virtual bool RequiresSelection() const { return bRequireSelection; }

	/** Skip an input with a warning when neither Selection data nor a Selector is supplied. An empty selection is valid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay, meta=(PCG_Overridable))
	bool bRequireSelection = false;

	/** Conversion policy used whenever the base implicitly converts an incoming selection domain. */
	virtual bool AllowPartialSelectionDomainInclusion() const { return true; }

	/**
	 * Inline Selectors (2026-12-11): filters a node exposes as its own settings (Bevel Edges' Filter By Face Angle) but
	 * implements as ordinary Selectors, so the node's operation never sees them. Override to append this execution's
	 * inline Selectors to OutSelectors, built from the node's settings now (they are PCG overrides by then). Allocate with
	 * PCGUtilsAsyncObjects::NewObject(InContext) and Prepare them here. Called on the game thread, once per execution by
	 * the base executor, and once per input by the Settings overload of FPCGUtilsDynMeshProcessFunctions::ResolveInput
	 * (own-loop executors and FPCGUtilsMeshTargetFunctions::CreateTarget). Default: none, at no cost.
	 *
	 * How they apply, on every path (immediate, the Settings ResolveInput, CreateTarget and deferred Builders):
	 *   - Each is ANDed with the incoming Selection data and with the Selector pin: an element is processed only when it
	 *     passes all of them. The effective selection keeps the order of the incoming selection / pin Selector result,
	 *     so adding an inline Selector never reorders the elements an operation receives.
	 *   - They are evaluated in the same effective domain as the pin Selector: GetRequiredSelectionDomain(), otherwise
	 *     Selector Domain; with neither a required domain nor a pin Selector, an incoming selection
	 *     keeps its own domain and they are evaluated in that.
	 *   - A node that returns one has a selection even for a bare mesh with nothing on the pin, so its operation receives
	 *     the inline result instead of "no selection" (whole mesh). An empty result means no work, never the whole mesh.
	 *   - They do not satisfy Require Selection: that still asks for Selection data or a Selector on the pin.
	 *   - Several are applied highest Priority first (equal priorities in the order returned). Each is still tested on
	 *     every element today, so Priority only sets the order; it never changes the result.
	 *   - The Selected output still binds only the pin Selector. A deferred Builder captures them (kept alive, folded into
	 *     its cache identity), so nothing reads this node's settings at realisation.
	 *   - A Selector that cannot be evaluated skips the input with an error, as a failing pin Selector does.
	 * Return false, after logging exactly why, to fail this execution (no input is processed).
	 */
	virtual bool CreateInlineSelectors(FPCGContext* InContext,
		TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& OutSelectors) const
	{
		return true;
	}

	/**
	 * Creates the reusable geometry algorithm this node describes, capturing everything it needs from these
	 * settings *now*. Returning non-null is what makes a process usable in both execution modes: the immediate
	 * executor runs the operation against realized data, and the deferred path stores the very same operation
	 * on a Builder decorator.
	 *
	 * The returned operation must never reach back into a PCG context for its settings - see the warning on
	 * FPCGUtilsDynMeshProcessInvocation::Context.
	 *
	 * The default returns null, meaning "not yet migrated": such a node keeps working in immediate mode through
	 * its own ProcessMesh/ExecuteInternal override and never exposes a Builder pin.
	 */
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const
	{
		return nullptr;
	}

	/**
	 * Migration gate. Only a process whose whole implementation goes through CreateProcessOperation() may
	 * answer true - that is what allows the base to accept a Builder on the main input and emit a Builder
	 * decorator instead of executing. A node whose executor still does work outside its operation must stay
	 * false so no Builder pin is ever exposed for an implementation that could not honour it.
	 */
	virtual bool SupportsDeferredBuilderProcessing() const { return false; }

	/**
	 * Opt in to data made of mesh pieces on the main pin (a Geometry Collection: see
	 * Pieces/PCGUtilsDynMeshPieceProvider.h and Docs/PCGUtilsDynMesh/PieceInputs.md). The base then accepts that data
	 * next to DynMesh data, runs the operation once per chosen piece, in parallel, and emits one result of the input's
	 * kind. The Selector pin then also takes piece selectors (which pieces) next to one DynMesh Selector (which faces
	 * of each piece).
	 *
	 * Return true only for a migrated node (CreateProcessOperation) whose operation moves vertices and never adds or
	 * removes any: a piece may not be left open, and a piece whose triangles changed is refused when it is given back.
	 * Selection outputs, Selector outputs, output properties, the mesh ID and Cache Result do not apply to piece inputs.
	 */
	virtual bool AcceptsPieceInputs() const { return false; }

	/**
	 * Whether the main input takes Builders now: SupportsDeferredBuilderProcessing(), and no opted-in Vertex Scale reads a
	 * Painter (the Painter is node input data, which a deferred Builder chain does not keep). Everything in the base that
	 * decides Builder pins and Builder refusal asks this, so an adopting node never has to repeat the Painter rule.
	 */
	bool AcceptsBuilderInputs() const;

	// ---- Per-vertex amounts (Vertex Scale), opt-in. See Docs/PCGUtilsDynMesh/VertexValueModifier.md. ----

	/**
	 * Opt in to per-vertex amounts: return a pointer to the node's FPCGUtilsDynMeshVertexScaleModifier member (shown as
	 * Vertex Scale). The base then:
	 *   - adds the optional Painter pin last (after the Selector) while the modifier's Source is Painter;
	 *   - reports a structural change when the modifier's Source changes (the pin comes and goes);
	 *   - does not pass Builders on while the modifier is on with a Painter source (AcceptsBuilderInputs);
	 *   - resolves the modifier once per execution on the game thread, into the operation's VertexScale
	 *     (CreateResolvedProcessOperation), failing the node with the modifier's own error when it is misconfigured.
	 * The operation then calls FPCGUtilsDynMeshProcessOperation::EvaluateVertexScale for the vertices it moves, and
	 * combines each vertex's value with its amount (FPCGUtilsDynMeshVertexScaleValues::Apply).
	 * Default null: no pin, nothing resolved, no cost.
	 */
	virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const { return nullptr; }

	/** True when the node opted in and its modifier's Source is Painter (the pin exists whether or not Enabled is on). */
	bool HasVertexScalePainterPin() const;

	/** True when the node opted in and its modifier is on with a Painter source: a Builder is read as its mesh. */
	bool UsesVertexScalePainter() const;

	/**
	 * CreateProcessOperation, then the opted-in Vertex Scale resolved into the operation. Game thread, once per execution.
	 * Returns null (after logging) when either fails. The base executors and Builder wrapping call this; call it instead of
	 * CreateProcessOperation wherever a node's operation is run for that node's own execution.
	 */
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateResolvedProcessOperation(FPCGContext* InContext) const;

	/**
	 * Optional reference Builder for the deferred decorators this node emits (read from the node's own pins while it
	 * executes). Evaluated per seed beside the decorated Builder and handed to the operation read-only. Default none.
	 */
	virtual const class UPCGUtilsDynMeshBuilderFactoryData* GetDeferredReferenceBuilder(FPCGContext* InContext) const { return nullptr; }


	/**
	 * Called once, while this node executes, before it wraps any Builder input in a deferred decorator. Add every piece
	 * of graph data the deferred operation reads at realisation (a Painter from another pin, say) to OutDependencies:
	 * each decorator keeps it alive and folds its CRC into its cache identity, so changing it re-realises the chain.
	 * Return false, after logging on the graph exactly why, to refuse this execution's Builder inputs (for an input that
	 * cannot be evaluated deferred, such as one that reads the mesh's @Data). Default: nothing to add.
	 */
	virtual bool GatherDeferredBuilderDependencies(FPCGContext* InContext, TArray<const UPCGData*>& OutDependencies) const { return true; }

	/**
	 * Mesh properties this node writes to each result's @Data domain after it runs (see PCGUtilsDynMeshProperties),
	 * or null when it offers none. A node exposes a FPCGUtilsDynMeshFreeProperties UPROPERTY and returns it here;
	 * the executor validates the names once and writes after every successful input. Immediate results only: a
	 * realized Builder chain keeps the mesh but not intermediate @Data, so a Builder input gets a graph note instead.
	 */
	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const { return nullptr; }

	/** As GetInlineFreeProperties(), for properties that need a pass over the mesh. */
	virtual const FPCGUtilsDynMeshComputedProperties* GetInlineComputedProperties() const { return nullptr; }

	/**
	 * True for a node that adds, removes or reconnects vertices or triangles. Its results get their DynMesh operation
	 * count raised by one (see PCGUtilsDynMeshIdentity), which is how a later node can tell that vertex or triangle
	 * IDs read off the mesh before this node no longer apply. Moving vertices or editing attributes is not a change.
	 */
	virtual bool ChangesMeshTopology() const { return false; }

	/**
	 * Stamp each result with its mesh ID and operation count (see Identity). On by default: it is what lets data made
	 * from a mesh earlier in the graph find that mesh again after it has been processed. Immediate results only; a
	 * Builder has no @Data until it is realized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", AdvancedDisplay, meta=(PCG_Overridable))
	bool bWriteMeshID = true;

	/** The two @Data attributes the mesh identity is kept in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", AdvancedDisplay, meta=(PCG_Overridable, ShowOnlyInnerProperties, EditCondition="bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

	//~Begin UObject interface
	/** Records FPCGUtilsCustomVersion so derived PostLoad migrations can tell old assets from new ones. */
	virtual void Serialize(FArchive& Ar) override;
	//~End UObject interface

	/**
	 * The element type a Selector on the Selector pin is evaluated in: vertices, edges or triangles. Hidden on nodes whose
	 * operation needs one element type (Bevel Edges always asks for edges).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(PCG_Overridable, DisplayName="Selector Domain"))
	EPCGUtilsDynMeshSelectionElementType SelectionFactoryEvaluationDomain =
		EPCGUtilsDynMeshSelectionElementType::Triangle;

	/**
	 * Output the effective selection tied to the processed mesh so it can be reused downstream.
	 * Inside a Builder chain it also decides what the next node receives, so the chain matches the same nodes run on
	 * a realised mesh: with it off the next node starts from the whole mesh, with it on from this selection.
	 *
	 * Deprecated: no longer offered on new nodes. The row only shows on a node that already has it on, so an
	 * existing graph keeps its behaviour and the option can be turned off there. Use the Selection Outputs
	 * of a node, or a Selector, instead.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(EditCondition="bOutputSelectionData", EditConditionHides, HideEditConditionToggle))
	bool bOutputSelectionData = false;

	/**
	 * Only on nodes saved before 2026-12-05. Inside a Builder chain this node hands the next node its result faces
	 * (Extrude, Inset, Bevel and other topology nodes) or the selection its Selector restricted it to, so the next
	 * node only works on those. The same nodes run on a realised mesh do not do this, so the Builder gave a different
	 * mesh. Untick it to get the realised-mesh result; to keep working on the result faces, wire this node's Result
	 * pin into the next node's Selector instead. New nodes never have it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Deprecated",
		meta=(DisplayName="Pass Selection On In Builders (Legacy)", EditCondition="bLegacyBuilderSelectionHandoff", EditConditionHides, HideEditConditionToggle))
	bool bLegacyBuilderSelectionHandoff = false;

	/**
	 * What PostLoad applies to a Builder-capable node saved before FPCGUtilsCustomVersion::BuilderSelectionParity:
	 * Pass Selection On In Builders, so an existing Builder chain keeps producing the mesh it always did.
	 */
	void ApplyBuilderSelectionLegacyLoadDefaults();

	/**
	 * Node opt-out from processing inputs in parallel. The base runs every input's operation in parallel when a
	 * node has two or more concrete inputs; a node class that must not returns false here, with a comment saying
	 * why. Its Disable Parallel row is then hidden. For an opt-out that depends on this node's settings, override
	 * FPCGUtilsDynMeshProcessOperation::SupportsParallelExecute() instead. See Docs/PCGUtilsDynMesh/ParallelInputs.md.
	 */
	virtual bool SupportsParallelInputs() const { return true; }

	/**
	 * Process this node's inputs one at a time instead of in parallel. A debugging switch: if a node misbehaves,
	 * tick this and regenerate to see whether the parallel path is the cause. The result should be identical
	 * either way. pcgutils.ParallelInputs 0 does the same for every node at once.
	 * Not overridable: it describes how the node runs, not data a graph should drive.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", AdvancedDisplay,
		meta=(DisplayName="Disable Parallel", EditCondition="bShowDisableParallelInputs", EditConditionHides, HideEditConditionToggle))
	bool bDisableParallelInputs = false;

	/** True when the parallel path applies to this node at all. Set from SupportsParallelInputs(); drives the row's visibility. */
	UPROPERTY(Transient, DuplicateTransient, NonPIEDuplicateTransient)
	bool bShowDisableParallelInputs = true;

	/** Whether this node may process its inputs in parallel, from its own gates (not the input count or the console variable). */
	bool AllowsParallelInputs() const { return SupportsParallelInputs() && !bDisableParallelInputs; }

	// ---- Cache Result (2026-12-13). See Docs/PCGUtilsDynMesh/ResultCache.md. ----

	/**
	 * Node opt-out from Cache Result. The cache lives in the process base's own executor, so a node whose element runs
	 * its own loop over the inputs returns false here, as does a node whose result depends on something that is neither
	 * a setting nor on one of its pins (the level, say), always with the reason in a comment. Its Cache Result row is
	 * then hidden.
	 */
	virtual bool SupportsResultCache() const { return true; }

	/**
	 * Keep this node's result and reuse it while nothing it reads has changed, so the node costs one hash of its
	 * input and one mesh copy in place of its work. Turn it on for a slow node whose input rarely changes while you
	 * work on something after it (a Remesh behind a Static Mesh read, say).
	 *
	 * Off by default, because it costs memory (one stored mesh per input) and, on a fast node, more time than it saves.
	 *
	 * What is compared: every setting of this node, every input on every pin (meshes by content, so an input that was
	 * rebuilt but is the same still matches), the PCG actor's transform, and the seed. A change to any of them
	 * rebuilds. Not compared: anything the node reads that is none of those. Only mesh and selection inputs are
	 * reused; a Builder input is never built here, so there is nothing to keep.
	 *
	 * A run that logged a warning or an error is not kept, so the message shows every time.
	 * pcgutils.DynMeshResultCache.Clear drops everything stored; pcgutils.DynMeshResultCache.Enabled 0 turns this off
	 * on every node; pcgutils.DynMeshResultCache.MaxMegabytes is the memory limit.
	 * Not overridable: it describes how the node runs, not data a graph should drive.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations",
		meta=(DisplayName="Cache Result", EditCondition="bShowCacheResult", EditConditionHides, HideEditConditionToggle))
	bool bCacheResult = false;

	/** True when this node class offers Cache Result. Set from SupportsResultCache(); drives the row's visibility. */
	UPROPERTY(Transient, DuplicateTransient, NonPIEDuplicateTransient)
	bool bShowCacheResult = true;

	/** True when this node reuses stored results now: the setting, the node's own gate and the console variable. */
	bool UsesResultCache() const;

	//~Begin UObject interface
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	//~End UObject interface

	/** Captures the generic selection behaviour a deferred evaluation cannot rediscover from another context. */
	FPCGUtilsDynMeshProcessSelectionPolicy CaptureSelectionPolicy() const;

	//~Begin UPCGSettings interface
	virtual bool HasDynamicPins() const override;
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;
	//~End UPCGSettings interface

	/**
	 * Named Selection Outputs (2026-12-08). A node lists every bound Selector it is able to output, each with a stable
	 * ID, a fixed pin label, a tooltip, the FPCGUtilsDynMeshSelectorOutputSettings row that enables it and gives it a tag,
	 * and the rule over the node's region layer that computes it. The base adds one gold (bound Selector) output pin per
	 * enabled output, after the node's other pins, emits one bound Selector per enabled output (bound to this node's main
	 * outputs, realised or Builder), and folds the outputs into the cache identity. Default: none.
	 */
	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const {}

	/**
	 * The region layer the named Selection Outputs read, which the node's operation writes when any output is enabled.
	 * Nodes with named outputs override this (normally their Selection Layer Name, or an automatic per-node name).
	 */
	virtual FName GetSelectorOutputLayerName() const { return NAME_None; }

	/** The declared outputs that are enabled and available now: the ones with a pin. */
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> GetEnabledSelectorOutputs() const;

	/** True when any named Selection Output is enabled: the operation must write the region layer. */
	bool HasEnabledSelectorOutputs() const { return !GetEnabledSelectorOutputs().IsEmpty(); }

	/**
	 * Emits the bound Selector of every enabled named output on its pin. Called by the process executors after
	 * EmitAdditionalOutputs, once every main output (realised mesh or Builder) is in the context's output.
	 */
	void EmitSelectorOutputs(FPCGContext* Context) const;

	/** True when Label is one of this node's declared named Selector output pins (enabled or not). */
	bool IsSelectorOutputPin(FName Label) const;

	/**
	 * The Selected output (2026-12-09): the Selector this node received on its Selector pin, bound to the data on its main
	 * input (the meshes, selections' meshes or Builders it evaluated the Selector on). Wire it into the next node's
	 * Selector to work on the same elements, or into a Debug node / inspect it to see what this node worked on. Binding
	 * solves nothing, so the output costs one small object per execution whether or not it is wired. With no Selector
	 * connected nothing is emitted, which downstream reads as "no Selector": the whole mesh, which is what this node used.
	 * Off by default (2026-12-10; it was on from 2026-12-09, and nodes saved then keep it on): turn it on when the node has
	 * a Selector wired and you want to pass the same elements on. Only shown on nodes that have a Selector input pin. The
	 * Tag is added to the emitted Selector.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections",
		meta=(DisplayName="Selected", EditCondition="bShowSelectedOutput", EditConditionHides, HideEditConditionToggle))
	FPCGUtilsDynMeshSelectorOutputSettings SelectedOutput;

	/** True when this node can show the Selected pin at all; drives the row's visibility. Set in PostInitProperties. */
	UPROPERTY(Transient, DuplicateTransient, NonPIEDuplicateTransient)
	bool bShowSelectedOutput = true;

	/**
	 * Read the mesh and the selection from one bound (gold) Selector instead of a mesh pin and a Selector pin. A bound
	 * Selector carries the mesh it was bound to, so a node that only reads the mesh needs nothing else: the Mesh and
	 * Selector pins are replaced by one Bound Selector pin. Every mesh the Selector is bound to is one input, in order,
	 * with the Selector's tags. A Selector bound to a Builder is an error: build it first (Builder | To DynMesh).
	 * Only on nodes that read a mesh and emit something else; a node that changes a mesh always takes the mesh itself.
	 * Not overridable: it changes the node's pins.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(DisplayName="Use Bound Selector", EditCondition="bShowUseBoundSelector", EditConditionHides, HideEditConditionToggle))
	bool bUseBoundSelector = false;

	/** True when this node class offers Use Bound Selector; drives the row's visibility. Set in PostInitProperties. */
	UPROPERTY(Transient, DuplicateTransient, NonPIEDuplicateTransient)
	bool bShowUseBoundSelector = false;

	/** Whether the node class offers Use Bound Selector. Read-only nodes whose executor reads through GatherReadInputs. */
	virtual bool OffersBoundSelectorInput() const { return false; }

	/** True when this node reads its mesh from the Bound Selector pin now. */
	bool UsesBoundSelectorInput() const { return bUseBoundSelector && OffersBoundSelectorInput(); }

	/**
	 * For the end of an opted-in node's InputPinProperties: with Use Bound Selector on, puts the Bound Selector pin where
	 * MainPinLabel was and removes the Selector pin. Does nothing otherwise.
	 */
	void ApplyBoundSelectorInputPin(TArray<FPCGPinProperties>& Pins, FName MainPinLabel) const;

	/** Whether the node class offers Selected: by default when it has the Selector input pin and no own pin of that name. */
	virtual bool OffersSelectedOutput() const;

	/** True when the Selected pin is shown and emitted now. */
	bool IsSelectedOutputEnabled() const { return SelectedOutput.bEnabled && OffersSelectedOutput(); }

	/**
	 * What loading a node saved before FPCGUtilsCustomVersion::SelectorOutputsOnByDefault applies, before its saved
	 * properties are read: the outputs that became on by default go back to the old default (off), and a value the node
	 * saved explicitly then overrides it. Derived classes with their own such outputs extend it.
	 */
	virtual void ApplySelectorOutputLegacyLoadDefaults();

	/**
	 * What loading a node saved from FPCGUtilsCustomVersion::SelectorOutputsOnByDefault up to SelectorOutputsMeaningfulDefaults
	 * applies, before its saved properties are read: the defaults of that window (Selected on, Result on), which the save
	 * never wrote, so its pin list does not change now that the defaults are off. Derived classes extend it.
	 */
	virtual void ApplySelectorOutputOnByDefaultLoadDefaults();

	/**
	 * Whether Label is wired on the node that owns these settings. True when the settings have no node (a test, a
	 * settings asset used by several nodes): callers use it to skip optional work, so unknown means do the work.
	 */
	bool IsOutputPinWired(FName Label) const;

	/**
	 * Extra cache identity from how this node's output pins are wired, for nodes that skip work on unwired outputs.
	 * The element folds it into its dependencies CRC, so wiring such an output re-runs the node instead of reusing a
	 * result computed without it. 0 (default): wiring changes nothing.
	 */
	virtual uint32 GetOutputWiringCrc() const { return 0; }

protected:
	/**
	 * Appends one bound Selector pin per enabled named output (moving any already in Pins to the end). Every override of
	 * OutputPinProperties that does not return Super's pins must call it last.
	 */
	void AppendSelectorOutputPins(TArray<FPCGPinProperties>& Pins) const;

	/** Moves (or adds) the Selected pin to the end of Pins, or removes it when disabled. Part of AppendSelectorOutputPins. */
	void AppendSelectedOutputPin(TArray<FPCGPinProperties>& Pins) const;

	/** Emits the Selected output (see SelectedOutput). Called by the base element after every execution. */
	void EmitSelectedOutput(FPCGContext* Context) const;

	/** Adds the enabled named outputs (layer name, IDs, tags, rules) to a cache identity. Part of AddProcessOperationToCrc's default. */
	void AddSelectorOutputsToCrc(FArchiveCrc32& Ar) const;

	/** Emit mesh-independent companion data after immediate results and deferred Builders have been produced. */
	virtual void EmitAdditionalOutputs(FPCGContext* Context) const {}

	/**
	 * The node's Optimizations header, for a node whose cost can explode with its input: return the node's own
	 * FPCGUtilsDynMeshOptimizationSettings member (Category="Optimizations", ShowOnlyInnerProperties). The process base
	 * then enforces the island vertex limit and, when the operation's SupportsIslandExecute allows, processes islands
	 * in parallel. Null (the default): the node has no such settings and runs as before.
	 */
	virtual const struct FPCGUtilsDynMeshOptimizationSettings* GetOptimizationSettings() const { return nullptr; }

	/**
	 * Folds this node's configuration into a deferred Builder decorator's cache identity. The default serializes
	 * every reflected setting, which covers any node whose operation is built purely from its own properties.
	 */
	virtual void AddProcessOperationToCrc(FArchiveCrc32& Ar) const;

	/** The pin carrying the main DynMesh/Selection/Builder input. Derived nodes that relabel it override this. */
	virtual FName GetMainInputPinLabel() const { return PCGUtilsDynMeshProcessConstants::InputPin; }

	/** The pin the result is emitted on. Derived nodes that relabel it override this. */
	virtual FName GetMainOutputPinLabel() const { return PCGUtilsDynMeshProcessConstants::OutputPin; }

	/**
	 * DynMesh | DynMesh Selection, plus DynMesh Builder once this node supports deferred processing. Derived
	 * nodes that declare their own main pin properties must use this rather than a hand-built type set, or
	 * their pin will silently refuse the Builder their executor can actually handle.
	 */
	FPCGDataTypeIdentifier GetProcessDataTypes() const;

#if WITH_EDITOR
	virtual void ApplyDeprecationBeforeUpdatePins(
		UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
		TArray<TObjectPtr<UPCGPin>>& OutputPins) override;

	/** Gives input-shorthand members their plain override labels (Distance, DistanceAttribute). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	friend class FPCGUtilsDynMeshProcessBaseElement;
};

/**
 * One input of a read-only node: the data it reads with the tags its output carries, and the Selector that came with it
 * when it was read from the Bound Selector pin (null when it came from the node's own mesh pin).
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshReadInput
{
	FPCGTaggedData Tagged;
	const UPCGUtilsDynMeshSelectionFactoryData* BoundSelector = nullptr;
	bool bFromBoundSelector = false;
};

/** Resolved, domain-compatible process input. Any synthesized selection is owned by the PCG context. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshResolvedInput
{
	const UPCGDynamicMeshData* MeshData = nullptr;
	const UPCGDynamicMeshSelectionData* SelectionData = nullptr;

	bool IsValid() const { return MeshData != nullptr; }
	const UPCGData* GetData() const;
};

/**
 * Shared selection/factory resolution used by the process executor, Mesh Target operations, and deferred
 * Builder evaluation.
 *
 * The layering matters: ResolveSelectorFromPin() is the *PCG element* layer and is the only part that inspects
 * a node's input pins. ResolveInput() is the reusable layer - it takes an explicitly supplied Selector and a
 * captured policy, so it works identically whether it is called from the process node's own execution or from
 * a materializer's context long afterwards. Never make the low-level resolver rediscover a Selector by looking
 * at whatever node happens to be executing.
 */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessFunctions
{
public:
	/**
	 * PCG element layer: reads the Selector pin and resolves exactly zero or one Selector factory.
	 * Returns false when the pin content is unusable (already logged); OutFactory may be null on success.
	 */
	static bool ResolveSelectorFromPin(
		FPCGContext* Context, FName PinLabel, const UPCGUtilsDynMeshSelectionFactoryData*& OutFactory);

	/**
	 * Reusable layer: validates the selection requirement, converts selection domains, evaluates the supplied
	 * Selector, intersects it with any incoming materialized selection, then keeps only the elements that also pass
	 * every InlineSelector (UPCGUtilsDynMeshProcessBaseSettings::CreateInlineSelectors, highest Priority first, in the
	 * same domain), and materializes the resolved selection. Inline Selectors never satisfy the selection requirement.
	 * Inspects no pins.
	 */
	static FPCGUtilsDynMeshResolvedInput ResolveInput(
		const UPCGData* InputData,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector,
		const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
		FPCGContext* Context,
		TConstArrayView<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors = {});

	/**
	 * Convenience for immediate execution: resolves the Selector from the node's pin and the node's inline Selectors
	 * (CreateInlineSelectors), then the input.
	 */
	static FPCGUtilsDynMeshResolvedInput ResolveInput(
		const UPCGData* InputData, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FPCGContext* Context);

	/**
	 * What a read-only node works on. Use Bound Selector off: the data on MainPinLabel, as it is. On: one input per mesh
	 * each Selector on the Bound Selector pin is bound to (Selector-major, in order), tagged with that Selector's tags.
	 * Logs a graph error naming NodeTitle, the Selector's index and what it is bound to for a Selector bound to nothing
	 * or to a Builder, and skips it.
	 */
	static TArray<FPCGUtilsDynMeshReadInput> GatherReadInputs(
		FPCGContext* Context, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FName MainPinLabel, const FText& NodeTitle);

	/** Resolves one read input: through the node's Selector pin, or with the bound Selector it came with. */
	static FPCGUtilsDynMeshResolvedInput ResolveReadInput(
		const FPCGUtilsDynMeshReadInput& Input, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FPCGContext* Context);

	/**
	 * The selection a process emits with its main output when Output Selection Data is on, in either execution mode:
	 * the operation's new selection (Replace; empty when it reported none), an explicit empty selection (Clear: the
	 * old IDs are gone, and an empty selection means no work, never the whole mesh), or for Preserve the effective
	 * selection the operation was restricted to, else every element of the policy's domain. One function for the
	 * immediate Out pin and the Builder chain, so both always hand the next node the same thing.
	 * Returns false only when a complete selection cannot be built.
	 */
	static bool BuildOutputSelection(
		const UE::Geometry::FDynamicMesh3& ProcessedMesh,
		const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
		const FPCGUtilsDynMeshProcessOutcome& Outcome,
		const UPCGDynamicMeshSelectionData* EffectiveSelection,
		UE::Geometry::FGeometrySelection& OutSelection);
};

/** Resolves either input kind, creates an owned mesh, and delegates the mutation to derived processors. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshProcessBaseElement : public IPCGDynamicMeshBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }

	virtual void GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const override;

protected:
	/**
	 * A node that cannot pass a Builder on (AcceptsBuilderInputs is false) reads it as the DynMesh it is: every Builder on
	 * the main pin is replaced by its mesh at its own size, exactly as Builder | To DynMesh makes it, before the node
	 * runs. The node then puts out DynMesh data.
	 */
	virtual bool PrepareDataInternal(FPCGContext* Context) const override;

	virtual bool ExecuteInternal(FPCGContext* Context) const override;

	/** Emits the Selected output once the node's own outputs are in place, whichever executor produced them. */
	virtual void PostExecuteInternal(FPCGContext* Context) const override;

	/**
	 * The pre-operation hook for a process that has *not* been migrated to the reusable-operation model.
	 * A migrated node supplies CreateProcessOperation() instead and needs no executor code at all; the base
	 * runs its operation directly and never calls this.
	 */
	/**
	 * Runs the operation on one input made of mesh pieces (AcceptsPieceInputs): opens the provider's session, takes
	 * each chosen piece, resolves the element selection on it, executes, gives it back, and publishes. Returns the
	 * result to emit, or null when the input was skipped (logged).
	 */
	static const UPCGData* RunPieceInput(
		FPCGContext* Context,
		const FPCGUtilsDynMeshProcessOperation& Operation,
		const class IPCGUtilsDynMeshPieceProvider& Provider,
		const UPCGData* InputData,
		TConstArrayView<const UPCGData*> PieceSelectors,
		const UPCGUtilsDynMeshSelectionFactoryData* SelectionFactory,
		TConstArrayView<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors,
		const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
		int32 InputIndex,
		int32 InputCount,
		bool bParallel);

	virtual bool ProcessMesh(UPCGDynamicMeshData*, const UPCGDynamicMeshSelectionData*, FPCGContext*) const
	{
		return false;
	}

	/**
	 * Wraps one Builder in the generic deferred process decorator, exactly as this base does for every Builder on the
	 * main input: captured policy, selection hand-off, configuration CRC (AddProcessOperationToCrc), Selector, reference
	 * Builder and extra dependencies (kept alive and folded into its cache identity). For executors that pair each
	 * Builder with its own operation (Apply Points By Vertex ID pairs each with its own point set). Returns null, after
	 * logging, when preparation fails.
	 * InlineSelectors: the node's inline Selectors for this execution, captured on the decorator. Null (the default)
	 * asks Settings->CreateInlineSelectors here, so a caller that does not gather them still honours them.
	 */
	static class UPCGUtilsDynMeshProcessBuilderFactoryData* CreateDeferredBuilder(
		FPCGContext* Context,
		const UPCGUtilsDynMeshProcessBaseSettings* Settings,
		const UPCGUtilsDynMeshBuilderFactoryData* ChildBuilder,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector,
		const TSharedPtr<const FPCGUtilsDynMeshProcessOperation>& Operation,
		const UPCGUtilsDynMeshBuilderFactoryData* ReferenceBuilder,
		TConstArrayView<const UPCGData*> Dependencies,
		const TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>* InlineSelectors = nullptr);

private:
	/**
	 * Wraps each Builder on the main input in a deferred process decorator instead of touching geometry.
	 * Returns the number of Builder inputs consumed.
	 */
	int32 EmitDeferredBuilders(
		FPCGContext* Context,
		const UPCGUtilsDynMeshProcessBaseSettings* Settings,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector,
		const TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& InlineSelectors) const;
};
