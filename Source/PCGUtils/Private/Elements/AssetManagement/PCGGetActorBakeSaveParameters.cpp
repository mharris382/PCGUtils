// Copyright Max Harris

#include "Elements/AssetManagement/PCGGetActorBakeSaveParameters.h"
#include "Points/PCGUtilsPointArray.h"
#include "Data/PCGPointArrayData.h"

#include "Data/PCGBakeSettings.h"
#include "GameFramework/Actor.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Settings/PCGUtilsSettings.h"
#include "UObject/UnrealType.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGetActorBakeSaveParameters"

namespace PCGActorBakeSaveParametersPrivate
{
	/** The palette name without its family prefix, used to start every diagnostic. */
	FText SaveParametersNodeName(const UPCGGetActorBakeSaveParametersSettings& Settings)
	{
		if (Settings.HasDynamicPins()) return LOCTEXT("WriteName", "Write Save Parameters");
		if (Settings.SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings) return LOCTEXT("ActorName", "Get Actor Bake Save Parameters");
		return LOCTEXT("GetName", "Get Save Parameters");
	}

	struct FSaveParametersBase
	{
		FString BaseName;
		FString Folder;
	};

	void ForwardUnchanged(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings)
	{
		if (Settings.bUseInputData && Settings.bWriteToDataDomain)
		{
			for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel))
			{
				FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
				Output.Pin = PCGPinConstants::DefaultOutputLabel;
			}
		}
	}

	void ForwardOneUnchanged(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings, const FPCGTaggedData& Input)
	{
		if (Settings.HasDynamicPins())
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			Output.Pin = PCGPinConstants::DefaultOutputLabel;
		}
	}

	bool ValidateSaveParametersNames(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings)
	{
		const FText Node = SaveParametersNodeName(Settings);
		const TPair<const TCHAR*, FName> Names[] = {
			{TEXT("Output Asset Name Attribute"), Settings.OutputAssetNameAttribute},
			{TEXT("Output Asset Path Attribute"), Settings.OutputAssetPathAttribute},
			{TEXT("Output Asset Reference Attribute"), Settings.OutputAssetReferenceAttribute}};
		TSet<FName> Used;
		for (const auto& Name : Names)
		{
			if (Name.Value.IsNone() || !FPCGMetadataAttributeBase::IsValidName(Name.Value))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidOutputName", "{0}: {1} is '{2}'; expected a non-empty regular attribute name, without a domain prefix."), Node, FText::FromString(Name.Key), FText::FromName(Name.Value)), Context);
				return false;
			}
			if (Used.Contains(Name.Value))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DuplicateOutputName", "{0}: {1} duplicates '{2}'; all three output attribute names must differ."), Node, FText::FromString(Name.Key), FText::FromName(Name.Value)), Context);
				return false;
			}
			Used.Add(Name.Value);
		}
		if (Settings.bUseInputData && (Settings.AssetLabelAttributeName.IsNone() || !FPCGMetadataAttributeBase::IsValidName(Settings.AssetLabelAttributeName)))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidLabelName", "{0}: Asset Label Attribute Name is '{1}'; expected a regular attribute name such as Label, without @Data. The node reads that name on @Data."), Node, FText::FromName(Settings.AssetLabelAttributeName)), Context);
			return false;
		}
		if (Settings.bUseInputData && Settings.bReadSourceActorFromData
			&& (Settings.SourceActorAttributeName.IsNone() || !FPCGMetadataAttributeBase::IsValidName(Settings.SourceActorAttributeName)))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidActorAttributeName", "{0}: Source Actor Attribute Name is '{1}' while Read Source Actor From Data is on; expected a regular attribute name such as ActorReference, without @Data."), Node, FText::FromName(Settings.SourceActorAttributeName)), Context);
			return false;
		}
		return true;
	}

	/** Strips backslashes, surrounding space and trailing slashes, and adds the leading slash. Empty stays empty. */
	FString NormalizeSaveParametersFolder(const FString& Raw)
	{
		FString Folder = Raw.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/"));
		while (Folder.EndsWith(TEXT("/"))) Folder.LeftChopInline(1);
		if (!Folder.IsEmpty() && !Folder.StartsWith(TEXT("/"))) Folder = TEXT("/") + Folder;
		return Folder;
	}

	/** Keeps letters, digits, '_' and '-'; everything else becomes '_'. */
	FString SanitizeSaveParametersNamePart(const FString& Raw)
	{
		FString Out = Raw.TrimStartAndEnd();
		for (TCHAR& Char : Out)
		{
			if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('-')) Char = TEXT('_');
		}
		return Out;
	}

	/** {ActorLabel}_{GraphName}_{Id}; see UPCGGetActorBakeSaveParametersSettings::DefaultBaseName. */
	FString DeriveSaveParametersBaseName(const AActor* Actor, const UPCGComponent* Component, const UPCGGraph* Graph)
	{
		FString Label;
		FString Identity;
		if (Actor)
		{
#if WITH_EDITOR
			Label = Actor->GetActorLabel(/*bCreateIfNone=*/false);
			if (Actor->GetActorGuid().IsValid()) Identity = Actor->GetActorGuid().ToString(EGuidFormats::Digits);
#endif
			if (Label.IsEmpty()) Label = Actor->GetName();
			if (Identity.IsEmpty()) Identity = Actor->GetPathName();
		}
		else if (Component)
		{
			Label = Component->GetName();
			Identity = Component->GetPathName();
		}
		if (Component) Identity += TEXT("|") + Component->GetName();
		const FString GraphName = Graph ? Graph->GetName() : FString(TEXT("PCG"));
		return FString::Printf(TEXT("%s_%s_%08X"), *SanitizeSaveParametersNamePart(Label), *SanitizeSaveParametersNamePart(GraphName), FCrc::StrCrc32(*Identity));
	}

	/**
	 * Self or Source Actor. Returns false only for an error already logged: a Source Actor that is set but does not
	 * resolve to a loaded actor (outside Node Settings mode). A null actor with true means "no actor".
	 */
	bool ResolveSaveParametersSourceActor(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings, AActor*& OutActor, const UPCGComponent*& OutComponent)
	{
		OutActor = nullptr;
		OutComponent = nullptr;
		if (Settings.bUseSelf)
		{
			OutComponent = UPCGBlueprintHelpers::GetOriginalComponent(*Context);
			OutActor = OutComponent ? OutComponent->GetOwner() : Context->GetTypedExecutionTarget<AActor>();
			return true;
		}
		OutActor = Settings.SourceActor.Get();
		if (!OutActor && !Settings.SourceActor.IsNull() && Settings.SaveParametersSource != EPCGUtilsSaveParametersSource::NodeSettings)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingActor", "{0}: Source Actor '{1}' does not resolve to a loaded actor."), SaveParametersNodeName(Settings), FText::FromString(Settings.SourceActor.ToString())), Context);
			return false;
		}
		return true;
	}

	enum class ESaveParametersActorRead : uint8 { Missing, Found, Error };

	ESaveParametersActorRead ReadSaveParametersActorFromData(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings, const UPCGData* Data, int32 Index, AActor*& OutActor)
	{
		const FName Name = Settings.SourceActorAttributeName;
		const UPCGMetadata* Metadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttributeBase* Attribute = Domain ? Domain->GetConstAttribute(Name) : nullptr;
		if (!Attribute) return ESaveParametersActorRead::Missing;
		const PCGMetadataEntryKey Key = Domain->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey;
		FSoftObjectPath Path;
		if (Attribute->GetTypeId() == PCG::Private::MetadataTypes<FSoftObjectPath>::Id)
		{
			Path = static_cast<const FPCGMetadataAttribute<FSoftObjectPath>*>(Attribute)->GetValueFromItemKey(Key);
		}
		else if (Attribute->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id)
		{
			Path = FSoftObjectPath(static_cast<const FPCGMetadataAttribute<FString>*>(Attribute)->GetValueFromItemKey(Key));
		}
		else
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WrongActorAttributeType", "{0}: input {1}, @Data.{2} has type {3}; expected Soft Object Path or String naming a loaded actor."), SaveParametersNodeName(Settings), FText::AsNumber(Index), FText::FromName(Name), StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(Attribute->GetTypeId())), Context);
			return ESaveParametersActorRead::Error;
		}
		if (Path.IsNull()) return ESaveParametersActorRead::Missing;
		UObject* Object = Path.ResolveObject();
		if (!Object)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnresolvedActorAttribute", "{0}: input {1}, @Data.{2} is '{3}', which is not a loaded object; the node never loads one."), SaveParametersNodeName(Settings), FText::AsNumber(Index), FText::FromName(Name), FText::FromString(Path.ToString())), Context);
			return ESaveParametersActorRead::Error;
		}
		OutActor = Cast<AActor>(Object);
		if (!OutActor)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotAnActorAttribute", "{0}: input {1}, @Data.{2} is '{3}' of class {4}; expected an actor."), SaveParametersNodeName(Settings), FText::AsNumber(Index), FText::FromName(Name), FText::FromString(Path.ToString()), FText::FromString(Object->GetClass()->GetName())), Context);
			return ESaveParametersActorRead::Error;
		}
		return ESaveParametersActorRead::Found;
	}

	/** Base name and folder for one source actor (may be null). Logs the exact failed invariant and returns false on error. */
	bool ResolveSaveParametersBase(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings, const AActor* Actor, const UPCGComponent* Component, FSaveParametersBase& Out)
	{
		const FText Node = SaveParametersNodeName(Settings);
		const EPCGUtilsSaveParametersSource Source = Settings.SaveParametersSource;
		if (Source != EPCGUtilsSaveParametersSource::NodeSettings)
		{
			const FProperty* Property = Actor ? Actor->GetClass()->FindPropertyByName(TEXT("BakeSettings")) : nullptr;
			if (Property)
			{
				const FStructProperty* Struct = CastField<FStructProperty>(Property);
				if (!Struct || Struct->Struct != FPCGUtilsBakeSettings::StaticStruct())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WrongSettingsType", "{0}: actor '{1}' has BakeSettings of type '{2}'; expected FPCGUtilsBakeSettings."), Node, FText::FromString(Actor->GetPathName()), FText::FromString(Property->GetCPPType())), Context);
					return false;
				}
				const FPCGUtilsBakeSettings* Bake = Struct->ContainerPtrToValuePtr<FPCGUtilsBakeSettings>(Actor);
				if (Bake->BakedAssetSaveName.IsEmpty())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EmptyBaseName", "{0}: BakeSettings.BakedAssetSaveName is empty on actor '{1}'; expected an asset name."), Node, FText::FromString(Actor->GetPathName())), Context);
					return false;
				}
				Out.Folder = NormalizeSaveParametersFolder(Bake->BakedAssetSavePath.Path);
				if (Out.Folder.IsEmpty())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EmptyDirectory", "{0}: BakeSettings.BakedAssetSavePath is empty on actor '{1}'; expected a long package folder such as /Game/Baked."), Node, FText::FromString(Actor->GetPathName())), Context);
					return false;
				}
				Out.BaseName = Bake->BakedAssetSaveName;
				return true;
			}
			if (Source == EPCGUtilsSaveParametersSource::RequireBakeSettings)
			{
				PCGLog::LogErrorOnGraph(!Actor
					? (Settings.bUseSelf
						? FText::Format(LOCTEXT("MissingSelf", "{0}: Self has no source actor; execute from an actor's PCG component or disable Use Self and select a loaded Source Actor."), Node)
						: FText::Format(LOCTEXT("NoSourceActor", "{0}: Source Actor is not set; Save Parameters Source is Bake Settings Required."), Node))
					: FText::Format(LOCTEXT("MissingSettings", "{0}: actor '{1}' has no BakeSettings property; Save Parameters Source is Bake Settings Required."), Node, FText::FromString(Actor->GetPathName())), Context);
				return false;
			}
		}

		const bool bProjectFolder = Settings.DefaultSavePath.TrimStartAndEnd().IsEmpty();
		Out.Folder = NormalizeSaveParametersFolder(bProjectFolder ? GetDefault<UPCGUtilsSettings>()->DefaultAssetSavePath.Path : Settings.DefaultSavePath);
		if (Out.Folder.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EmptyFallbackFolder", "{0}: Default Save Path is empty and Project Settings > PCGUtils > Default Asset Save Path is empty; expected a long package folder such as /Game/Baked."), Node), Context);
			return false;
		}
		Out.BaseName = Settings.DefaultBaseName.TrimStartAndEnd();
		if (Out.BaseName.IsEmpty())
		{
			if (!Actor && !Component)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NothingToDeriveFrom", "{0}: Default Base Name is empty and there is no source actor or PCG component to derive a name from; set Default Base Name."), Node), Context);
				return false;
			}
			const UPCGGraph* Graph = Component ? Component->GetGraph() : nullptr;
			if (!Graph && Context->Node) Graph = Context->Node->GetGraph();
			Out.BaseName = DeriveSaveParametersBaseName(Actor, Component, Graph);
		}
		return true;
	}

	FString ReadSaveParametersLabel(FPCGContext* Context, const UPCGGetActorBakeSaveParametersSettings& Settings, const UPCGData* Data, int32 Index)
	{
		const FName Name = Settings.AssetLabelAttributeName;
		const UPCGMetadata* Metadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttributeBase* Attribute = Domain ? Domain->GetConstAttribute(Name) : nullptr;
		if (!Attribute) return {};
		const PCGMetadataEntryKey Key = Domain->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey;
		if (Attribute->GetTypeId() == PCG::Private::MetadataTypes<FString>::Id)
		{
			return static_cast<const FPCGMetadataAttribute<FString>*>(Attribute)->GetValueFromItemKey(Key);
		}
		if (Attribute->GetTypeId() == PCG::Private::MetadataTypes<FName>::Id)
		{
			const FName Label = static_cast<const FPCGMetadataAttribute<FName>*>(Attribute)->GetValueFromItemKey(Key);
			return Label.IsNone() ? FString() : Label.ToString();
		}
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("WrongLabelType", "{0}: input {1}, @Data.{2} has type {3}; expected String or Name. Using the base name without this label."), SaveParametersNodeName(Settings), FText::AsNumber(Index), FText::FromName(Name), StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(Attribute->GetTypeId())), Context);
		return {};
	}
}

