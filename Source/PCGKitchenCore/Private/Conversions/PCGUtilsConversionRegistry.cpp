// Copyright Max Harris

#include "Conversions/PCGUtilsConversionRegistry.h"

#include "Helpers/PCGSubgraphHelpers.h"
#include "Misc/ScopeRWLock.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"

namespace PCGUtilsConversionRegistryPrivate
{
	struct FRegisteredConversion
	{
		FPCGUtilsConversionHandle Handle = 0;
		FPCGUtilsConversion Conversion;
	};

	/** The registry. Read from the editor's pin checks (game thread) and possibly from graph compilation, so locked. */
	struct FConversionRegistryState
	{
		FRWLock Lock;
		TArray<FRegisteredConversion> Conversions;
		FPCGUtilsConversionHandle NextHandle = 1;
	};

	FConversionRegistryState& GetConversionRegistryState()
	{
		static FConversionRegistryState State;
		return State;
	}
}

bool FPCGUtilsConversion::Accepts(const FPCGDataTypeIdentifier& InputType) const
{
	if (!InputType.IsValid() || InputType.IsComposition() || !FromType.IsValid())
	{
		return false;
	}
	const FPCGDataTypeBaseId InputId = InputType.GetId();
	if (InputId == FromType)
	{
		return true;
	}
	return !bExactFromType && InputId.IsChildOf(FromType);
}

FPCGUtilsConversionHandle PCGUtilsConversions::Register(FPCGUtilsConversion Conversion)
{
	using namespace PCGUtilsConversionRegistryPrivate;
	if (!Conversion.FromType.IsValid() || !Conversion.ToType.IsValid() || !Conversion.SettingsClass)
	{
		return 0;
	}
	FConversionRegistryState& State = GetConversionRegistryState();
	FWriteScopeLock WriteLock(State.Lock);
	FRegisteredConversion& Entry = State.Conversions.AddDefaulted_GetRef();
	Entry.Handle = State.NextHandle++;
	Entry.Conversion = MoveTemp(Conversion);
	return Entry.Handle;
}

bool PCGUtilsConversions::Unregister(FPCGUtilsConversionHandle Handle)
{
	using namespace PCGUtilsConversionRegistryPrivate;
	if (Handle == 0)
	{
		return false;
	}
	FConversionRegistryState& State = GetConversionRegistryState();
	FWriteScopeLock WriteLock(State.Lock);
	return State.Conversions.RemoveAll([Handle](const FRegisteredConversion& Entry) { return Entry.Handle == Handle; }) > 0;
}

int32 PCGUtilsConversions::Num()
{
	using namespace PCGUtilsConversionRegistryPrivate;
	FConversionRegistryState& State = GetConversionRegistryState();
	FReadScopeLock ReadLock(State.Lock);
	return State.Conversions.Num();
}

bool PCGUtilsConversions::FindConversion(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType, FPCGUtilsConversion* OutConversion)
{
	using namespace PCGUtilsConversionRegistryPrivate;
	FConversionRegistryState& State = GetConversionRegistryState();
	FReadScopeLock ReadLock(State.Lock);
	for (const FRegisteredConversion& Entry : State.Conversions)
	{
		if (Entry.Conversion.ToType == ToType && Entry.Conversion.Accepts(InputType))
		{
			if (OutConversion)
			{
				*OutConversion = Entry.Conversion;
			}
			return true;
		}
	}
	return false;
}

