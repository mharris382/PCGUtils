// Copyright Max Harris

#include "Conversions/PCGUtilsConversionRegistry.h"

#include "Helpers/PCGSubgraphHelpers.h"
#include "Misc/ScopeRWLock.h"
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

bool PCGUtilsConversions::SupportsConversionFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
	TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage)
{
	FPCGUtilsConversion Conversion;
	if (!FindConversion(InputType, ToType, &Conversion))
	{
		return false;
	}
	if (OptionalOutConversionSettings)
	{
		*OptionalOutConversionSettings = Conversion.SettingsClass;
	}
	if (OptionalOutCompatibilityMessage && !Conversion.Message.IsEmpty())
	{
		*OptionalOutCompatibilityMessage = Conversion.Message;
	}
	return true;
}

TOptional<TArray<UPCGNode*>> PCGUtilsConversions::AddConversionNodesFrom(const FPCGDataTypeIdentifier& InputType, const FPCGDataTypeBaseId& ToType,
	UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin)
{
	FPCGUtilsConversion Conversion;
	if (!InGraph || !InUpstreamPin || !InDownstreamPin || !FindConversion(InputType, ToType, &Conversion))
	{
		return {};
	}

	TFunction<bool(UPCGSettings*)> Configure;
	if (Conversion.ConfigureNode)
	{
		Configure = [ConfigureNode = Conversion.ConfigureNode, ToType](UPCGSettings* Settings)
		{
			return Settings && ConfigureNode(Settings, ToType);
		};
	}

	UPCGNode* Node = FPCGSubgraphHelpers::SpawnNodeAndConnect(InGraph, InUpstreamPin, InDownstreamPin, Conversion.SettingsClass, Configure);
	if (!Node)
	{
		return {};
	}
	return TArray<UPCGNode*>{ Node };
}