void UPCGGetActorBakeSaveParametersSettings::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
}

void UPCGGetActorBakeSaveParametersSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) && GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::SaveParametersSource)
	{
		ApplyLegacyLoadDefaults();
	}
}

void UPCGGetActorBakeSaveParametersSettings::ApplyLegacyLoadDefaults()
{
	SaveParametersSource = EPCGUtilsSaveParametersSource::RequireBakeSettings;
	if (bUseInputData)
	{
		// Asset Label was hidden and ignored in input mode; it is now appended there.
		AssetLabel.Empty();
	}
}

FString UPCGGetActorBakeSaveParametersSettings::GetAdditionalTitleInformation() const
{
	// The title already implies Bake Settings Required (Get Actor Bake) or the default (the other two titles).
	const bool bTitleSaysIt = SaveParametersSource == EPCGUtilsSaveParametersSource::PreferBakeSettings
		|| (!HasDynamicPins() && SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings);
	return bTitleSaysIt ? FString() : StaticEnum<EPCGUtilsSaveParametersSource>()->GetDisplayNameTextByValue(static_cast<int64>(SaveParametersSource)).ToString();
}

#if WITH_EDITOR
FName UPCGGetActorBakeSaveParametersSettings::GetDefaultNodeName() const
{
	if (HasDynamicPins()) return TEXT("WriteSaveParameters");
	return SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings ? FName(TEXT("GetActorBakeSaveParameters")) : FName(TEXT("GetSaveParameters"));
}

