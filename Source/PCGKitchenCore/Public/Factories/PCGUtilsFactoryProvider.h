// Copyright Max Harris
// Factory architecture adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsFactoryProvider.generated.h"

class UPCGUtilsFactoryData;

/**
 * Marks drawn on a placed node's title (never on its palette entry). Escapes, not literal characters, so the source
 * compiles the same whatever encoding the compiler assumes. The editor's default font draws the flag from its emoji
 * sub-font (NotoColorEmoji, Transport and Map Symbols range) and the domain glyphs from its fallback
 * (DroidSansFallback); Roboto has neither.
 */
namespace PCGUtilsNodeTitleMarks
{
	/** Prefixed, then a space, when the node's invert setting is on. The same flag PCGEx puts on an inverted filter. */
	inline const TCHAR* const InvertedFlag = TEXT("\U0001F6A9");
	/** Suffixed, after a space, for the element domain a selector outputs: triangles, edges, vertices. */
	inline const TCHAR* const TriangleGlyph = TEXT("▲");
	inline const TCHAR* const EdgeGlyph = TEXT("△");
	inline const TCHAR* const VertexGlyph = TEXT("●");
}

/**
 * The one base of every node that emits a PCGUtils factory on a single output pin. A derived class supplies the
 * pin name, the pin type and the factory; the shared element prepares it, captures every input as a data
 * dependency and emits it.
 *
 * Domain bases (UPCGUtilsDynMeshFactoryProviderSettings, UPCGUtilsGeometryCollectionFactoryProviderSettings)
 * derive from this, set their palette category and title colour, and expose a CreateFactory typed to their own
 * factory root.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Core")
class PCGKITCHENCORE_API UPCGUtilsFactoryProviderSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

	friend class FPCGUtilsFactoryProviderElement;

public:
	virtual FName GetMainOutputPin() const { return NAME_None; }

	/** Decorators may preserve the primary input's tagged-data envelope while replacing its immutable recipe. */
	virtual FName GetOutputSourcePin() const { return NAME_None; }

	/** Whether the factory must be created on the game thread, e.g. because it loads assets. Off by default. */
	virtual bool RequiresMainThread(FPCGContext* InContext) const { return false; }

#if WITH_EDITOR
	/**
	 * The placed node's title: GetUndecoratedNodeTitle(), with the inverted flag in front of it when
	 * IsNodeTitleInverted() and the domain glyph after it when GetNodeTitleDomainGlyph() returns one
	 * ("<flag> Select | In Bounds <triangle>"). A class default object is never decorated, so the palette entry and its search
	 * text stay the plain title. A user-renamed node shows only the user's name: PCG draws an authored title in
	 * place of this one. Override GetUndecoratedNodeTitle, not this.
	 */
	virtual FText GetDefaultNodeTitle() const override;

	/** This node's title without decoration: its palette name. Defaults to UPCGSettings' (the node name). */
	virtual FText GetUndecoratedNodeTitle() const { return Super::GetDefaultNodeTitle(); }

	/**
	 * Whether this node's invert setting is on. A family with an invert setting returns it here, once, on its base.
	 * Reads the saved value: when the setting is driven by an override pin, the title cannot know the wired value.
	 */
	virtual bool IsNodeTitleInverted() const { return false; }

	/** Glyph for the element domain this node outputs (PCGUtilsNodeTitleMarks); empty for none, the default. */
	virtual FString GetNodeTitleDomainGlyph() const { return FString(); }

	/** Whether InPropertyName can change IsNodeTitleInverted() or GetNodeTitleDomainGlyph(). */
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const { return false; }
#endif

protected:
#if WITH_EDITOR
	using Super::GetChangeTypeForProperty;
	/** Adds Cosmetic for a title decoration property, so the graph node is rebuilt and redraws (and resizes) its title. */
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif

	/** Creates the factory this node emits. Null (already logged, or nothing to emit) emits nothing. */
	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const
		PURE_VIRTUAL(UPCGUtilsFactoryProviderSettings::CreateFactoryBase, return nullptr;);

	/**
	 * Everything this node emits, in order. The default is the one factory of CreateFactoryBase; a node that makes one
	 * output per input data overrides this. An empty result (already logged, or nothing to emit) emits nothing. When the
	 * count equals the data count on GetOutputSourcePin, each output takes the tags of the input with the same index.
	 */
	virtual void CreateFactoriesBase(FPCGContext* InContext, TArray<UPCGUtilsFactoryData*>& OutFactories) const
	{
		if (UPCGUtilsFactoryData* Factory = CreateFactoryBase(InContext))
		{
			OutFactories.Add(Factory);
		}
	}

	/** The type of the output pin. */
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const
		PURE_VIRTUAL(UPCGUtilsFactoryProviderSettings::GetFactoryTypeId, return FPCGDataTypeInfo::AsId(););

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENCORE_API FPCGUtilsFactoryProviderElement final : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;

public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;
	/** Inputs reach the node as they are. PCGEx filters and other foreign data are point array data underneath, and the engine would otherwise turn them into plain point data before the node sees them. */
	virtual bool SupportsBasePointDataInputs(FPCGContext* Context) const override { return true; }
	virtual void DisabledPassThroughData(FPCGContext* Context) const override;
};
