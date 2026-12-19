// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Topology/PCGUtilsDynMeshMirrorObject.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Modifiers/PCGUtilsArrayModifier.h"
#include "Modifiers/PCGUtilsMirrorModifier.h"
#include "Modifiers/PCGUtilsModifierStack.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "UObject/StrongObjectPtr.h"
#include "PCGUtilsModifierElement.generated.h"

// Modifier | Mirror's Mirror Object pin is PCGDynMeshMirrorConstants::MirrorObjectPin (PCGUtilsDynMeshMirrorObject.h):
// one constant and one set of checks, shared with DynMesh | Mirror (2026-12-18).

/**
 * The frame a Modifier node hands its modifiers as FPCGUtilsModifierContext::ReferenceFrame (Modifier | Mirror's Mirror
 * Object pin), as resolved while the node runs. At most one of the two frames is set.
 */
struct FPCGUtilsModifierElementReference
{
	/** A point's transform: world space. */
	TOptional<FTransform> FrameInWorld;
	/** A DynMesh's bounds centre, or a Builder's own frame as authored: the target actor's local space, where DynMesh data is. */
	TOptional<FTransform> FrameInActorSpace;
	/**
	 * The reference is a Builder. A Builder input realises it for its own seed and uses that frame; FrameInActorSpace
	 * (set only when a DynMesh, point or spline input needs it) is the Builder as authored.
	 */
	bool bIsBuilder = false;
};

/**
 * Base of the Modifier nodes: the same modifiers a component's stack runs, as a PCG node. A subclass only says which
 * modifiers it runs (GetModifiers); this base runs them, in order, on every input:
 *
 *   - DynMesh, DynMesh Selection and Builder inputs go through the DynMesh process base, so the Selector pin, selection
 *     handling, deferred Builders and Mesh Stats behave exactly as on any DynMesh node. A Selection or Selector narrows
 *     the modifiers to the selected region.
 *   - Point data runs each modifier's point (marker) form; spline data its path form. The Selector pin does not apply
 *     to them.
 *
 * A modifier that does not handle a kind of data is skipped for it, with a warning.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural))
class PCGKITCHENMODIFIERS_API UPCGUtilsModifierElementSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** The modifiers this node runs, top first. Null entries are ignored. */
	virtual void GetModifiers(TArray<const UPCGUtilsComponentModifier*>& OutModifiers) const PURE_VIRTUAL(UPCGUtilsModifierElementSettings::GetModifiers, );

	/**
	 * The frame the modifiers work in (their offsets, circle centres and mirror planes), as a component's own frame is
	 * for a stack on a component. DynMesh and Builder inputs: as on DynMesh | Transform (Builder Local falls back to
	 * DynMesh Local for a DynMesh). Points and splines: World is the world origin; every other choice is the PCG
	 * target actor's frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;
	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }
	/** The modifiers are instanced objects, so their settings are added to a deferred Builder's identity here. */
	virtual void AddProcessOperationToCrc(FArchiveCrc32& Ar) const override;

	/**
	 * The frame handed to the modifiers as FPCGUtilsModifierContext::ReferenceFrame for one execution; unset by default.
	 * Modifier | Mirror reads its Mirror Object pin here. Logs, and returns an unset reference, when the pin is misused.
	 */
	virtual FPCGUtilsModifierElementReference ResolveReference(FPCGContext* InContext) const { return {}; }

	/** The main input and output pin labels, for the element. */
	FName GetModifierInputPinLabel() const { return GetMainInputPinLabel(); }
	FName GetModifierOutputPinLabel() const { return GetMainOutputPinLabel(); }