FText UPCGGetActorBakeSaveParametersSettings::GetDefaultNodeTitle() const
{
	if (HasDynamicPins()) return LOCTEXT("WriteTitle", "Param | Write Save Parameters");
	return SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings
		? LOCTEXT("Title", "Param | Get Actor Bake Save Parameters")
		: LOCTEXT("GetTitle", "Param | Get Save Parameters");
}

FText UPCGGetActorBakeSaveParametersSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Works out the save name, folder and soft reference for a baked asset from the source actor's BakeSettings, or from this node's Default Save Path and Default Base Name when there are none. Optional labels are appended to the name. Outputs AssetName (String), AssetPath (String) and Asset (Soft Object Path), on each input's @Data or as an Attribute Set. No asset is saved or loaded.");
}

EPCGChangeType UPCGGetActorBakeSaveParametersSettings::GetChangeTypeForProperty(FPropertyChangedEvent& Event) const
{
	EPCGChangeType Change = Super::GetChangeTypeForProperty(Event);
	const FName Name = Event.GetMemberPropertyName();
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGGetActorBakeSaveParametersSettings, bUseInputData)
		|| Name == GET_MEMBER_NAME_CHECKED(UPCGGetActorBakeSaveParametersSettings, bWriteToDataDomain))
	{
		Change |= EPCGChangeType::Structural;
	}
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGGetActorBakeSaveParametersSettings, SaveParametersSource))
	{
		Change |= EPCGChangeType::Cosmetic;
	}
	return Change;
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGGetActorBakeSaveParametersSettings::GetPreconfiguredInfo() const
{
	TArray<FPCGPreConfiguredSettingsInfo> Infos;
	Infos.Emplace(static_cast<int32>(EPreset::GetActorBakeSaveParameters), LOCTEXT("ActorPreset", "Param | Get Actor Bake Save Parameters"),
		LOCTEXT("ActorPresetTip", "One Attribute Set with AssetName, AssetPath and Asset read from the actor's BakeSettings. Errors when the actor has none."));
	Infos.Emplace(static_cast<int32>(EPreset::WriteSaveParameters), LOCTEXT("WritePreset", "Param | Write Save Parameters"),
		LOCTEXT("WritePresetTip", "Adds AssetName, AssetPath and Asset to each input's @Data, any data type, from the actor's BakeSettings or this node's fallback folder and name."),
		LOCTEXT("WritePresetHints", "BakeMesh GetSaveProperties GetAssetSaveName GetAssetSavePath"));
	return Infos;
}

void UPCGGetActorBakeSaveParametersSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& Info)
{
	if (Info.PreconfiguredIndex == static_cast<int32>(EPreset::GetActorBakeSaveParameters))
	{
		bUseInputData = false;
		bWriteToDataDomain = false;
		SaveParametersSource = EPCGUtilsSaveParametersSource::RequireBakeSettings;
	}
	else if (ensureMsgf(Info.PreconfiguredIndex == static_cast<int32>(EPreset::WriteSaveParameters), TEXT("Unknown save parameters preconfiguration index: %d"), Info.PreconfiguredIndex))
	{
		bUseInputData = true;
		bWriteToDataDomain = true;
		SaveParametersSource = EPCGUtilsSaveParametersSource::PreferBakeSettings;
	}
}
#endif

TArray<FPCGPinProperties> UPCGGetActorBakeSaveParametersSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (bUseInputData)
	{
		Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Any, true, true,
			LOCTEXT("InTooltip", "Any data with a @Data domain, optionally carrying a @Data label. Each input produces one output dataset.")).SetRequiredPin();
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGGetActorBakeSaveParametersSettings::OutputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, HasDynamicPins() ? EPCGDataType::Any : EPCGDataType::Param, true, bUseInputData)};
}

FPCGDataTypeIdentifier UPCGGetActorBakeSaveParametersSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	if (!InPin || !HasDynamicPins()
		|| InPin->Properties.Label != (InPin->IsOutputPin() ? PCGPinConstants::DefaultOutputLabel : PCGPinConstants::DefaultInputLabel))
	{
		return InPin ? Super::GetCurrentPinTypesID(InPin) : FPCGDataTypeIdentifier{EPCGDataType::Any};
	}
	// Bidirectional inference can visit this node again through a neighboring dynamic node or a cycle.
	static thread_local TSet<const UPCGGetActorBakeSaveParametersSettings*> Resolving;
	if (Resolving.Contains(this)) return EPCGDataType::Any;
	Resolving.Add(this);
	ON_SCOPE_EXIT { Resolving.Remove(this); };
	const FPCGDataTypeIdentifier InputTypes = GetTypeUnionIDOfIncidentEdges(PCGPinConstants::DefaultInputLabel);
	if (InputTypes.IsValid() && InputTypes != FPCGDataTypeIdentifier{EPCGDataType::Any}) return InputTypes;
	const UPCGNode* Node = Cast<UPCGNode>(GetOuter());
	const UPCGPin* Output = Node ? Node->GetOutputPin(PCGPinConstants::DefaultOutputLabel) : nullptr;
	TArray<FPCGDataTypeIdentifier> Types;
	PCGSettingsHelpers::FPinTypeScopeHelper Scope;
	if (Output)
	{
		for (const UPCGEdge* Edge : Output->Edges)
		{
			const UPCGPin* Other = Edge ? Edge->GetOtherPin(Output) : nullptr;
			const FPCGDataTypeIdentifier Type = Scope.GetCurrentPinTypeID(Other);
			if (Type.IsValid() && Type != FPCGDataTypeIdentifier{EPCGDataType::Any}) Types.AddUnique(Type);
		}
	}
	return Types.IsEmpty() ? FPCGDataTypeIdentifier{EPCGDataType::Any} : FPCGDataTypeIdentifier::Construct(Types);
}

