// Copyright Max Harris

#include "Elements/PCGAssignStaticMeshes.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGContext.h"
#include "PCGData.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGAssignStaticMeshes"

#if WITH_EDITOR
FText UPCGAssignStaticMeshesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Param | Assign Static Meshes");
}

FText UPCGAssignStaticMeshesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Assigns static mesh assets to existing Static Mesh Components, paired by label. Meshes entries give a mesh "
		"asset and a label (DynMesh | Save Static Mesh's output works as is); Targets entries give a component and a "
		"label. With Clear Unmatched, a target whose label has no mesh this run gets none.\n\n"
		"Calls SetStaticMesh directly and raises no property-changed event, so it does not re-trigger a PCG component "
		"that regenerates in editor. A component that already has its mesh is not touched.");
}
#endif

FString UPCGAssignStaticMeshesSettings::GetAdditionalTitleInformation() const
{
	// Only the non-default case earns the width.
	return MatchBy == EPCGUtilsAssignStaticMeshesMatchBy::AssetName ? FString(TEXT("By Asset Name")) : FString();
}

bool UPCGAssignStaticMeshesSettings::DoesPinSupportPassThrough(UPCGPin* InPin) const
{
	return InPin && InPin->Properties.Label == PCGAssignStaticMeshesConstants::TargetsPinLabel;
}

