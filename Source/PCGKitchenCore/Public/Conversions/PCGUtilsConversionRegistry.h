// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/Registry/PCGDataType.h"
#include "Data/Registry/PCGDataTypeIdentifier.h"
#include "Templates/SubclassOf.h"

class UPCGGraph;
class UPCGNode;
class UPCGPin;
class UPCGSettings;

/**
 * One registered conversion into a PCGUtils pin type: "data of FromType dropped on a pin of ToType gets a node of
 * SettingsClass inserted between them".
 *
 * PCGUtils cannot depend on the plugins whose data it wants to accept (PCGEx filters on a selector pin, for
 * example), so those plugins register the conversion here at module startup and unregister it at shutdown. The
 * PCGUtils type infos that opt in (PCGUTILS_DECLARE_REGISTERED_CONVERSIONS) ask this registry from the engine's
 * SupportsConversionFrom / AddConversionNodesFrom hooks, which is what makes the PCG editor offer
 * "Convert data to match type" and insert the node when a wire is dropped. With nothing registered every hook
 * answers exactly as the engine default does.
 *
 * Two registered conversions chain: when nothing converts FromType straight into the pin's type, but one conversion
 * turns FromType into a middle type and another turns that middle type into the pin's type, both nodes are inserted
 * (PCGEx filters -> SelectorEx | By Filters -> Selector | To DynMesh, for example). Chains are never longer than two.
 *
 * The inserted node is wired as the engine wires any conversion node (FPCGSubgraphHelpers::SpawnNodeAndConnect):
 * the upstream pin goes to the node's FIRST input pin, and the node's FIRST output pin goes to the downstream pin.
 * So SettingsClass must declare the pin that takes FromType first, and must already have the right output pin
 * once ConfigureNode has run (ConfigureNode runs before the pins are connected, and the node's pins are rebuilt
 * after it).
 */
struct PCGKITCHENCORE_API FPCGUtilsConversion
{
	/** The upstream data type this conversion accepts. */
	FPCGDataTypeBaseId FromType;

	/** Accept FromType only, not its child types. Off: FromType and every type derived from it. */
	bool bExactFromType = false;

	/** The PCGUtils pin type the conversion produces, as registered by that type info (its AsId()). Matched exactly. */
	FPCGDataTypeBaseId ToType;

	/** The node to insert. Required. */
	TSubclassOf<UPCGSettings> SettingsClass;

	/**
	 * Optional: configures the inserted node's settings before it is wired, for example to set the domain of a
	 * multi-domain node to the one ToType belongs to. Return true when settings were changed (the node's pins are
	 * then rebuilt from them), false when nothing changed.
	 */
	TFunction<bool(UPCGSettings* Settings, const FPCGDataTypeBaseId& ToType)> ConfigureNode;

	/** Optional: the text the editor shows while the wire is dragged over the pin. Empty: the engine's "Convert data to match type". */
	FText Message;

	/** True when InputType (a single, non-composed type) is accepted by this conversion. */
	bool Accepts(const FPCGDataTypeIdentifier& InputType) const;
};

/** Identifies a registration, for unregistering it. 0 is never a valid handle. */
using FPCGUtilsConversionHandle = uint64;

namespace PCGUtilsConversions
{
	/**
	 * Registers a conversion. Returns 0 (and registers nothing) when FromType, ToType or SettingsClass is missing.
	 * Several conversions may target one ToType; the first registered one that accepts an input wins.
	 * Game thread. Unregister in the registering module's ShutdownModule.
	 */
	PCGKITCHENCORE_API FPCGUtilsConversionHandle Register(FPCGUtilsConversion Conversion);

	/** Removes a registration. False when the handle is unknown (already removed, or 0). Game thread. */
	PCGKITCHENCORE_API bool Unregister(FPCGUtilsConversionHandle Handle);

	/** How many conversions are registered now. */
	PCGKITCHENCORE_API int32 Num();

	/**
	 * The conversion that turns InputType into ToType, copied into OutConversion when given. False when none is
	 * registered, or when InputType is invalid or a composition of several types (the engine never converts those).
	 * Any thread.
	 */
	PCGKITCHENCORE_API bool FindConversion(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType, FPCGUtilsConversion* OutConversion = nullptr);

	/**
	 * The conversions that turn InputType into ToType, in the order their nodes sit on the wire: one (a direct
	 * conversion, always preferred) or two (through a middle type). False, and OutChain empty, when there is no way.
	 * Any thread.
	 */
	PCGKITCHENCORE_API bool FindConversionChain(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType, TArray<FPCGUtilsConversion>& OutChain);

	/** True when InputType converts into ToType, directly or through one middle type. Any thread. */
	PCGKITCHENCORE_API bool HasConversion(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType);

	/**
	 * The body of a registered type info's SupportsConversionFrom: fills the optional outputs from the found
	 * conversion. For a chain of two, the settings class and message are those of the first node.
	 */
	PCGKITCHENCORE_API bool SupportsConversionFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
		TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage);

	/**
	 * The body of a registered type info's AddConversionNodesFrom: inserts and wires the conversion node (or the two
	 * nodes of a chain), each configured by its ConfigureNode. Unset when no conversion is registered or a node could
	 * not be added.
	 */
	PCGKITCHENCORE_API TOptional<TArray<UPCGNode*>> AddConversionNodesFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
		UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin);
}

/**
 * Put inside a PCGUtils FPCGDataTypeInfo (after PCG_DECLARE_TYPE_INFO) to let other plugins register conversions
 * into it. Pair with PCGUTILS_DEFINE_REGISTERED_CONVERSIONS in the cpp. Whatever the registry does not handle is
 * passed on to the parent type info (Super), so an existing conversion of the parent keeps working.
 */
#define PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(DLL_EXPORT_NAME) \
	DLL_EXPORT_NAME virtual bool SupportsConversionFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeIdentifier& ThisType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override; \
	DLL_EXPORT_NAME virtual TOptional<TArray<UPCGNode*>> AddConversionNodesFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeIdentifier& ThisType, UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin) const override;

#define PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(PCGDataTypeInfoClass) \
	bool PCGDataTypeInfoClass::SupportsConversionFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeIdentifier& ThisType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const \
	{ \
		return PCGUtilsConversions::SupportsConversionFrom(InputType, PCGDataTypeInfoClass::AsId(), OptionalOutConversionSettings, OptionalOutCompatibilityMessage) \
			|| Super::SupportsConversionFrom(InputType, ThisType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage); \
	} \
	TOptional<TArray<UPCGNode*>> PCGDataTypeInfoClass::AddConversionNodesFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeIdentifier& ThisType, UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin) const \
	{ \
		if (PCGUtilsConversions::HasConversion(InputType, PCGDataTypeInfoClass::AsId())) \
		{ \
			return PCGUtilsConversions::AddConversionNodesFrom(InputType, PCGDataTypeInfoClass::AsId(), InGraph, InUpstreamPin, InDownstreamPin); \
		} \
		return Super::AddConversionNodesFrom(InputType, ThisType, InGraph, InUpstreamPin, InDownstreamPin); \
	}