FPCGElementPtr UPCGGetActorBakeSaveParametersSettings::CreateElement() const
{
	return MakeShared<FPCGGetActorBakeSaveParametersElement>();
}

bool FPCGGetActorBakeSaveParametersElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	using namespace PCGActorBakeSaveParametersPrivate;
	const auto* Settings = Context->GetInputSettings<UPCGGetActorBakeSaveParametersSettings>();
	check(Settings);
	const FText Node = SaveParametersNodeName(*Settings);
	if (!ValidateSaveParametersNames(Context, *Settings))
	{
		ForwardUnchanged(Context, *Settings);
		return true;
	}
	AActor* DefaultActor = nullptr;
	const UPCGComponent* DefaultComponent = nullptr;
	if (!ResolveSaveParametersSourceActor(Context, *Settings, DefaultActor, DefaultComponent))
	{
		ForwardUnchanged(Context, *Settings);
		return true;
	}

	const bool bPerInputActor = Settings->bUseInputData && Settings->bReadSourceActorFromData;
	// The node-level base is resolved once. Without per-input actors it is resolved up front, so a missing actor
	// or bake setting is reported even when no data arrives (the original behaviour).
	TOptional<FSaveParametersBase> DefaultBase;
	bool bDefaultBaseFailed = false;
	auto GetDefaultBase = [&]() -> const FSaveParametersBase*
	{
		if (!DefaultBase.IsSet() && !bDefaultBaseFailed)
		{
			FSaveParametersBase Base;
			if (ResolveSaveParametersBase(Context, *Settings, DefaultActor, DefaultComponent, Base)) DefaultBase = MoveTemp(Base);
			else bDefaultBaseFailed = true;
		}
		return DefaultBase.GetPtrOrNull();
	};
	if (!bPerInputActor && !GetDefaultBase())
	{
		ForwardUnchanged(Context, *Settings);
		return true;
	}

	TArray<FPCGTaggedData> Inputs;
	if (Settings->bUseInputData) Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	else Inputs.Emplace();
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const FPCGTaggedData& Input = Inputs[Index];
		if (Settings->bUseInputData && !Input.Data) continue;

		const FSaveParametersBase* Base = nullptr;
		FSaveParametersBase InputBase;
		AActor* DataActor = nullptr;
		const ESaveParametersActorRead ActorRead = bPerInputActor
			? ReadSaveParametersActorFromData(Context, *Settings, Input.Data, Index, DataActor) : ESaveParametersActorRead::Missing;
		if (ActorRead == ESaveParametersActorRead::Error)
		{
			ForwardOneUnchanged(Context, *Settings, Input);
			continue;
		}
		if (ActorRead == ESaveParametersActorRead::Found)
		{
			// The PCG component belongs to Self, not to this actor, so it does not take part in a derived name.
			const UPCGComponent* Component = DataActor == DefaultActor ? DefaultComponent : nullptr;
			if (ResolveSaveParametersBase(Context, *Settings, DataActor, Component, InputBase)) Base = &InputBase;
		}
		else
		{
			Base = GetDefaultBase();
		}
		if (!Base)
		{
			ForwardOneUnchanged(Context, *Settings, Input);
			continue;
		}

		const FString DataLabel = Settings->bUseInputData ? ReadSaveParametersLabel(Context, *Settings, Input.Data, Index) : FString();
		const FString AssetName = Base->BaseName + DataLabel + Settings->AssetLabel;
		const FString& AssetPath = Base->Folder;
		const FString ReferenceString = FString::Printf(TEXT("%s/%s.%s"), *AssetPath, *AssetName, *AssetName);
		FText Reason;
		if (!FPackageName::IsValidObjectPath(ReferenceString, &Reason))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InvalidAssetPath", "{0}: input {1} produces invalid asset reference '{2}': {3}"), Node, FText::AsNumber(Index), FText::FromString(ReferenceString), Reason), Context);
			ForwardOneUnchanged(Context, *Settings, Input);
			continue;
		}
		const FSoftObjectPath Reference(ReferenceString);
		UPCGData* Data = nullptr;
		FPCGMetadataDomain* Domain = nullptr;
		if (Settings->HasDynamicPins())
		{
			// Data without metadata cannot hold @Data; check before duplicating so nothing is allocated for it.
			if (!Input.Data->ConstMetadata())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoMetadata", "{0}: input {1} is {2}, which has no metadata, so it cannot hold @Data attributes; it is output unchanged, without save parameters."), Node, FText::AsNumber(Index), FText::FromString(Input.Data->GetClass()->GetName())), Context);
				ForwardOneUnchanged(Context, *Settings, Input);
				continue;
			}
			Data = PCGUtilsPointArray::DuplicateData(Context, Input.Data, true);
			Domain = PCGUtilsDataDomain::GetMutableDataDomain(Data);
			if (Domain) PCGUtilsDataDomain::CopyDataAttributes(Input.Data, *Domain);
		}
		else
		{
			Data = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
			if (Data && Data->MutableMetadata()) Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		}
		if (!Domain)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnsupportedDomain", "{0}: input {1} is {2}, which does not support the @Data domain; it is output unchanged, without save parameters."), Node, FText::AsNumber(Index), FText::FromString(Input.Data ? Input.Data->GetClass()->GetName() : TEXT("null"))), Context);
			ForwardOneUnchanged(Context, *Settings, Input);
			continue;
		}
		PCGUtilsDataDomain::WriteValue(*Domain, Settings->OutputAssetNameAttribute, AssetName);
		PCGUtilsDataDomain::WriteValue(*Domain, Settings->OutputAssetPathAttribute, AssetPath);
		PCGUtilsDataDomain::WriteValue(*Domain, Settings->OutputAssetReferenceAttribute, Reference);
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = Data;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