bool PCGUtilsConversions::FindConversionChain(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType, TArray<FPCGUtilsConversion>& OutChain)
{
	using namespace PCGUtilsConversionRegistryPrivate;
	OutChain.Reset();
	FConversionRegistryState& State = GetConversionRegistryState();
	FReadScopeLock ReadLock(State.Lock);

	// A direct conversion always wins.
	for (const FRegisteredConversion& Entry : State.Conversions)
	{
		if (Entry.Conversion.ToType == ToType && Entry.Conversion.Accepts(InputType))
		{
			OutChain.Add(Entry.Conversion);
			return true;
		}
	}

	// Through one middle type: the first registered pair, in registration order.
	for (const FRegisteredConversion& First : State.Conversions)
	{
		if (First.Conversion.ToType == ToType || !First.Conversion.Accepts(InputType))
		{
			continue;
		}
		const FPCGDataTypeIdentifier MiddleType(First.Conversion.ToType);
		for (const FRegisteredConversion& Second : State.Conversions)
		{
			if (Second.Conversion.ToType == ToType && Second.Conversion.Accepts(MiddleType))
			{
				OutChain.Add(First.Conversion);
				OutChain.Add(Second.Conversion);
				return true;
			}
		}
	}
	return false;
}

bool PCGUtilsConversions::HasConversion(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType)
{
	TArray<FPCGUtilsConversion> Chain;
	return FindConversionChain(InputType, ToType, Chain);
}

bool PCGUtilsConversions::SupportsConversionFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
	TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage)
{
	TArray<FPCGUtilsConversion> Chain;
	if (!FindConversionChain(InputType, ToType, Chain))
	{
		return false;
	}
	if (OptionalOutConversionSettings)
	{
		*OptionalOutConversionSettings = Chain[0].SettingsClass;
	}
	if (OptionalOutCompatibilityMessage && !Chain[0].Message.IsEmpty())
	{
		*OptionalOutCompatibilityMessage = Chain[0].Message;
	}
	return true;
}

namespace PCGUtilsConversionRegistryPrivate
{
	/** Inserts Conversion's node between the two pins, configured for the type it must put out. */
	UPCGNode* SpawnConversionNode(const FPCGUtilsConversion& Conversion, UPCGGraph* Graph, UPCGPin* UpstreamPin, UPCGPin* DownstreamPin)
	{
		TFunction<bool(UPCGSettings*)> Configure;
		if (Conversion.ConfigureNode)
		{
			Configure = [ConfigureNode = Conversion.ConfigureNode, ToType = Conversion.ToType](UPCGSettings* Settings)
			{
				return Settings && ConfigureNode(Settings, ToType);
			};
		}
		return FPCGSubgraphHelpers::SpawnNodeAndConnect(Graph, UpstreamPin, DownstreamPin, Conversion.SettingsClass, Configure);
	}
}

TOptional<TArray<UPCGNode*>> PCGUtilsConversions::AddConversionNodesFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
	UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin)
{
	using namespace PCGUtilsConversionRegistryPrivate;
	TArray<FPCGUtilsConversion> Chain;
	if (!InGraph || !InUpstreamPin || !InDownstreamPin || !FindConversionChain(InputType, ToType, Chain))
	{
		return {};
	}

	// The node next to the downstream pin goes in first. For a single conversion that is the whole job.
	UPCGNode* LastNode = SpawnConversionNode(Chain.Last(), InGraph, InUpstreamPin, InDownstreamPin);
	if (!LastNode)
	{
		return {};
	}
	if (Chain.Num() == 1)
	{
		return TArray<UPCGNode*>{ LastNode };
	}

	// A chain of two: the first node goes between the upstream pin and the last node's first input, and the
	// placeholder wire that ran straight from the upstream pin to that input is removed.
	UPCGPin* MiddlePin = LastNode->GetInputPins().IsEmpty() ? nullptr : LastNode->GetInputPins()[0].Get();
	if (!MiddlePin)
	{
		InGraph->RemoveNode(LastNode);
		return {};
	}
	InUpstreamPin->BreakEdgeTo(MiddlePin);
	UPCGNode* FirstNode = SpawnConversionNode(Chain[0], InGraph, InUpstreamPin, MiddlePin);
	if (!FirstNode)
	{
		InGraph->RemoveNode(LastNode);
		return {};
	}
	return TArray<UPCGNode*>{ FirstNode, LastNode };
}