TArray<FPCGPinProperties> UPCGAssignStaticMeshesSettings::InputPinProperties() const
{
	using namespace PCGAssignStaticMeshesConstants;
	TArray<FPCGPinProperties> Pins;

	FPCGPinProperties& Meshes = Pins.Emplace_GetRef(MeshesPinLabel, EPCGDataType::Param);
	Meshes.SetNormalPin();
#if WITH_EDITOR
	Meshes.Tooltip = LOCTEXT("MeshesTip",
		"Optional. Attribute sets whose entries give a Static Mesh asset (Mesh Attribute) and a label. Nothing "
		"connected still runs the node, so Clear Unmatched clears every target.");
#endif

	FPCGPinProperties& Targets = Pins.Emplace_GetRef(TargetsPinLabel, EPCGDataType::Param);
	Targets.SetRequiredPin();
#if WITH_EDITOR
	Targets.Tooltip = LOCTEXT("TargetsTip",
		"Required. Attribute sets whose entries give a Static Mesh Component reference (Target Component Attribute) "
		"and a label (Target Label Attribute).");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGAssignStaticMeshesSettings::OutputPinProperties() const
{
	FPCGPinProperties Pin(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Param);
#if WITH_EDITOR
	Pin.Tooltip = LOCTEXT("OutTip",
		"The Targets attribute sets, one per input, with their attributes and tags, plus Assigned Mesh Attribute: the "
		"mesh each component has after this run.");
#endif
	return {Pin};
}

FPCGElementPtr UPCGAssignStaticMeshesSettings::CreateElement() const
{
	return MakeShared<FPCGAssignStaticMeshesElement>();
}

namespace PCGAssignStaticMeshesHelpers
{
	FText DataLabel(FName Pin, int32 DataIndex)
	{
		return FText::Format(INVTEXT("{0}[{1}]"), FText::FromName(Pin), FText::AsNumber(DataIndex));
	}

	FText EntryLabel(FName Pin, int32 DataIndex, int32 EntryIndex)
	{
		return FText::Format(LOCTEXT("EntryLabel", "{0}[{1}] entry {2}"), FText::FromName(Pin), FText::AsNumber(DataIndex),
			FText::AsNumber(EntryIndex));
	}

	/**
	 * Reads Name from every entry of Data, or once from its @Data and repeated for every entry. Logs its own exact
	 * error and returns false when the attribute is on neither, or cannot be read as T. SettingLabel names the
	 * setting that holds the name, so the user knows which one to change.
	 */
	template <typename T>
	bool ReadAssignAttribute(FPCGContext* Context, const UPCGParamData& Data, FName Pin, int32 DataIndex, FName Name,
		const FText& SettingLabel, const FText& ExpectedType, TArray<T>& OutValues)
	{
		const int32 NumEntries = static_cast<int32>(Data.ConstMetadata()->GetItemCountForChild());
		OutValues.Reset();

		auto TryRead = [&](FName DomainName, bool& bOutFound) -> bool
		{
			const FPCGAttributePropertyInputSelector Selector =
				FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(Name, DomainName);
			const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(&Data, Selector, /*bQuiet=*/true);
			const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(&Data, Selector);
			bOutFound = Accessor.IsValid() && Keys.IsValid();
			if (!bOutFound)
			{
				return false;
			}

			TArray<T> Values;
			Values.SetNum(Keys->GetNum());
			if (!Accessor->GetRange<T>(Values, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
			{
				const UEnum* TypeEnum = StaticEnum<EPCGMetadataTypes>();
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AttributeWrongType",
					"{0}: attribute '{1}' ({2}{3}) is of type {4}; expected {5}."),
					DataLabel(Pin, DataIndex), FText::FromName(Name), SettingLabel,
					DomainName.IsNone() ? FText::GetEmpty() : LOCTEXT("OnDataDomain", ", on @Data"),
					TypeEnum ? TypeEnum->GetDisplayNameTextByValue(Accessor->GetUnderlyingType()) : FText::AsNumber(Accessor->GetUnderlyingType()),
					ExpectedType), Context);
				return false;
			}

			if (DomainName.IsNone())
			{
				OutValues = MoveTemp(Values);
			}
			else
			{
				OutValues.Init(Values.IsEmpty() ? T() : Values[0], NumEntries);
			}
			return true;
		};

		bool bFound = false;
		if (TryRead(NAME_None, bFound))
		{
			return true;
		}
		if (bFound)
		{
			return false;
		}
		if (TryRead(PCGDataConstants::DataDomainName, bFound))
		{
			return true;
		}
		if (!bFound)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AttributeMissing",
				"{0}: attribute '{1}' ({2}) is missing; it is on neither the entries nor @Data."),
				DataLabel(Pin, DataIndex), FText::FromName(Name), SettingLabel), Context);
		}
		return false;
	}

	/** One label's mesh, from the Meshes pin. */
	struct FMeshEntry
	{
		/** Null when the asset failed to load: its targets are then left alone, not cleared. */
		UStaticMesh* Mesh = nullptr;
		FSoftObjectPath Path;
		int32 DataIndex = 0;
		int32 EntryIndex = 0;
		bool bMatched = false;
	};

	bool ValidateAssignAttributeName(FPCGContext* Context, FName Name, const FText& SettingLabel)
	{
		if (Name.IsNone())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SettingNone", "{0} is None; it must name an attribute."), SettingLabel), Context);
			return false;
		}
		if (!FPCGMetadataAttributeBase::IsValidName(Name))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SettingInvalid", "{0} '{1}' is not a valid PCG attribute name."),
				SettingLabel, FText::FromName(Name)), Context);
			return false;
		}
		return true;
	}

	/**
	 * SetStaticMesh refuses a registered Static component once the world has begun play (it logs to the PIE message
	 * log and returns false). Unregistering around the call is the engine-sanctioned way through: an unregistered
	 * component accepts dynamic data changes. No property-changed event is raised either way. In an editor world
	 * play never begins, so this path is runtime only.
	 */
	bool SetComponentMesh(UStaticMeshComponent& Component, UStaticMesh* Mesh)
	{
		const UWorld* World = Component.GetWorld();
		const bool bStaticBlocked = World && World->HasBegunPlay() && Component.GetOwner() && Component.IsRegistered() &&
			Component.GetMobility() == EComponentMobility::Static && !Component.IsOwnerRunningUserConstructionScript();
		if (bStaticBlocked)
		{
			Component.UnregisterComponent();
		}
		const bool bChanged = Component.SetStaticMesh(Mesh);
		if (bStaticBlocked)
		{
			Component.RegisterComponent();
		}
		return bChanged;
	}
}