#if WITH_EDITOR
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENMODIFIERS_API FPCGUtilsModifierElement : public FPCGUtilsDynMeshProcessBaseElement
{
protected:
	/** Runs the modifiers on the point and spline inputs, then hands the mesh inputs to the DynMesh process base. */
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/** Runs a list of modifiers on one mesh (or its selected region). Holds its own copies of the modifiers. */
class PCGKITCHENMODIFIERS_API FPCGUtilsModifierMeshOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	/** Copies made while the node ran, so a deferred Builder does not read the node's settings later. */
	TArray<TStrongObjectPtr<UPCGUtilsComponentModifier>> Modifiers;
	EPCGUtilsDynMeshTransformSpace Space = EPCGUtilsDynMeshTransformSpace::BuilderLocal;
	/** See UPCGUtilsModifierElementSettings::ResolveReference. */
	FPCGUtilsModifierElementReference Reference;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};

/**
 * Blender's Array modifier as a node: copies of points, of a spline, or of a DynMesh or Builder, in a line, by a
 * repeated transform, or round a circle. The settings are the Array modifier's own, the ones a component's stack shows.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Modifiers",
	meta=(Keywords="DynMesh mesh builder points spline path array duplicate repeat copies line circle radial modifier repeated materials append with"))
class PCGKITCHENMODIFIERS_API UPCGUtilsArrayModifierElementSettings : public UPCGUtilsModifierElementSettings
{
	GENERATED_BODY()

public:
	UPCGUtilsArrayModifierElementSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("ModifierArray"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** The Array modifier this node runs: the same object, with the same settings, a component's modifier stack holds. */
	UPROPERTY(EditAnywhere, Instanced, NoClear, BlueprintReadWrite, Category="Settings", meta=(ShowInnerProperties))
	TObjectPtr<UPCGUtilsArrayModifier> Array;

	virtual void GetModifiers(TArray<const UPCGUtilsComponentModifier*>& OutModifiers) const override { OutModifiers.Add(Array); }
};

/**
 * Blender's Mirror modifier as a node: a reflected copy of points, of a spline, or of a DynMesh or Builder, across up
 * to three planes. The settings are the Mirror modifier's own. Connect a point, a DynMesh or a Builder to Mirror Object
 * to mirror about that object's frame instead of Space.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Modifiers",
	meta=(Keywords="DynMesh mesh builder points spline path mirror symmetry reflect modifier apply"))
class PCGKITCHENMODIFIERS_API UPCGUtilsMirrorModifierElementSettings : public UPCGUtilsModifierElementSettings
{
	GENERATED_BODY()

public:
	UPCGUtilsMirrorModifierElementSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("ModifierMirror"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/**
	 * The Mirror modifier this node runs: the same object a component's modifier stack holds. Mirror Space and Mirror
	 * Component Name name components, which a node has none of: leave Mirror Space on Component (the node's Space) and
	 * use the Mirror Object pin for another frame. Whatever is connected to Mirror Object is always used.
	 */
	UPROPERTY(EditAnywhere, Instanced, NoClear, BlueprintReadWrite, Category="Settings", meta=(ShowInnerProperties))
	TObjectPtr<UPCGUtilsMirrorModifier> Mirror;

	virtual void GetModifiers(TArray<const UPCGUtilsComponentModifier*>& OutModifiers) const override { OutModifiers.Add(Mirror); }
	virtual FPCGUtilsModifierElementReference ResolveReference(FPCGContext* InContext) const override;
	/** A Builder on Mirror Object is realised for each seed of a Builder input, so the plane follows the seed. */
	virtual const UPCGUtilsDynMeshBuilderFactoryData* GetDeferredReferenceBuilder(FPCGContext* InContext) const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};

/**
 * A whole modifier stack as one node: the list a component shows, applied top to bottom to points, splines, DynMeshes
 * and Builders.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Modifiers",
	meta=(Keywords="DynMesh mesh builder points spline path modifier stack array mirror"))
class PCGKITCHENMODIFIERS_API UPCGUtilsModifierStackElementSettings : public UPCGUtilsModifierElementSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("ModifierStack"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Applied in order, top first: each modifier receives every result of the one above it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	FPCGUtilsModifierStack Stack;

	virtual void GetModifiers(TArray<const UPCGUtilsComponentModifier*>& OutModifiers) const override;
};