FPCGUtilsAssignStaticMeshesResult FPCGAssignStaticMeshesElement::Assign(FPCGContext* Context, const UPCGAssignStaticMeshesSettings& Settings,
	const TArray<FPCGTaggedData>& MeshInputs, const TArray<FPCGTaggedData>& TargetInputs, TArray<FPCGTaggedData>& OutOutputs)
{
	using namespace PCGAssignStaticMeshesHelpers;
	using namespace PCGAssignStaticMeshesConstants;

	FPCGUtilsAssignStaticMeshesResult Result;

	const FText MeshAttributeLabel = LOCTEXT("MeshAttributeLabel", "Mesh Attribute");
	const FText MeshLabelAttributeLabel = LOCTEXT("MeshLabelAttributeLabel", "Mesh Label Attribute");
	const FText TargetComponentLabel = LOCTEXT("TargetComponentLabel", "Target Component Attribute");
	const FText TargetLabelLabel = LOCTEXT("TargetLabelLabel", "Target Label Attribute");
	const FText AssignedMeshLabel = LOCTEXT("AssignedMeshLabel", "Assigned Mesh Attribute");
	const FText PathType = LOCTEXT("PathType", "Soft Object Path or String");
	const FText LabelType = LOCTEXT("LabelType", "Name or String");
	const bool bMatchByAttribute = Settings.MatchBy == EPCGUtilsAssignStaticMeshesMatchBy::Attribute;

	// Settings first, each on its own. A broken setting touches nothing: clearing every target because a name was
	// mistyped would throw away the level's meshes.
	bool bSettingsValid = ValidateAssignAttributeName(Context, Settings.MeshAttribute, MeshAttributeLabel);
	if (bMatchByAttribute)
	{
		bSettingsValid &= ValidateAssignAttributeName(Context, Settings.MeshLabelAttribute, MeshLabelAttributeLabel);
	}
	bSettingsValid &= ValidateAssignAttributeName(Context, Settings.TargetComponentAttribute, TargetComponentLabel);
	bSettingsValid &= ValidateAssignAttributeName(Context, Settings.TargetLabelAttribute, TargetLabelLabel);
	bSettingsValid &= ValidateAssignAttributeName(Context, Settings.AssignedMeshAttribute, AssignedMeshLabel);
	if (!bSettingsValid)
	{
		return Result;
	}

	// --- Meshes: label -> mesh. A Meshes data set that cannot be read at all also blocks clearing, since one of its
	// labels might have been meant for any target.
	TMap<FString, FMeshEntry> MeshByLabel;
	bool bAllMeshDataRead = true;
	for (int32 DataIndex = 0; DataIndex < MeshInputs.Num(); ++DataIndex)
	{
		const UPCGParamData* Data = Cast<UPCGParamData>(MeshInputs[DataIndex].Data);
		if (!Data)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshesNotParam", "{0} is {1}; expected an attribute set."),
				DataLabel(MeshesPinLabel, DataIndex),
				FText::FromString(MeshInputs[DataIndex].Data ? MeshInputs[DataIndex].Data->GetClass()->GetName() : TEXT("null"))), Context);
			bAllMeshDataRead = false;
			continue;
		}

		TArray<FSoftObjectPath> Paths;
		if (!ReadAssignAttribute(Context, *Data, MeshesPinLabel, DataIndex, Settings.MeshAttribute, MeshAttributeLabel, PathType, Paths))
		{
			bAllMeshDataRead = false;
			continue;
		}
		TArray<FString> Labels;
		if (bMatchByAttribute &&
			!ReadAssignAttribute(Context, *Data, MeshesPinLabel, DataIndex, Settings.MeshLabelAttribute, MeshLabelAttributeLabel, LabelType, Labels))
		{
			bAllMeshDataRead = false;
			continue;
		}

		for (int32 EntryIndex = 0; EntryIndex < Paths.Num(); ++EntryIndex)
		{
			const FSoftObjectPath& Path = Paths[EntryIndex];
			if (Path.IsNull())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshPathEmpty", "{0}: attribute '{1}' (Mesh Attribute) is empty; expected a Static Mesh asset path."),
					EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromName(Settings.MeshAttribute)), Context);
				bAllMeshDataRead = false;
				continue;
			}

			FString Label = bMatchByAttribute ? Labels[EntryIndex].TrimStartAndEnd() : Path.GetAssetName();
			if (Label.IsEmpty())
			{
				if (bMatchByAttribute)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshLabelEmpty", "{0}: attribute '{1}' (Mesh Label Attribute) is empty; each mesh needs a label."),
						EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromName(Settings.MeshLabelAttribute)), Context);
				}
				else
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshAssetNameEmpty",
						"{0}: mesh path '{1}' names no asset (Match By is Asset Name, so the label would be empty)."),
						EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromString(Path.ToString())), Context);
				}
				bAllMeshDataRead = false;
				continue;
			}

			if (const FMeshEntry* First = MeshByLabel.Find(Label))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshLabelDuplicate",
					"{0}: label '{1}' is already used by {2}; each mesh label must be unique. The first one ('{3}') is used, '{4}' is ignored."),
					EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromString(Label),
					EntryLabel(MeshesPinLabel, First->DataIndex, First->EntryIndex),
					FText::FromString(First->Path.ToString()), FText::FromString(Path.ToString())), Context);
				continue;
			}

			// Synchronous load: the node runs on the game thread anyway, and the meshes were usually saved moments
			// ago by Save Static Mesh, so they are already in memory and ResolveObject finds them.
			UObject* Loaded = Path.ResolveObject();
			if (!Loaded)
			{
				Loaded = Path.TryLoad();
			}

			FMeshEntry& Entry = MeshByLabel.Add(Label);
			Entry.Path = Path;
			Entry.DataIndex = DataIndex;
			Entry.EntryIndex = EntryIndex;
			if (!Loaded)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshNotLoaded",
					"{0}: mesh '{1}' (label '{2}') could not be loaded; targets with this label are left unchanged."),
					EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromString(Path.ToString()), FText::FromString(Label)), Context);
			}
			else if (UStaticMesh* Mesh = Cast<UStaticMesh>(Loaded))
			{
				Entry.Mesh = Mesh;
			}
			else
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MeshWrongClass",
					"{0}: '{1}' (label '{2}') is a {3}, not a Static Mesh; targets with this label are left unchanged."),
					EntryLabel(MeshesPinLabel, DataIndex, EntryIndex), FText::FromString(Path.ToString()), FText::FromString(Label),
					FText::FromString(Loaded->GetClass()->GetName())), Context);
			}
		}
	}

	const bool bClearUnmatched = Settings.bClearUnmatched && bAllMeshDataRead;
	if (Settings.bClearUnmatched && !bAllMeshDataRead)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("ClearSkipped",
			"Clear Unmatched was skipped this run because some Meshes entries could not be read (see the errors above); "
			"targets without a mesh are left unchanged."), Context);
	}

	// --- Targets.
	struct FTargetSeen
	{
		int32 DataIndex;
		int32 EntryIndex;
	};
	TMap<FString, FTargetSeen> TargetByLabel;

	for (int32 DataIndex = 0; DataIndex < TargetInputs.Num(); ++DataIndex)
	{
		const FPCGTaggedData& Input = TargetInputs[DataIndex];
		const UPCGParamData* Data = Cast<UPCGParamData>(Input.Data);
		if (!Data)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetsNotParam", "{0} is {1}; expected an attribute set."),
				DataLabel(TargetsPinLabel, DataIndex), FText::FromString(Input.Data ? Input.Data->GetClass()->GetName() : TEXT("null"))), Context);
			continue;
		}

		const int32 NumEntries = static_cast<int32>(Data->ConstMetadata()->GetItemCountForChild());
		TArray<FSoftObjectPath> Assigned;
		Assigned.SetNum(NumEntries);

		TArray<FSoftObjectPath> References;
		TArray<FString> Labels;
		// Both are read (and both reported) before giving up on the data set.
		const bool bReferencesRead = ReadAssignAttribute(Context, *Data, TargetsPinLabel, DataIndex, Settings.TargetComponentAttribute, TargetComponentLabel, PathType, References);
		const bool bLabelsRead = ReadAssignAttribute(Context, *Data, TargetsPinLabel, DataIndex, Settings.TargetLabelAttribute, TargetLabelLabel, LabelType, Labels);
		if (!bReferencesRead || !bLabelsRead)
		{
			Result.NumSkipped += NumEntries;
		}
		else
		{
			for (int32 EntryIndex = 0; EntryIndex < NumEntries; ++EntryIndex)
			{
				const FText Where = EntryLabel(TargetsPinLabel, DataIndex, EntryIndex);
				const FString Label = Labels[EntryIndex].TrimStartAndEnd();
				if (Label.IsEmpty())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetLabelEmpty", "{0}: attribute '{1}' (Target Label Attribute) is empty; each target needs a label."),
						Where, FText::FromName(Settings.TargetLabelAttribute)), Context);
					++Result.NumSkipped;
					continue;
				}
				if (const FTargetSeen* First = TargetByLabel.Find(Label))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetLabelDuplicate",
						"{0}: label '{1}' is already used by {2}; each target label must be unique. This target is left unchanged."),
						Where, FText::FromString(Label), EntryLabel(TargetsPinLabel, First->DataIndex, First->EntryIndex)), Context);
					++Result.NumSkipped;
					continue;
				}
				TargetByLabel.Add(Label, {DataIndex, EntryIndex});

				const FSoftObjectPath& Reference = References[EntryIndex];
				if (Reference.IsNull())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetReferenceEmpty",
						"{0}: attribute '{1}' (Target Component Attribute) is empty for label '{2}'; expected a Static Mesh Component reference."),
						Where, FText::FromName(Settings.TargetComponentAttribute), FText::FromString(Label)), Context);
					++Result.NumSkipped;
					continue;
				}

				UObject* Resolved = Reference.ResolveObject();
				if (!Resolved)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetUnresolved",
						"{0}: component reference '{1}' (label '{2}') does not resolve to a loaded object."),
						Where, FText::FromString(Reference.ToString()), FText::FromString(Label)), Context);
					++Result.NumSkipped;
					continue;
				}
				UStaticMeshComponent* Component = Cast<UStaticMeshComponent>(Resolved);
				if (!Component)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TargetWrongClass",
						"{0}: '{1}' (label '{2}') is a {3}, not a Static Mesh Component."),
						Where, FText::FromString(Reference.ToString()), FText::FromString(Label), FText::FromString(Resolved->GetClass()->GetName())), Context);
					++Result.NumSkipped;
					continue;
				}

				UStaticMesh* Desired = nullptr;
				bool bApply = false;
				if (FMeshEntry* MeshEntry = MeshByLabel.Find(Label))
				{
					MeshEntry->bMatched = true;
					Desired = MeshEntry->Mesh;
					// A mesh that failed to load was reported already; keep what the component has.
					bApply = MeshEntry->Mesh != nullptr;
				}
				else
				{
					bApply = bClearUnmatched;
				}

				if (!bApply)
				{
					++Result.NumSkipped;
				}
				else if (Component->GetStaticMesh() == Desired)
				{
					// Unchanged: no call, no dirtying, nothing for anything to notice.
					++Result.NumUnchanged;
				}
				else if (SetComponentMesh(*Component, Desired))
				{
					++Result.NumChanged;
#if WITH_EDITOR
					const UWorld* World = Component->GetWorld();
					if (Settings.bMarkPackageDirty && World && !World->IsGameWorld())
					{
						// Sets the package's dirty flag only: no Modify(), no transaction, no property-changed event.
						Component->MarkPackageDirty();
					}
#endif
				}
				else
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SetFailed",
						"{0}: Set Static Mesh refused '{1}' on component '{2}' (label '{3}')."),
						Where, FText::FromString(Desired ? Desired->GetPathName() : TEXT("None")), FText::FromString(Component->GetPathName()),
						FText::FromString(Label)), Context);
					++Result.NumSkipped;
				}

				if (const UStaticMesh* Now = Component->GetStaticMesh())
				{
					Assigned[EntryIndex] = FSoftObjectPath(Now);
				}
			}
		}

		// The output is the input, mutated: same metadata (every domain) and tags, plus the assigned mesh.
		UPCGParamData* Output = Data->DuplicateData(Context, /*bInitializeMetadata=*/true);
		Output->MutableMetadata()->FindOrCreateAttribute<FSoftObjectPath>(Settings.AssignedMeshAttribute, FSoftObjectPath(),
			/*bAllowsInterpolation=*/false, /*bOverrideParent=*/true, /*bOverwriteIfTypeMismatch=*/true);
		if (NumEntries > 0)
		{
			const FPCGAttributePropertyOutputSelector Selector =
				FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyOutputSelector>(Settings.AssignedMeshAttribute);
			const TUniquePtr<IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateAccessor(Output, Selector);
			const TUniquePtr<IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateKeys(Output, Selector);
			if (!Accessor || !Keys || !Accessor->SetRange<FSoftObjectPath>(Assigned, 0, *Keys))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OutputWriteFailed", "{0}: could not write attribute '{1}' (Assigned Mesh Attribute) on the output."),
					DataLabel(TargetsPinLabel, DataIndex), FText::FromName(Settings.AssignedMeshAttribute)), Context);
			}
		}

		FPCGTaggedData& Out = OutOutputs.Emplace_GetRef(Input);
		Out.Data = Output;
		Out.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	// Meshes nobody asked for: a warning, the mesh is simply not used.
	for (const TPair<FString, FMeshEntry>& Pair : MeshByLabel)
	{
		if (!Pair.Value.bMatched)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MeshUnmatched",
				"{0}: label '{1}' (mesh '{2}') has no target with that label; the mesh is not assigned."),
				EntryLabel(MeshesPinLabel, Pair.Value.DataIndex, Pair.Value.EntryIndex), FText::FromString(Pair.Key),
				FText::FromString(Pair.Value.Path.ToString())), Context);
		}
	}

	return Result;
}

bool FPCGAssignStaticMeshesElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGAssignStaticMeshesElement::Execute);
	check(Context);
	const UPCGAssignStaticMeshesSettings* Settings = Context->GetInputSettings<UPCGAssignStaticMeshesSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> Meshes = Context->InputData.GetInputsByPin(PCGAssignStaticMeshesConstants::MeshesPinLabel);
	const TArray<FPCGTaggedData> Targets = Context->InputData.GetInputsByPin(PCGAssignStaticMeshesConstants::TargetsPinLabel);
	Assign(Context, *Settings, Meshes, Targets, Context->OutputData.TaggedData);
	return true;
}

#undef LOCTEXT_NAMESPACE
