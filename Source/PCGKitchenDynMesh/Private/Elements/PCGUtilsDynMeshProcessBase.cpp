#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"

#include "Data/PCGUtilsDynMeshData.h"

#include "Geometry/PCGUtilsDynMeshContentHash.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "Geometry/PCGUtilsDynMeshResultCache.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Helpers/PCGUtilsWorkUnits.h"
#include "Pieces/PCGUtilsDynMeshPieceProvider.h"
#include "PCGUtilsDynMesh.h"

#include "Algo/StableSort.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GameFramework/Actor.h"
#include "PCGUtilsCustomVersion.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Materials/MaterialInterface.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGNode.h"
#include "Serialization/ArchiveCrc32.h"
#include "Settings/PCGUtilsDynMeshSettings.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshProcessBase"

#if WITH_EDITOR
void UPCGUtilsDynMeshProcessBaseSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
	TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		InOutNode->RenameInputPin(TEXT("Selection Factory"), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	}
}

TArray<FPCGSettingsOverridableParam> UPCGUtilsDynMeshProcessBaseSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

void UPCGUtilsDynMeshProcessBaseSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Outputs that became on by default must load as they were saved. A node saved before then never wrote the old
	// default (off), so it is put back here, before the saved properties are read; a value the node did save (Result
	// on) then overrides it. Only for real loads of saved data: duplication and undo carry current values.
	// Saves from the window when they were on by default (2026-12-09 to 2026-12-10) never wrote "on" either, so they get
	// it back the same way now that the defaults are off again.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject))
	{
		const int32 Version = Ar.CustomVer(FPCGUtilsCustomVersion::GUID);
		if (Version < FPCGUtilsCustomVersion::SelectorOutputsOnByDefault)
		{
			ApplySelectorOutputLegacyLoadDefaults();
		}
		else if (Version < FPCGUtilsCustomVersion::SelectorOutputsMeaningfulDefaults)
		{
			ApplySelectorOutputOnByDefaultLoadDefaults();
		}
	}
	Super::Serialize(Ar);
}

UPCGUtilsDynMeshProcessBaseSettings::UPCGUtilsDynMeshProcessBaseSettings()
{
	// Off for new nodes (2026-12-10): the Selected pin only means something once a Selector is wired, so it is asked for,
	// not shown by default. Nodes saved while it was on by default keep it; see ApplySelectorOutputOnByDefaultLoadDefaults.
	SelectedOutput.bEnabled = false;
}

void UPCGUtilsDynMeshProcessBaseSettings::ApplySelectorOutputLegacyLoadDefaults()
{
	SelectedOutput.bEnabled = false;
}

void UPCGUtilsDynMeshProcessBaseSettings::ApplySelectorOutputOnByDefaultLoadDefaults()
{
	SelectedOutput.bEnabled = true;
}

void UPCGUtilsDynMeshProcessBaseSettings::PostInitProperties()
{
	Super::PostInitProperties();
	// SupportsParallelInputs() is per class, so it can be read once here (virtual calls are safe by now).
	bShowDisableParallelInputs = SupportsParallelInputs();
	bShowCacheResult = SupportsResultCache();
	bShowSelectedOutput = OffersSelectedOutput();
	bShowUseBoundSelector = OffersBoundSelectorInput();
}

void UPCGUtilsDynMeshProcessBaseSettings::ApplyBoundSelectorInputPin(TArray<FPCGPinProperties>& Pins, FName MainPinLabel) const
{
	if (!UsesBoundSelectorInput()) { return; }
	Pins.RemoveAll([](const FPCGPinProperties& Pin) { return Pin.Label == PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin; });
	const int32 MainIndex = Pins.IndexOfByPredicate([MainPinLabel](const FPCGPinProperties& Pin) { return Pin.Label == MainPinLabel; });
	FPCGPinProperties BoundPin(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin,
		FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true);
	BoundPin.SetRequiredPin();
#if WITH_EDITOR
	BoundPin.Tooltip = LOCTEXT("BoundSelectorPinTooltip",
		"A bound (gold) Selector: the mesh it is bound to is the mesh this node reads, and what it selects is the part of "
		"that mesh the node works on. One input per bound mesh.");
#endif
	if (MainIndex != INDEX_NONE)
	{
		Pins[MainIndex] = MoveTemp(BoundPin);
	}
	else
	{
		Pins.Insert(MoveTemp(BoundPin), 0);
	}
}

bool UPCGUtilsDynMeshProcessBaseSettings::OffersSelectedOutput() const
{
	// Nodes with their own pin named Selected (Separate Selection) override this to false.
	return InputPinProperties().ContainsByPredicate([](const FPCGPinProperties& Pin)
	{
		return Pin.Label == PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
	});
}

bool UPCGUtilsDynMeshProcessBaseSettings::UsesResultCache() const
{
	return bCacheResult && SupportsResultCache() && FPCGUtilsDynMeshResultCache::IsEnabled();
}

bool UPCGUtilsDynMeshProcessBaseSettings::IsOutputPinWired(FName Label) const
{
	// Property overrides run a transient duplicate; the authoring node is the original's outer.
	const UPCGSettings* Source = OriginalSettings ? OriginalSettings : this;
	const UPCGNode* Node = Cast<UPCGNode>(Source->GetOuter());
	return !Node || Node->IsOutputPinConnected(Label);
}

void UPCGUtilsDynMeshProcessBaseSettings::PostLoad()
{
	Super::PostLoad();
	if (!HasAnyFlags(RF_ClassDefaultObject) &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BuilderSelectionParity)
	{
		ApplyBuilderSelectionLegacyLoadDefaults();
	}
}

void UPCGUtilsDynMeshProcessBaseSettings::ApplyBuilderSelectionLegacyLoadDefaults()
{
	// Saved before Builder chains matched realised meshes. Such a node may sit in a chain whose look depends on it
	// handing its result faces to the next node (the Tidepool Box -> Bevel -> Smooth chain does), so it keeps doing
	// that until someone unticks it. Only nodes that can sit in a Builder chain get the flag: on the rest it would
	// change nothing and only add a row.
	if (AcceptsBuilderInputs())
	{
		bLegacyBuilderSelectionHandoff = true;
	}
}

namespace
{
	/** The concrete data types every DynMesh process accepts and can answer with. */
	FPCGDataTypeIdentifier MakeConcreteMeshTypes()
	{
		FPCGDataTypeIdentifier Types(EPCGDataType::DynamicMesh);
		Types |= FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass());
		return Types;
	}

	bool BuildCompleteSelection(
		const UE::Geometry::FDynamicMesh3& Mesh,
		UE::Geometry::EGeometryElementType ElementType,
		UE::Geometry::FGeometrySelection& OutSelection)
	{
		using namespace UE::Geometry;
		OutSelection.InitializeTypes(ElementType, EGeometryTopologyType::Triangle);
		if (ElementType == EGeometryElementType::Vertex)
		{
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded());
			}
			return true;
		}
		if (ElementType == EGeometryElementType::Edge)
		{
			for (const int32 EdgeID : Mesh.EdgeIndicesItr())
			{
				Mesh.EnumerateTriEdgeIDsFromEdgeID(EdgeID, [&OutSelection](FMeshTriEdgeID TriEdgeID)
				{
					OutSelection.Selection.Add(FGeoSelectionID::MeshEdge(TriEdgeID).Encoded());
				});
			}
			return true;
		}
		if (ElementType == EGeometryElementType::Face)
		{
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				OutSelection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
			}
			return true;
		}
		return false;
	}
}

FPCGUtilsDynMeshProcessSelectionPolicy UPCGUtilsDynMeshProcessBaseSettings::CaptureSelectionPolicy() const
{
	FPCGUtilsDynMeshProcessSelectionPolicy Policy;
	Policy.bRequiresSelection = RequiresSelection();
	Policy.bRequiresSpecificDomain = GetRequiredSelectionDomain(Policy.RequiredDomain);
	Policy.bUseSelectionOwnDomain = Policy.bRequiresSpecificDomain && UsesSelectionOwnDomain();
	Policy.bAllowPartialDomainInclusion = AllowPartialSelectionDomainInclusion();
	Policy.SelectorEvaluationDomain = SelectionFactoryEvaluationDomain;
	return Policy;
}

void UPCGUtilsDynMeshProcessBaseSettings::AddProcessOperationToCrc(FArchiveCrc32& Ar) const
{
	// FArchiveCrc32 is itself a valid FArchive, so UObject::Serialize walks every reflected setting for us -
	// the same trick UPCGPrimitiveBuilderFactoryData uses to avoid hand-listing properties.
	const_cast<UPCGUtilsDynMeshProcessBaseSettings*>(this)->Serialize(Ar);
	AddSelectorOutputsToCrc(Ar);
}

void UPCGUtilsDynMeshProcessBaseSettings::AddSelectorOutputsToCrc(FArchiveCrc32& Ar) const
{
	// The toggles and tags are reflected and so already serialized; the layer name may be automatic (path-based, not a
	// property) and the rules depend on other options, so both are added here. Nothing is added with no output enabled,
	// so nodes that never enable one keep their cache keys.
	const TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Enabled = GetEnabledSelectorOutputs();
	if (Enabled.IsEmpty()) { return; }
	FString LayerName = GetSelectorOutputLayerName().ToString();
	Ar << LayerName;
	for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Enabled)
	{
		FName Id = Output.Id;
		FName Tag = Output.GetTag();
		Ar << Id << Tag;
		Output.Rule.AddToCrc(Ar);
	}
}

TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> UPCGUtilsDynMeshProcessBaseSettings::GetEnabledSelectorOutputs() const
{
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	Declared.RemoveAll([](const FPCGUtilsDynMeshSelectorOutputDeclaration& Output) { return !Output.IsEnabled(); });
	return Declared;
}

void UPCGUtilsDynMeshProcessBaseSettings::AppendSelectedOutputPin(TArray<FPCGPinProperties>& Pins) const
{
	const FName Label = PCGUtilsDynMeshProcessConstants::SelectedOutputPin;
	if (!OffersSelectedOutput()) { return; } // a node with its own pin of that name keeps it untouched
	Pins.RemoveAll([Label](const FPCGPinProperties& Pin) { return Pin.Label == Label; });
	if (!IsSelectedOutputEnabled()) { return; }
	Pins.Emplace(Label, FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true,
		/*bAllowMultipleData=*/false, LOCTEXT("SelectedPinTooltip",
			"The Selector this node received, bound to the data it used it on: exactly the elements this node worked on. "
			"Wire it into the next node's Selector to work on the same elements, or into a Debug node to see them. Empty "
			"when no Selector is connected (the node worked on the whole input)."));
}

void UPCGUtilsDynMeshProcessBaseSettings::EmitSelectedOutput(FPCGContext* Context) const
{
	if (!Context || !IsSelectedOutputEnabled()) { return; }
	// The Selector as the node read it (ResolveSelectorFromPin already reported unusable pin content).
	const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin))
	{
		if ((Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Input.Data)) != nullptr) { break; }
	}
	if (!Selector) { return; }
	// The pin the Selector is evaluated on: the main input. Some nodes relabel that pin in InputPinProperties (Sample's
	// "Mesh") without overriding GetMainInputPinLabel; then it is the first pin, where the base put the main input.
	const TArray<FPCGPinProperties> InputPins = static_cast<const UPCGSettings*>(this)->AllInputPinProperties();
	FName MainInput = GetMainInputPinLabel();
	if (!InputPins.IsEmpty() && !InputPins.ContainsByPredicate([MainInput](const FPCGPinProperties& Pin) { return Pin.Label == MainInput; }))
	{
		MainInput = InputPins[0].Label;
	}
	TArray<const UPCGData*> Targets;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(MainInput))
	{
		if (Input.Data) { Targets.Add(Input.Data); }
	}
	FString SourceNode;
#if WITH_EDITOR
	SourceNode = GetDefaultNodeTitle().ToString();
#else
	SourceNode = GetClass()->GetName();
#endif
	// Lazy: binding stores the rule and the targets; nothing is evaluated until a consumer or the display asks.
	UPCGDynMeshBoundSelectionFactoryData* Bound = PCGUtilsDynMeshBoundSelectors::Bind(Context, Selector, Targets,
		FString::Printf(TEXT("%s (Selected)"), *SourceNode));
	if (!Bound) { return; }
	FPCGTaggedData& Emitted = Context->OutputData.TaggedData.Emplace_GetRef();
	Emitted.Data = Bound;
	Emitted.Pin = PCGUtilsDynMeshProcessConstants::SelectedOutputPin;
	if (!SelectedOutput.Tag.IsNone()) { Emitted.Tags.Add(SelectedOutput.Tag.ToString()); }
}

void UPCGUtilsDynMeshProcessBaseSettings::AppendSelectorOutputPins(TArray<FPCGPinProperties>& Pins) const
{
	// Called at the end of every OutputPinProperties override in the hierarchy; each call moves the named pins to the
	// end, so they always follow the node's own pins whichever override ran last.
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	PCGUtilsDynMeshRegionLayers::AppendNamedOutputPins(Pins, Declared);
	AppendSelectedOutputPin(Pins);
}

bool UPCGUtilsDynMeshProcessBaseSettings::IsSelectorOutputPin(FName Label) const
{
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	return Declared.ContainsByPredicate([Label](const FPCGUtilsDynMeshSelectorOutputDeclaration& Output) { return Output.PinLabel == Label; });
}

void UPCGUtilsDynMeshProcessBaseSettings::EmitSelectorOutputs(FPCGContext* Context) const
{
	if (!Context) { return; }
	const TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Enabled = GetEnabledSelectorOutputs();
	if (Enabled.IsEmpty()) { return; }
	FString SourceNode;
#if WITH_EDITOR
	SourceNode = GetDefaultNodeTitle().ToString();
#else
	SourceNode = GetClass()->GetName();
#endif
	PCGUtilsDynMeshRegionLayers::EmitNamedOutputs(Context, Enabled, GetSelectorOutputLayerName(), SourceNode);
}

FPCGDataTypeIdentifier UPCGUtilsDynMeshProcessBaseSettings::GetProcessDataTypes() const
{
	FPCGDataTypeIdentifier Types = MakeConcreteMeshTypes();
	if (AcceptsBuilderInputs())
	{
		Types |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	}
	if (AcceptsPieceInputs())
	{
		PCGUtilsDynMeshPieceProviders::AddDataTypes(Types);
	}
	return Types;
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshProcessBaseSettings::InputPinProperties() const
{
	// Every node takes Builders: one that cannot pass a Builder on reads its mesh (PrepareDataInternal).
	FPCGDataTypeIdentifier InputTypes = GetProcessDataTypes();
	InputTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());

	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(GetMainInputPinLabel(), MoveTemp(InputTypes), true, true).SetRequiredPin();
	// A node that takes piece inputs also takes piece selectors here (which pieces), next to its one DynMesh Selector
	// (which faces of each piece), so the pin then takes several wires.
	FPCGDataTypeIdentifier SelectorTypes(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	const bool bPieceSelectors = AcceptsPieceInputs() && PCGUtilsDynMeshPieceProviders::AddPieceSelectorTypes(SelectorTypes);
	FPCGPinProperties& SelectorPin = Pins.Emplace_GetRef(
		PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, MoveTemp(SelectorTypes), bPieceSelectors, bPieceSelectors);
#if WITH_EDITOR
	if (bPieceSelectors)
	{
		SelectorPin.Tooltip = LOCTEXT("SelectorPinWithPieces",
			"Optional. One DynMesh Selector: the elements the operation changes, on a mesh or on each piece. Any number of GC "
			"Selectors: the pieces of a GC input the operation runs on (their union; every piece without one).");
	}
#endif
	// Optional, so after the Selector. A derived node that inserts its own required pins inserts them before this one
	// (Displace's Texture goes at index 1); one that declares its own pin of the same label keeps it.
	const FPCGUtilsDynMeshVertexScaleModifier* VertexScaleModifier = GetVertexScaleModifier();
	const bool bHasPainterPin = Pins.ContainsByPredicate([](const FPCGPinProperties& Pin)
	{
		return Pin.Label == PCGUtilsDynMeshVertexScale::PainterPinLabel;
	});
	if (VertexScaleModifier && !bHasPainterPin)
	{
		PCGUtilsDynMeshVertexScale::AddPainterPin(Pins, *VertexScaleModifier);
	}
	return Pins;
}

bool UPCGUtilsDynMeshProcessBaseSettings::AcceptsBuilderInputs() const
{
	return SupportsDeferredBuilderProcessing() && !UsesVertexScalePainter();
}

bool UPCGUtilsDynMeshProcessBaseSettings::HasVertexScalePainterPin() const
{
	const FPCGUtilsDynMeshVertexScaleModifier* VertexScaleModifier = GetVertexScaleModifier();
	return VertexScaleModifier && PCGUtilsDynMeshVertexScale::HasPainterPin(*VertexScaleModifier);
}

bool UPCGUtilsDynMeshProcessBaseSettings::UsesVertexScalePainter() const
{
	const FPCGUtilsDynMeshVertexScaleModifier* VertexScaleModifier = GetVertexScaleModifier();
	return VertexScaleModifier && PCGUtilsDynMeshVertexScale::UsesPainter(*VertexScaleModifier);
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGUtilsDynMeshProcessBaseSettings::CreateResolvedProcessOperation(FPCGContext* InContext) const
{
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation = CreateProcessOperation(InContext);
	if (const FPCGUtilsDynMeshOptimizationSettings* Optimizations = Operation ? GetOptimizationSettings() : nullptr)
	{
		// The operation was made just now and nothing else holds it yet.
		FPCGUtilsDynMeshIslandOptions& Options = const_cast<FPCGUtilsDynMeshProcessOperation*>(Operation.Get())->IslandOptions;
		Options.bEnabled = true;
		Options.bProcessIslandsInParallel = Optimizations->bProcessIslandsInParallel;
		Options.bEnforceMaxVertexLimit = Optimizations->bEnforceMaxVertexLimit;
		Options.IslandMaxVertexLimit = Optimizations->IslandMaxVertexLimit;
#if WITH_EDITOR
		Options.NodeLabel = GetDefaultNodeTitle().ToString();
#else
		Options.NodeLabel = GetClass()->GetName();
#endif
	}
	const FPCGUtilsDynMeshVertexScaleModifier* VertexScaleModifier = GetVertexScaleModifier();
	if (!Operation || !VertexScaleModifier)
	{
		return Operation;
	}
	// The node's own settings errors are reported first (CreateProcessOperation ran), then the modifier's. Disabled
	// always resolves.
	PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleResolved Resolved;
	if (!PCGUtilsDynMeshVertexScale::Resolve(InContext, *VertexScaleModifier, Resolved))
	{
		return nullptr;
	}
	// The operation was made just now and nothing else holds it yet; this is its last write before it is shared.
	const_cast<FPCGUtilsDynMeshProcessOperation*>(Operation.Get())->VertexScale = MoveTemp(Resolved);
	return Operation;
}

#if WITH_EDITOR
EPCGChangeType UPCGUtilsDynMeshProcessBaseSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	// Any member of the modifier's type on an opted-in node: its Source adds or removes the Painter pin, and Source or
	// Enabled decide whether the main pin takes Builders.
	const FStructProperty* Member = CastField<FStructProperty>(PropertyChangedEvent.MemberProperty);
	if (GetVertexScaleModifier() && Member && Member->Struct == FPCGUtilsDynMeshVertexScaleModifier::StaticStruct() &&
		(PCGUtilsDynMeshVertexScale::IsPinChange(PropertyChangedEvent, Member->GetFName()) ||
		 PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, bEnabled)))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	// Use Bound Selector swaps the Mesh and Selector pins for the Bound Selector pin.
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshProcessBaseSettings, bUseBoundSelector))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

bool FPCGUtilsDynMeshProcessOperation::EvaluateVertexScale(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>* VertexIDs,
	PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues& OutValues) const
{
	if (!VertexScale.IsEnabled())
	{
		OutValues = PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues();
		return true;
	}
	return PCGUtilsDynMeshVertexScale::EvaluateForInput(VertexScale, Invocation.Context, Invocation.MeshData, Mesh,
		Invocation.InputIndex, Invocation.InputCount, VertexIDs, OutValues);
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshProcessBaseSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = {FPCGPinProperties(GetMainOutputPinLabel(), GetProcessDataTypes(), true, true)};
	AppendSelectorOutputPins(Pins);
	return Pins;
}

bool UPCGUtilsDynMeshProcessBaseSettings::HasDynamicPins() const
{
	// Selected is a companion output whose type must not follow the main input (see GetCurrentPinTypesID).
	if (OffersSelectedOutput()) { return true; }
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	GetSelectorOutputs(Declared);
	if (!Declared.IsEmpty()) { return true; }
	// The concrete-output-type option needs the pins refreshed whenever a setting changes (Output Selection
	// Data, or a shorthand switching to @Data and so refusing Builders), which is what dynamic pins give us.
	// A node that takes piece inputs emits the input's kind, so its output follows what is wired in.
	return AcceptsBuilderInputs() || AcceptsPieceInputs() || GetDefault<UPCGUtilsDynMeshSettings>()->bShowConcreteOutputPinTypes;
}

FPCGDataTypeIdentifier UPCGUtilsDynMeshProcessBaseSettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	const bool bShowConcrete = GetDefault<UPCGUtilsDynMeshSettings>()->bShowConcreteOutputPinTypes;

	// The Selector input of a node that takes GCs: the plain DynMesh Selector type (and icon) until a piece input (a GC) is
	// wired into the main input, then the whole union, which wears the mixed selector icon. Display only: what an input pin
	// accepts is always its AllowedTypes.
	if (InPin && !InPin->IsOutputPin() && InPin->Properties.Label == PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin
		&& AcceptsPieceInputs())
	{
		FPCGDataTypeIdentifier PieceTypes;
		const FPCGDataTypeIdentifier Connected = GetTypeUnionIDOfIncidentEdges(GetMainInputPinLabel());
		const bool bPiecesWired = PCGUtilsDynMeshPieceProviders::AddDataTypes(PieceTypes) && Connected.IsValid() && Connected.Intersects(PieceTypes);
		return bPiecesWired ? InPin->Properties.AllowedTypes : FPCGDataTypeIdentifier(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	}

	// Named Selector output pins and Selected always keep their bound (gold) type. Checked first: UPCGSettings' dynamic
	// fallback would infer the type from the first input.
	if (InPin && InPin->IsOutputPin() && (IsSelectorOutputPin(InPin->Properties.Label) ||
		(InPin->Properties.Label == PCGUtilsDynMeshProcessConstants::SelectedOutputPin && OffersSelectedOutput())))
	{
		return InPin->Properties.AllowedTypes;
	}

	// Piece data in (a GC), the same kind out. Mixed with meshes, the pin keeps its whole contract.
	if (InPin && InPin->IsOutputPin() && InPin->Properties.Label == GetMainOutputPinLabel() && AcceptsPieceInputs())
	{
		FPCGDataTypeIdentifier PieceTypes;
		const FPCGDataTypeIdentifier Connected = GetTypeUnionIDOfIncidentEdges(GetMainInputPinLabel());
		if (PCGUtilsDynMeshPieceProviders::AddDataTypes(PieceTypes) && Connected.IsValid() && Connected.Intersects(PieceTypes))
		{
			return Connected.Intersects(MakeConcreteMeshTypes()) ? InPin->Properties.AllowedTypes : PieceTypes;
		}
	}

	// Only a migrated node narrows its pins by what is connected, so no unmigrated process can advertise a
	// Builder its executor cannot honour. The concrete-type option is the exception: it only ever narrows to
	// the type the immediate executor emits.
	if (!InPin || !InPin->IsOutputPin() || (!AcceptsBuilderInputs() && !bShowConcrete))
	{
		if (InPin && InPin->IsOutputPin())
		{
			// A Builder on a node that reads its mesh does not come out as a Builder.
			const FPCGDataTypeIdentifier Connected = GetTypeUnionIDOfIncidentEdges(GetMainInputPinLabel());
			if (Connected.IsValid() && Connected.Intersects(FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId())))
			{
				return InPin->Properties.AllowedTypes;
			}
		}
		return Super::GetCurrentPinTypesID(InPin);
	}
	if (InPin->Properties.Label != GetMainOutputPinLabel())
	{
		// UPCGSettings' dynamic fallback also infers every output from the first input. Companion outputs
		// (for example Result Selector) must retain their own declared type instead of going through it.
		return InPin->Properties.AllowedTypes;
	}

	// What the immediate executor emits on the main pin.
	const FPCGDataTypeIdentifier ConcreteType = bOutputSelectionData
		? FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass())
		: FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh);
	// A derived node that declared a different main output (points, say) is left alone.
	const bool bCanShowConcrete = bShowConcrete && InPin->Properties.AllowedTypes.Intersects(ConcreteType);

	if (!AcceptsBuilderInputs())
	{
		// Not Super: with dynamic pins on, it would copy the input type onto this pin.
		return bCanShowConcrete ? ConcreteType : InPin->Properties.AllowedTypes;
	}

	const FPCGDataTypeIdentifier ConnectedTypes = GetTypeUnionIDOfIncidentEdges(GetMainInputPinLabel());
	if (!ConnectedTypes.IsValid())
	{
		// Nothing wired in yet: show the full contract this node can accept, unless asked for the concrete type.
		return bCanShowConcrete ? ConcreteType : InPin->Properties.AllowedTypes;
	}

	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	if (ConnectedTypes.Intersects(BuilderType))
	{
		// Builder in, Builder out: this node will not touch geometry at all.
		return BuilderType;
	}

	// Concrete data in: the output kind is decided by this node's own output semantics, exactly as the
	// immediate executor emits it below.
	return ConcreteType;
}

const UPCGData* FPCGUtilsDynMeshResolvedInput::GetData() const
{
	return SelectionData ? static_cast<const UPCGData*>(SelectionData) : static_cast<const UPCGData*>(MeshData);
}

bool FPCGUtilsDynMeshProcessFunctions::ResolveSelectorFromPin(
	FPCGContext* Context, FName PinLabel, const UPCGUtilsDynMeshSelectionFactoryData*& OutFactory)
{
	check(Context);
	OutFactory = nullptr;

	if (Context->InputData.GetInputsByPin(PinLabel).IsEmpty())
	{
		return true;
	}

	// Piece selectors (GC Selectors on a node that takes piece inputs) share the pin and are read by the piece path.
	bool bHasPieceSelectors = false;
	bool bHasOther = false;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PinLabel))
	{
		const bool bPieceSelector = PCGUtilsDynMeshPieceProviders::FindForSelector(Input.Data) != nullptr;
		bHasPieceSelectors |= bPieceSelector;
		bHasOther |= Input.Data && !bPieceSelector;
	}
	if (bHasPieceSelectors && !bHasOther)
	{
		return true;
	}

	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> SelectionFactories;
	if (bHasPieceSelectors)
	{
		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(PinLabel))
		{
			if (!Input.Data || PCGUtilsDynMeshPieceProviders::FindForSelector(Input.Data))
			{
				continue;
			}
			const UPCGUtilsDynMeshSelectionFactoryData* Factory = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Input.Data);
			if (!Factory)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SelectorPinWrongData",
					"Selector pin: data of class {0} is neither a DynMesh Selector nor a piece selector."),
					FText::FromString(Input.Data->GetClass()->GetName())), Context);
				return false;
			}
			SelectionFactories.AddUnique(Factory);
		}
	}
	else if (!PCGUtilsDynMeshFactories::GetInputFactories(
		Context, PinLabel, SelectionFactories,
		PCGUtilsDynMeshFactories::GetSelectionFactoryTypes(), /*bRequired=*/false))
	{
		return false;
	}
	if (SelectionFactories.Num() != 1)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("RequiresOneSelectionFactory", "DynMesh process accepts at most one Selector input."), Context);
		return false;
	}

	OutFactory = SelectionFactories[0];
	return true;
}

FPCGUtilsDynMeshResolvedInput FPCGUtilsDynMeshProcessFunctions::ResolveInput(
	const UPCGData* InputData,
	const UPCGUtilsDynMeshSelectionFactoryData* Selector,
	const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
	FPCGContext* Context,
	TConstArrayView<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors)
{
	FPCGUtilsDynMeshResolvedInput Result;
	const UPCGDynamicMeshSelectionData* InputSelection = Cast<const UPCGDynamicMeshSelectionData>(InputData);
	Result.MeshData = InputSelection ? InputSelection->GetSourceMeshData() : Cast<const UPCGDynamicMeshData>(InputData);
	const UDynamicMesh* SourceObject = Result.MeshData ? Result.MeshData->GetDynamicMesh() : nullptr;
	const UE::Geometry::FDynamicMesh3* SourceMesh = SourceObject ? SourceObject->GetMeshPtr() : nullptr;
	if (!SourceMesh)
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("ResolveInvalidInput", "DynMesh process skipped an input with no valid source mesh."), Context);
		Result.MeshData = nullptr;
		return Result;
	}

	// The node's own inline Selectors, highest Priority first (equal priorities keep the order the node gave them).
	TArray<const UPCGUtilsDynMeshSelectionFactoryData*, TInlineAllocator<4>> Inline;
	for (const TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>& InlineSelector : InlineSelectors)
	{
		if (InlineSelector) { Inline.Add(InlineSelector.Get()); }
	}
	Algo::StableSortBy(Inline, [](const UPCGUtilsDynMeshSelectionFactoryData* Factory) { return -static_cast<int64>(Factory->Priority); });

	// Inline Selectors are part of the node, not a selection the user supplied, so they never satisfy the requirement.
	if (Policy.bRequiresSelection && !InputSelection && !Selector)
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("ResolveSelectionRequired", "This DynMesh process requires either DynMesh Selection data or a connected Selector."),
			Context);
		Result.MeshData = nullptr;
		return Result;
	}

	if (!InputSelection && !Selector && Inline.IsEmpty())
	{
		return Result;
	}

	UE::Geometry::EGeometryElementType RequiredElementType = Policy.RequiredDomain;
	if (Policy.bUseSelectionOwnDomain)
	{
		TOptional<UE::Geometry::EGeometryElementType> OwnType;
		if (Selector) { OwnType = PCGUtilsDynMeshBoundSelectors::GetOwnElementType(Selector); }
		else if (InputSelection) { OwnType = InputSelection->GetSelection().ElementType; }
		if (OwnType)
		{
			RequiredElementType = *OwnType == UE::Geometry::EGeometryElementType::Face
				? UE::Geometry::EGeometryElementType::Face : UE::Geometry::EGeometryElementType::Vertex;
		}
	}

	// Inline Selectors use the pin Selector's domain, also when they are the only selection.
	const UE::Geometry::EGeometryElementType EffectiveElementType = Policy.bRequiresSpecificDomain
		? RequiredElementType
		: ((Selector || !InputSelection)
			? PCGUtilsDynMeshProcess::ToGeometryElementType(Policy.SelectorEvaluationDomain)
			: InputSelection->GetSelection().ElementType);

	UE::Geometry::FGeometrySelection WorkingSelection;
	bool bHasSelection = false;
	if (InputSelection)
	{
		if (InputSelection->GetSelection().ElementType == EffectiveElementType)
		{
			WorkingSelection = InputSelection->GetSelection();
		}
		else if (!PCGUtilsDynMeshSelectionDomains::ConvertSelection(
			Result.MeshData, *SourceMesh, InputSelection->GetSelection(), EffectiveElementType,
			Policy.bAllowPartialDomainInclusion, WorkingSelection))
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ResolveDomainConversionFailed", "DynMesh process could not convert its selection input to the required domain."),
				Context);
			Result.MeshData = nullptr;
			return Result;
		}
		bHasSelection = true;
	}

	if (Selector)
	{
		FPCGUtilsDynMeshSelectionDomain FactoryDomain;
		FactoryDomain.ElementType = EffectiveElementType;
		FactoryDomain.TopologyType = UE::Geometry::EGeometryTopologyType::Triangle;
		FPCGUtilsDynMeshSelectionEvaluationContext EvaluationContext(Result.MeshData, *SourceMesh, FactoryDomain);
		UE::Geometry::FGeometrySelection FactorySelection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(
			Selector, EvaluationContext, Context, FactorySelection))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("ResolveFactoryEvaluationFailed", "DynMesh process could not evaluate Selector '{0}' in its effective selection domain."),
				FText::FromString(Selector->GetClass()->GetName())), Context);
			Result.MeshData = nullptr;
			return Result;
		}
		if (bHasSelection)
		{
			// Incoming materialized selection INTERSECT connected Selector: the module-wide default.
			WorkingSelection.Selection = WorkingSelection.Selection.Intersect(FactorySelection.Selection);
		}
		else
		{
			WorkingSelection = MoveTemp(FactorySelection);
			bHasSelection = true;
		}
	}

	for (const UPCGUtilsDynMeshSelectionFactoryData* InlineSelector : Inline)
	{
		FPCGUtilsDynMeshSelectionDomain FactoryDomain;
		FactoryDomain.ElementType = EffectiveElementType;
		FactoryDomain.TopologyType = UE::Geometry::EGeometryTopologyType::Triangle;
		FPCGUtilsDynMeshSelectionEvaluationContext EvaluationContext(Result.MeshData, *SourceMesh, FactoryDomain);
		UE::Geometry::FGeometrySelection InlineSelection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(InlineSelector, EvaluationContext, Context, InlineSelection))
		{
			// The class name is not shown: it is an implementation name, and the Selector's own error (logged when it
			// has one) already says what failed.
			PCGLog::LogErrorOnGraph(
				LOCTEXT("ResolveInlineSelectorFailed", "DynMesh process skipped an input: one of the node's own filters (an inline Selector set in its details, not on the Selector pin) could not be evaluated in the effective selection domain. The error before this one, if any, says why."),
				Context);
			Result.MeshData = nullptr;
			return Result;
		}
		if (bHasSelection)
		{
			// AND, keeping the order of what is already selected: an inline filter removes elements, it never reorders
			// them (operations such as Bevel walk their elements in order). Edges are stored once per adjacent triangle
			// and an inline Selector stores both, so any stored form of a passing edge is kept.
			TSet<uint64> Kept;
			Kept.Reserve(FMath::Min(WorkingSelection.Selection.Num(), InlineSelection.Selection.Num()));
			for (const uint64 EncodedID : WorkingSelection.Selection)
			{
				if (InlineSelection.Selection.Contains(EncodedID)) { Kept.Add(EncodedID); }
			}
			WorkingSelection.Selection = MoveTemp(Kept);
		}
		else
		{
			WorkingSelection = MoveTemp(InlineSelection);
			bHasSelection = true;
		}
	}

	if (bHasSelection)
	{
		UPCGDynamicMeshSelectionData* ResolvedSelection =
			PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
		ResolvedSelection->Initialize(Result.MeshData, MoveTemp(WorkingSelection));
		Result.SelectionData = ResolvedSelection;
	}
	return Result;
}

FPCGUtilsDynMeshResolvedInput FPCGUtilsDynMeshProcessFunctions::ResolveInput(
	const UPCGData* InputData, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FPCGContext* Context)
{
	check(Settings);
	check(Context);

	const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;
	if (!ResolveSelectorFromPin(
		Context, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, Selector))
	{
		return FPCGUtilsDynMeshResolvedInput();
	}

	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors;
	if (!Settings->CreateInlineSelectors(Context, InlineSelectors))
	{
		return FPCGUtilsDynMeshResolvedInput();
	}

	return ResolveInput(InputData, Selector, Settings->CaptureSelectionPolicy(), Context, InlineSelectors);
}

TArray<FPCGUtilsDynMeshReadInput> FPCGUtilsDynMeshProcessFunctions::GatherReadInputs(
	FPCGContext* Context, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FName MainPinLabel, const FText& NodeTitle)
{
	check(Context);
	check(Settings);

	TArray<FPCGUtilsDynMeshReadInput> Result;
	if (!Settings->UsesBoundSelectorInput())
	{
		for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(MainPinLabel))
		{
			Result.Emplace_GetRef().Tagged = Input;
		}
		return Result;
	}

	const TArray<FPCGTaggedData> SelectorInputs =
		Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin);
	for (int32 SelectorIndex = 0; SelectorIndex < SelectorInputs.Num(); ++SelectorIndex)
	{
		const FPCGTaggedData& SelectorInput = SelectorInputs[SelectorIndex];
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(SelectorInput.Data);
		if (!Selector)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BoundInputNotSelector",
				"{0}: input {1} on pin 'Bound Selector' is not a DynMesh Selector."), NodeTitle, FText::AsNumber(SelectorIndex)), Context);
			continue;
		}

		const TArray<const UPCGData*> Targets = PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Selector);
		if (Targets.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BoundInputNotBound",
				"{0}: Selector {1} on pin 'Bound Selector' is not bound to a mesh, so there is no mesh to read. Bind it with "
				"Select | Bind, or turn Use Bound Selector off and wire the mesh and the Selector separately."),
				NodeTitle, FText::AsNumber(SelectorIndex)), Context);
			continue;
		}

		for (const UPCGData* Target : Targets)
		{
			if (!Cast<UPCGDynamicMeshData>(Target))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BoundInputIsBuilder",
					"{0}: Selector {1} on pin 'Bound Selector' is bound to {2}, which has no mesh until it is built. Build it with "
					"Builder | To DynMesh and bind the Selector to the result."),
					NodeTitle, FText::AsNumber(SelectorIndex), FText::FromString(PCGUtilsDynMeshBoundSelectors::DescribeTarget(Target))), Context);
				continue;
			}
			FPCGUtilsDynMeshReadInput& Input = Result.Emplace_GetRef();
			Input.Tagged = SelectorInput;
			Input.Tagged.Data = Target;
			Input.Tagged.Pin = MainPinLabel;
			Input.BoundSelector = Selector;
			Input.bFromBoundSelector = true;
		}
	}
	return Result;
}

FPCGUtilsDynMeshResolvedInput FPCGUtilsDynMeshProcessFunctions::ResolveReadInput(
	const FPCGUtilsDynMeshReadInput& Input, const UPCGUtilsDynMeshProcessBaseSettings* Settings, FPCGContext* Context)
{
	check(Settings);
	check(Context);
	if (!Input.bFromBoundSelector)
	{
		return ResolveInput(Input.Tagged.Data, Settings, Context);
	}

	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors;
	if (!Settings->CreateInlineSelectors(Context, InlineSelectors))
	{
		return FPCGUtilsDynMeshResolvedInput();
	}
	return ResolveInput(Input.Tagged.Data, Input.BoundSelector, Settings->CaptureSelectionPolicy(), Context, InlineSelectors);
}

bool FPCGUtilsDynMeshProcessFunctions::BuildOutputSelection(
	const UE::Geometry::FDynamicMesh3& ProcessedMesh,
	const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
	const FPCGUtilsDynMeshProcessOutcome& Outcome,
	const UPCGDynamicMeshSelectionData* EffectiveSelection,
	UE::Geometry::FGeometrySelection& OutSelection)
{
	using namespace UE::Geometry;
	const UPCGDynamicMeshSelectionData* Emitted =
		Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Replace ? Outcome.NewSelectionData
		: Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Preserve ? EffectiveSelection
		: nullptr;
	if (Emitted)
	{
		OutSelection = Emitted->GetSelection();
		return true;
	}
	if (Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Preserve)
	{
		// A whole-mesh application that kept the topology: every element is still "the selection".
		const EGeometryElementType ElementType = Policy.bRequiresSpecificDomain
			? Policy.RequiredDomain : PCGUtilsDynMeshProcess::ToGeometryElementType(Policy.SelectorEvaluationDomain);
		return BuildCompleteSelection(ProcessedMesh, ElementType, OutSelection);
	}
	// Cleared topology must never fall back to stale IDs or a full-mesh selection.
	OutSelection = FGeometrySelection();
	OutSelection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	return true;
}

UPCGUtilsDynMeshProcessBuilderFactoryData* FPCGUtilsDynMeshProcessBaseElement::CreateDeferredBuilder(
	FPCGContext* Context,
	const UPCGUtilsDynMeshProcessBaseSettings* Settings,
	const UPCGUtilsDynMeshBuilderFactoryData* ChildBuilder,
	const UPCGUtilsDynMeshSelectionFactoryData* Selector,
	const TSharedPtr<const FPCGUtilsDynMeshProcessOperation>& Operation,
	const UPCGUtilsDynMeshBuilderFactoryData* ReferenceBuilder,
	TConstArrayView<const UPCGData*> Dependencies,
	const TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>* InlineSelectors)
{
	check(Context && Settings && ChildBuilder && Operation);

	// Captured now, while the authoring node executes: realisation never reads this node's settings.
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> GatheredInlineSelectors;
	if (!InlineSelectors)
	{
		if (!Settings->CreateInlineSelectors(Context, GatheredInlineSelectors))
		{
			return nullptr;
		}
		InlineSelectors = &GatheredInlineSelectors;
	}

	FArchiveCrc32 ConfigAr;
	Settings->AddProcessOperationToCrc(ConfigAr);
	Operation->AddToConfigCrc(ConfigAr);

	UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator =
		PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshProcessBuilderFactoryData>(Context);
	Decorator->ChildBuilder = ChildBuilder;
	Decorator->ReferenceBuilder = ReferenceBuilder;
	Decorator->Selector = Selector;
	Decorator->Operation = Operation;
	TArray<const UObject*> OperationObjects;
	Operation->GatherReferencedObjects(OperationObjects);
	for (const UObject* Object : OperationObjects)
	{
		if (Object) { Decorator->OperationObjects.Add(Object); }
	}
	Decorator->Policy = Settings->CaptureSelectionPolicy();
	// The next node of the chain gets what it would get from this node on a realised mesh (see the enum).
	Decorator->SelectionHandoff = Settings->bLegacyBuilderSelectionHandoff ? EPCGUtilsDynMeshBuilderSelectionHandoff::Legacy
		: Settings->bOutputSelectionData ? EPCGUtilsDynMeshBuilderSelectionHandoff::OutputSelectionData
		: EPCGUtilsDynMeshBuilderSelectionHandoff::None;
	Decorator->OperationConfigCrc = ConfigAr.GetCrc();
#if WITH_EDITOR
	Decorator->ProcessLabel = Settings->GetDefaultNodeName();
#endif

	// Reuse the existing factory dependency infrastructure for cache identity rather than inventing one.
	Decorator->AddDataDependency(ChildBuilder);
	if (ReferenceBuilder)
	{
		Decorator->AddDataDependency(ReferenceBuilder);
	}
	if (Selector)
	{
		Decorator->AddDataDependency(Selector);
	}
	for (const TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>& InlineSelector : *InlineSelectors)
	{
		if (!InlineSelector) { continue; }
		Decorator->InlineSelectors.Add(InlineSelector);
		Decorator->AddDataDependency(InlineSelector);
	}
	for (const UPCGData* Dependency : Dependencies)
	{
		Decorator->AddDataDependency(Dependency);
	}

	if (!Decorator->Prepare(Context))
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("DeferredPrepareFailed", "Deferred DynMesh process Builder preparation failed."), Context);
		return nullptr;
	}
	return Decorator;
}

int32 FPCGUtilsDynMeshProcessBaseElement::EmitDeferredBuilders(
	FPCGContext* Context,
	const UPCGUtilsDynMeshProcessBaseSettings* Settings,
	const UPCGUtilsDynMeshSelectionFactoryData* Selector,
	const TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& InlineSelectors) const
{
	const TArray<FPCGTaggedData>& Inputs =
		Context->InputData.GetInputsByPin(Settings->GetMainInputPinLabel());

	int32 BuilderCount = 0;
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation;
	const UPCGUtilsDynMeshBuilderFactoryData* ReferenceBuilder = nullptr;
	TArray<const UPCGData*> ExtraDependencies;

	for (const FPCGTaggedData& Input : Inputs)
	{
		const UPCGUtilsDynMeshBuilderFactoryData* ChildBuilder =
			Cast<const UPCGUtilsDynMeshBuilderFactoryData>(Input.Data);
		if (!ChildBuilder)
		{
			continue;
		}

		if (!Operation)
		{
			// What the deferred operation reads from other pins, checked before anything is wrapped: a refusal (logged
			// by the node with its exact reason) drops this execution's Builder inputs.
			if (!Settings->GatherDeferredBuilderDependencies(Context, ExtraDependencies))
			{
				return 0;
			}

			// Resolved once, while *this* node is executing - the whole point of the operation abstraction.
			Operation = Settings->CreateResolvedProcessOperation(Context);
			if (!Operation)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("NoDeferredOperation", "This DynMesh process advertises Builder support but produced no process operation."),
					Context);
				return 0;
			}

			ReferenceBuilder = Settings->GetDeferredReferenceBuilder(Context);
		}

		UPCGUtilsDynMeshProcessBuilderFactoryData* Decorator = CreateDeferredBuilder(
			Context, Settings, ChildBuilder, Selector, Operation, ReferenceBuilder, ExtraDependencies, &InlineSelectors);
		if (!Decorator)
		{
			continue;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = Decorator;
		Output.Pin = Settings->GetMainOutputPinLabel();
		++BuilderCount;
	}

	return BuilderCount;
}

void FPCGUtilsDynMeshProcessBaseElement::GetDependenciesCrc(const FPCGGetDependenciesCrcParams& InParams, FPCGCrc& OutCrc) const
{
	IPCGDynamicMeshBaseElement::GetDependenciesCrc(InParams, OutCrc);
	if (const UPCGUtilsDynMeshProcessBaseSettings* Settings = Cast<UPCGUtilsDynMeshProcessBaseSettings>(InParams.Settings))
	{
		// A node that skips work for an unwired output (Result) must not reuse a result computed while it was unwired.
		if (const uint32 WiringCrc = Settings->GetOutputWiringCrc()) { OutCrc.Combine(WiringCrc); }
	}
}

void FPCGUtilsDynMeshProcessBaseElement::PostExecuteInternal(FPCGContext* Context) const
{
	IPCGDynamicMeshBaseElement::PostExecuteInternal(Context);
	if (!Context || Context->OutputData.bCancelExecution) { return; }
	const UPCGUtilsDynMeshProcessBaseSettings* Settings = Context->GetInputSettings<UPCGUtilsDynMeshProcessBaseSettings>();
	if (!Settings) { return; }
	// Several executors copy an input's tagged data (pin label "Mesh", "In") into their output and relied on the engine
	// relabelling every output to the only output pin. The bound Selector pins (Selected, named outputs, Result) make that
	// pin no longer the only one, so do the same relabelling here: data on an undeclared pin goes to the node's one
	// non-Selector output. Data on a declared pin is never moved.
	const TArray<FPCGPinProperties> Pins = static_cast<const UPCGSettings*>(Settings)->AllOutputPinProperties();
	const FPCGDataTypeIdentifier BoundType = FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId();
	const FPCGPinProperties* OnlyDataPin = nullptr;
	int32 DataPins = 0;
	for (const FPCGPinProperties& Pin : Pins)
	{
		if (Pin.AllowedTypes == BoundType) { continue; }
		OnlyDataPin = &Pin;
		++DataPins;
	}
	if (DataPins == 1 && Pins.Num() > 1)
	{
		for (FPCGTaggedData& Output : Context->OutputData.TaggedData)
		{
			if (Output.bPinlessData) { continue; }
			const bool bDeclared = Pins.ContainsByPredicate([&Output](const FPCGPinProperties& Pin) { return Pin.Label == Output.Pin; });
			if (!bDeclared) { Output.Pin = OnlyDataPin->Label; }
		}
	}
	Settings->EmitSelectedOutput(Context);
}

namespace PCGUtilsDynMeshProcessResultCache
{
	/** Raise when the same node, settings and inputs would now give a different result, so results stored before are not reused. */
	static constexpr int32 FormatVersion = 1;

	static void AddTags(FPCGUtilsDynMeshHasher& Hasher, const TSet<FString>& Tags)
	{
		TArray<FString> Sorted = Tags.Array();
		Sorted.Sort();
		Hasher.AddValue(Sorted.Num());
		for (const FString& Tag : Sorted)
		{
			Hasher.AddText(Tag);
		}
	}

	/** A copy that belongs to nobody's graph run: own mesh, own @Data with no parent, no actor. */
	static UPCGDynamicMeshData* MakeStoredCopy(const UPCGDynamicMeshData& Data)
	{
		UPCGDynamicMeshData* Copy = CastChecked<UPCGDynamicMeshData>(Data.DuplicateData(static_cast<FPCGContext*>(nullptr)));
		if (UPCGMetadata* Metadata = Copy->MutableMetadata())
		{
			// A parent would keep the run's own data (and the meshes behind it) alive for as long as this is stored.
			Metadata->Flatten();
		}
		Copy->TargetActor = nullptr;
		return Copy;
	}

	static void Store(const FPCGUtilsDynMeshContentHash& Key, const UPCGDynamicMeshData& OutputData,
		const UPCGDynamicMeshSelectionData* EffectiveSelection, const FPCGUtilsDynMeshProcessOutcome& Outcome)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshProcessBaseElement::StoreInCache);
		TSharedRef<FPCGUtilsDynMeshCachedResult> Result = MakeShared<FPCGUtilsDynMeshCachedResult>();
		Result->Output = MakeStoredCopy(OutputData);
		if (EffectiveSelection)
		{
			Result->bHasEffectiveSelection = true;
			Result->EffectiveSelection = EffectiveSelection->GetSelection();
		}
		Result->SelectionOutcome = Outcome.SelectionOutcome;
		if (Outcome.SelectionOutcome == EPCGUtilsDynMeshProcessSelectionOutcome::Replace && Outcome.NewSelectionData)
		{
			Result->bHasNewSelection = true;
			Result->NewSelection = Outcome.NewSelectionData->GetSelection();
		}
		Result->GeometryTransform = Outcome.GeometryTransform;
		for (const FPCGUtilsDynMeshAuxiliaryMeshOutput& Auxiliary : Outcome.AuxiliaryMeshOutputs)
		{
			if (Auxiliary.Pin.IsNone() || !Auxiliary.MeshData) { continue; }
			FPCGUtilsDynMeshCachedResult::FAuxiliaryMesh& Stored = Result->AuxiliaryMeshes.AddDefaulted_GetRef();
			Stored.Pin = Auxiliary.Pin;
			Stored.MeshData = MakeStoredCopy(*Auxiliary.MeshData);
		}
		for (const FPCGUtilsDynMeshAuxiliaryDataOutput& Auxiliary : Outcome.AuxiliaryDataOutputs)
		{
			if (Auxiliary.Pin.IsNone() || !Auxiliary.Data) { continue; }
			// Companion data is not a mesh a later node may change in place, so the object itself is kept and shared.
			FPCGUtilsDynMeshCachedResult::FAuxiliaryData& Stored = Result->AuxiliaryData.AddDefaulted_GetRef();
			Stored.Pin = Auxiliary.Pin;
			Stored.Data = Auxiliary.Data;
			Stored.Tags = Auxiliary.Tags;
		}
		FPCGUtilsDynMeshResultCache::Get().Store(Key, Result);
	}

	/** Rebuilds what the prepare and execute passes would have produced for this input, from a stored result. */
	static void Restore(FPCGContext* Context, const FPCGUtilsDynMeshCachedResult& Cached, const UPCGDynamicMeshData& SourceData,
		const FPCGUtilsDynMeshIdentityNames& IdentityNames, UPCGDynamicMeshData*& OutOutputData,
		const UPCGDynamicMeshSelectionData*& OutEffectiveSelection, FPCGUtilsDynMeshProcessOutcome& OutOutcome)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshProcessBaseElement::RestoreFromCache);
		// A copy: the stored mesh stays untouched whatever a later node does with this one.
		OutOutputData = CastChecked<UPCGDynamicMeshData>(Cached.Output->DuplicateData(Context));
		OutOutputData->TargetActor = SourceData.TargetActor;
		// The stored @Data matches this input's except for the mesh identity, which is this run's.
		PCGUtilsDynMeshIdentity::CopyFrom(*OutOutputData, SourceData, IdentityNames);

		OutEffectiveSelection = nullptr;
		if (Cached.bHasEffectiveSelection)
		{
			UPCGDynamicMeshSelectionData* Selection = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
			Selection->Initialize(OutOutputData, UE::Geometry::FGeometrySelection(Cached.EffectiveSelection));
			OutEffectiveSelection = Selection;
		}

		OutOutcome.SelectionOutcome = Cached.SelectionOutcome;
		OutOutcome.GeometryTransform = Cached.GeometryTransform;
		if (Cached.bHasNewSelection)
		{
			UPCGDynamicMeshSelectionData* Selection = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
			Selection->Initialize(OutOutputData, UE::Geometry::FGeometrySelection(Cached.NewSelection));
			OutOutcome.NewSelectionData = Selection;
		}
		for (const FPCGUtilsDynMeshCachedResult::FAuxiliaryMesh& Stored : Cached.AuxiliaryMeshes)
		{
			FPCGUtilsDynMeshAuxiliaryMeshOutput& Auxiliary = OutOutcome.AuxiliaryMeshOutputs.AddDefaulted_GetRef();
			Auxiliary.Pin = Stored.Pin;
			Auxiliary.MeshData = CastChecked<UPCGDynamicMeshData>(Stored.MeshData->DuplicateData(Context));
			Auxiliary.MeshData->TargetActor = SourceData.TargetActor;
		}
		for (const FPCGUtilsDynMeshCachedResult::FAuxiliaryData& Stored : Cached.AuxiliaryData)
		{
			FPCGUtilsDynMeshAuxiliaryDataOutput& Auxiliary = OutOutcome.AuxiliaryDataOutputs.AddDefaulted_GetRef();
			Auxiliary.Pin = Stored.Pin;
			Auxiliary.Data = Stored.Data;
			Auxiliary.Tags = Stored.Tags;
		}
	}
}

bool FPCGUtilsDynMeshProcessBaseElement::PrepareDataInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsDynMeshProcessBaseSettings* Settings = Context->GetInputSettings<UPCGUtilsDynMeshProcessBaseSettings>();
	if (Settings && !Settings->AcceptsBuilderInputs())
	{
		const FName MainPin = Settings->GetMainInputPinLabel();
		for (int32 Index = Context->InputData.TaggedData.Num() - 1; Index >= 0; --Index)
		{
			FPCGTaggedData& Input = Context->InputData.TaggedData[Index];
			const UPCGUtilsDynMeshBuilderFactoryData* Builder =
				Input.Pin == MainPin ? Cast<UPCGUtilsDynMeshBuilderFactoryData>(Input.Data) : nullptr;
			if (!Builder)
			{
				continue;
			}
			FPCGUtilsDynMeshBuildResult Result;
			if (PCGUtilsDynMeshBuilderRealization::BuildAuthored(
				Context, *Builder, EPCGUtilsDynMeshBuilderSpace::ActorLocal, FText::FromName(Settings->GetClass()->GetFName()), Result))
			{
				Input.Data = Result.GetProcessInputData();
			}
			else
			{
				// The Builder logged why; it contributes nothing.
				Context->InputData.TaggedData.RemoveAt(Index);
			}
		}
	}
	return IPCGDynamicMeshBaseElement::PrepareDataInternal(Context);
}

bool FPCGUtilsDynMeshProcessBaseElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsDynMeshProcessBaseSettings* Settings =
		Context->GetInputSettings<UPCGUtilsDynMeshProcessBaseSettings>();
	check(Settings);

	const FPCGUtilsDynMeshProcessSelectionPolicy Policy = Settings->CaptureSelectionPolicy();

	const UPCGUtilsDynMeshSelectionFactoryData* SelectionFactory = nullptr;
	if (!FPCGUtilsDynMeshProcessFunctions::ResolveSelectorFromPin(
		Context, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin, SelectionFactory))
	{
		return true;
	}

	// The node's own filters, built once from its settings for every input and every deferred Builder.
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors;
	if (!Settings->CreateInlineSelectors(Context, InlineSelectors))
	{
		return true;
	}

	// Resolved once, while this node executes - never rediscovered per input, and never from another context.
	const TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Operation = Settings->CreateResolvedProcessOperation(Context);

	// Inline property writes: validate the names once, not per input.
	const FPCGUtilsDynMeshFreeProperties* FreeProperties = Settings->GetInlineFreeProperties();
	const FPCGUtilsDynMeshComputedProperties* ComputedProperties = Settings->GetInlineComputedProperties();
	if (FreeProperties && (!FreeProperties->AnyEnabled() || !PCGUtilsDynMeshProperties::Validate(*FreeProperties, Context)))
	{
		FreeProperties = nullptr;
	}
	if (ComputedProperties && (!ComputedProperties->AnyEnabled() || !PCGUtilsDynMeshProperties::Validate(*ComputedProperties, Context)))
	{
		ComputedProperties = nullptr;
	}

	if (Settings->AcceptsBuilderInputs())
	{
		// Builder inputs are wrapped, never evaluated. Concrete inputs on the same pin still run immediately.
		const int32 BuilderCount = EmitDeferredBuilders(Context, Settings, SelectionFactory, InlineSelectors);
		if (BuilderCount > 0 && (FreeProperties || ComputedProperties))
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("PropertiesOnBuilder",
				"Output properties are not written to Builder results: realizing a Builder keeps the mesh, not "
				"intermediate @Data. Add DynMesh | Properties after Copy Builders to read them."), Context);
		}
	}

	const TArray<FPCGTaggedData>& ProcessInputs =
		Context->InputData.GetInputsByPin(Settings->GetMainInputPinLabel());
	int32 ConcreteInputCount = 0;
	for (const FPCGTaggedData& Input : ProcessInputs)
	{
		ConcreteInputCount += !Input.Data ||
			!Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>() ? 1 : 0;
	}
	// Three passes, so the operations can run in parallel without changing what the node outputs:
	//   1. Prepare (in order): copy each input, rebase and resolve its selection. Allocates and logs as before.
	//   2. Execute: run the operation for every prepared input, in parallel when allowed. Each owns its mesh.
	//   3. Emit (in input order): properties, selection outputs, auxiliary outputs. Output order never changes.
	// See Docs/PCGUtilsDynMesh/ParallelInputs.md.
	struct FPreparedInput
	{
		const FPCGTaggedData* Input = nullptr;
		int32 InvocationInputIndex = 0;
		const UPCGDynamicMeshData* SourceData = nullptr;
		UPCGDynamicMeshData* OutputData = nullptr;
		const UPCGDynamicMeshSelectionData* ProcessSelectionData = nullptr;
		bool bProcessed = false;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		/** Cache Result: the result came from the cache, so the operation is not run for this input. */
		bool bFromCache = false;
		/** Cache Result: a miss; the result is stored under CacheKey once the operation has run. */
		bool bStoreInCache = false;
		FPCGUtilsDynMeshContentHash CacheKey;
	};
	TArray<FPreparedInput> Prepared;
	Prepared.Reserve(ConcreteInputCount);

	// Cache Result. Everything the node reads that is the same for all of its inputs is hashed once: the node class, its
	// settings as the operation sees them (overrides applied), the wiring some nodes skip work for, the seed, how many
	// inputs there are (an operation is told), and every input that is not on the main pin (Selector, operands,
	// Painters, override values). Each main input then adds itself below. See Docs/PCGUtilsDynMesh/ResultCache.md.
	const bool bUseResultCache = ConcreteInputCount > 0 && Settings->UsesResultCache();
	const FName CacheIdentityNames[] = { Settings->Identity.MeshIDAttributeName, Settings->Identity.OperationCountAttributeName };
	FPCGUtilsDynMeshContentHash NodeHash;
	int32 CacheHits = 0;
	if (bUseResultCache)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshProcessBaseElement::HashNodeForCache);
		FPCGUtilsDynMeshHasher Hasher;
		Hasher.AddValue(PCGUtilsDynMeshProcessResultCache::FormatVersion);
		Hasher.AddText(Settings->GetClass()->GetPathName());
		// Inline sub-objects of the settings (a Modifier stack, an inline operation) are hashed by content.
		Hasher.SetContentRoot(Settings);
		Settings->AddProcessOperationToCrc(Hasher);
		if (Operation)
		{
			Operation->AddToConfigCrc(Hasher);
		}
		Hasher.AddValue(Settings->GetOutputWiringCrc());
		Hasher.AddValue(static_cast<int32>(Context->GetSeed()));
		Hasher.AddValue(ConcreteInputCount);
		const FName MainPin = Settings->GetMainInputPinLabel();
		for (const FPCGTaggedData& Other : Context->InputData.TaggedData)
		{
			if (Other.Pin == MainPin || !Other.Data || Other.Data->IsA<UPCGSettingsInterface>())
			{
				continue;
			}
			Hasher.AddText(Other.Pin.ToString());
			PCGUtilsDynMeshProcessResultCache::AddTags(Hasher, Other.Tags);
			Hasher.AddInputData(Other.Data, CacheIdentityNames);
		}
		NodeHash = Hasher.Finalize();
	}

	// Inputs made of mesh pieces (a GC), run after the meshes. See RunPieceInput.
	struct FPieceInput
	{
		const FPCGTaggedData* Input = nullptr;
		const IPCGUtilsDynMeshPieceProvider* Provider = nullptr;
		int32 InvocationInputIndex = 0;
	};
	TArray<FPieceInput> PieceInputs;

	int32 ConcreteInputIndex = 0;
	for (const FPCGTaggedData& Input : ProcessInputs)
	{
		if (Input.Data && Input.Data->IsA<UPCGUtilsDynMeshBuilderFactoryData>())
		{
			continue;
		}
		const int32 InvocationInputIndex = ConcreteInputIndex++;

		if (const IPCGUtilsDynMeshPieceProvider* PieceProvider = PCGUtilsDynMeshPieceProviders::FindForData(Input.Data))
		{
			if (!Settings->AcceptsPieceInputs() || !Operation)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PieceInputRejected",
					"Input {0} ({1}) was skipped: this node does not run on data made of mesh pieces. Convert it to a DynMesh first."),
					FText::AsNumber(InvocationInputIndex), FText::FromString(Input.Data->GetClass()->GetName())), Context);
				continue;
			}
			FPieceInput& PieceInput = PieceInputs.AddDefaulted_GetRef();
			PieceInput.Input = &Input;
			PieceInput.Provider = PieceProvider;
			PieceInput.InvocationInputIndex = InvocationInputIndex;
			continue;
		}

		const UPCGDynamicMeshSelectionData* SelectionData = Cast<const UPCGDynamicMeshSelectionData>(Input.Data);
		const UPCGDynamicMeshData* SourceData = SelectionData
			? SelectionData->GetSourceMeshData() : Cast<const UPCGDynamicMeshData>(Input.Data);
		const UDynamicMesh* SourceObject = SourceData ? SourceData->GetDynamicMesh() : nullptr;
		const UE::Geometry::FDynamicMesh3* SourceMesh = SourceObject ? SourceObject->GetMeshPtr() : nullptr;
		if (!SourceMesh)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("InvalidInput", "DynMesh processor skipped an input with no valid source mesh."), Context);
			continue;
		}

		FPCGUtilsDynMeshContentHash CacheKey;
		if (bUseResultCache)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshProcessBaseElement::HashInputForCache);
			FPCGUtilsDynMeshHasher Hasher;
			Hasher.AddValue(NodeHash.Low);
			Hasher.AddValue(NodeHash.High);
			Hasher.AddValue(InvocationInputIndex);
			PCGUtilsDynMeshProcessResultCache::AddTags(Hasher, Input.Tags);
			// Mesh space is the target actor's local space, and nodes convert to and from world space with it.
			const AActor* SpaceActor = Context->GetTargetActor(SourceData);
			Hasher.AddValue(static_cast<uint8>(SpaceActor ? 1 : 0));
			if (SpaceActor)
			{
				Hasher.AddTransform(SpaceActor->GetActorTransform());
			}
			Hasher.AddInputData(Input.Data, CacheIdentityNames);
			CacheKey = Hasher.Finalize();

			if (const TSharedPtr<const FPCGUtilsDynMeshCachedResult> Cached = FPCGUtilsDynMeshResultCache::Get().Find(CacheKey))
			{
				FPreparedInput& Slot = Prepared.AddDefaulted_GetRef();
				Slot.Input = &Input;
				Slot.InvocationInputIndex = InvocationInputIndex;
				Slot.SourceData = SourceData;
				Slot.bProcessed = true;
				Slot.bFromCache = true;
				PCGUtilsDynMeshProcessResultCache::Restore(Context, *Cached, *SourceData, Settings->Identity,
					Slot.OutputData, Slot.ProcessSelectionData, Slot.Outcome);
				++CacheHits;
				continue;
			}
		}

		TArray<UMaterialInterface*> Materials;
		Materials.Reserve(SourceData->GetMaterials().Num());
		for (UMaterialInterface* Material : SourceData->GetMaterials())
		{
			Materials.Add(Material);
		}

		// Immediate mode never mutates upstream data: the process always operates on its own copy. The copy is
		// still the input, modified: it starts from the input's metadata (every domain, @Data included) and target
		// actor, and only the mesh is replaced. A bare new data here silently drops every attribute upstream nodes
		// wrote, for every process node at once.
		// PCGUtils DynMesh data: a DynMesh to every node, plus the records the next PCGUtils node can reuse.
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshData>(Context);
		OutputData->InitializeFromData(SourceData);
		OutputData->Initialize(UE::Geometry::FDynamicMesh3(*SourceMesh), MoveTemp(Materials));

		// Rebind the input onto the freshly copied mesh, then run the same explicit resolver the deferred path
		// uses, so selection semantics are identical in both modes.
		const UPCGData* RebasedInput = static_cast<const UPCGData*>(OutputData);
		if (SelectionData)
		{
			UPCGDynamicMeshSelectionData* RebasedSelection =
				PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
			RebasedSelection->Initialize(OutputData, SelectionData->GetSelection());
			RebasedInput = RebasedSelection;
		}

		const FPCGUtilsDynMeshResolvedInput Resolved = FPCGUtilsDynMeshProcessFunctions::ResolveInput(
			RebasedInput, SelectionFactory, Policy, Context, InlineSelectors);
		if (!Resolved.IsValid())
		{
			continue;
		}

		FPreparedInput& Slot = Prepared.AddDefaulted_GetRef();
		Slot.Input = &Input;
		Slot.InvocationInputIndex = InvocationInputIndex;
		Slot.SourceData = SourceData;
		Slot.OutputData = OutputData;
		Slot.ProcessSelectionData = Resolved.SelectionData;
		Slot.bStoreInCache = bUseResultCache;
		Slot.CacheKey = CacheKey;
	}

	if (Operation)
	{
		// Each gate is checked on its own so the Verbose line can name the one that kept this node serial.
		const TCHAR* SerialReason = nullptr;
		if (!Settings->SupportsParallelInputs())
		{
			SerialReason = TEXT("this node opts out");
		}
		else if (Settings->bDisableParallelInputs)
		{
			SerialReason = TEXT("Disable Parallel is set");
		}
		else if (!Operation->SupportsParallelExecute())
		{
			SerialReason = TEXT("the operation opts out in its current settings");
		}
		else if (!PCGUtilsParallelInputs::IsEnabledGlobally())
		{
			SerialReason = TEXT("pcgutils.ParallelInputs is 0");
		}
		if (SerialReason && Prepared.Num() >= 2)
		{
			UE_LOG(LogPCGUtilsDynMesh, Verbose, TEXT("%s: parallel inputs off (%s); processing %d inputs one at a time."),
				*Settings->GetClass()->GetName(), SerialReason, Prepared.Num());
		}

		PCGUtilsParallelInputs::ForEach(Context, Prepared.Num(), SerialReason == nullptr,
			[&Prepared, &Operation, Context, ConcreteInputCount](int32 SlotIndex)
		{
			FPreparedInput& Slot = Prepared[SlotIndex];
			if (Slot.bFromCache)
			{
				return;
			}
			FPCGUtilsDynMeshProcessInvocation Invocation;
			Invocation.Context = Context;
			Invocation.MeshData = Slot.OutputData;
			Invocation.SelectionData = Slot.ProcessSelectionData;
			// Immediate mode still has the untouched upstream data around; hand it to the operation for
			// anything the working copy does not carry (Data-domain attributes and the like).
			Invocation.SourceMeshData = Slot.SourceData;
			Invocation.InputIndex = Slot.InvocationInputIndex;
			Invocation.InputCount = ConcreteInputCount;

			Slot.bProcessed = Operation->ExecuteOnIslands(Invocation, Slot.Outcome);
		});
	}
	else
	{
		// Unmigrated processes run through ProcessMesh, which may reach anything on the context: always serial.
		for (FPreparedInput& Slot : Prepared)
		{
			if (!Slot.bFromCache)
			{
				Slot.bProcessed = ProcessMesh(Slot.OutputData, Slot.ProcessSelectionData, Context);
			}
		}
	}

	if (bUseResultCache)
	{
		// A run that told the user something is not kept: reusing it would hide the message next time.
#if WITH_EDITOR
		const bool bLoggedOnGraph = Context->Node && Context->HasVisualLogs();
#else
		const bool bLoggedOnGraph = false;
#endif
		int32 Stored = 0;
		for (const FPreparedInput& Slot : Prepared)
		{
			// Before the emit pass below writes properties and the mesh identity onto the result: those are redone
			// for a reused result, from the input it is reused for.
			if (Slot.bStoreInCache && Slot.bProcessed && !bLoggedOnGraph)
			{
				PCGUtilsDynMeshProcessResultCache::Store(Slot.CacheKey, *Slot.OutputData, Slot.ProcessSelectionData, Slot.Outcome);
				++Stored;
			}
		}
		const FPCGUtilsDynMeshResultCache& Cache = FPCGUtilsDynMeshResultCache::Get();
		UE_LOG(LogPCGUtilsDynMesh, Verbose, TEXT("%s: Cache Result reused %d of %d inputs and stored %d%s. The cache holds %d results, %.1f MB."),
			*Settings->GetClass()->GetName(), CacheHits, Prepared.Num(), Stored,
			bLoggedOnGraph ? TEXT(" (nothing stored: the node logged a warning or an error)") : TEXT(""),
			Cache.NumEntries(), static_cast<double>(Cache.NumBytes()) / (1024.0 * 1024.0));
	}

	for (FPreparedInput& Slot : Prepared)
	{
		if (!Slot.bProcessed)
		{
			continue;
		}

		const FPCGTaggedData& Input = *Slot.Input;
		UPCGDynamicMeshData* OutputData = Slot.OutputData;
		const FPCGUtilsDynMeshProcessOutcome& Outcome = Slot.Outcome;

		if (FreeProperties)
		{
			PCGUtilsDynMeshProperties::Write(*OutputData, *FreeProperties);
		}
		if (Settings->bWriteMeshID && Slot.SourceData)
		{
			PCGUtilsDynMeshIdentity::Stamp(*OutputData, *Slot.SourceData, Settings->Identity, Settings->ChangesMeshTopology());
		}

		// Tag-mode properties (Is Closed) land on the output's tags, which start as the input's.
		TSet<FString> OutputTags = Input.Tags;
		if (ComputedProperties)
		{
			PCGUtilsDynMeshProperties::Write(*OutputData, *ComputedProperties, &OutputTags);
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Tags = MoveTemp(OutputTags);
		if (Settings->bOutputSelectionData)
		{
			// The same function decides what a Builder chain hands on, so both modes always agree.
			UE::Geometry::FGeometrySelection OutputSelection;
			const UDynamicMesh* ProcessedObject = OutputData->GetDynamicMesh();
			const UE::Geometry::FDynamicMesh3* ProcessedMesh = ProcessedObject ? ProcessedObject->GetMeshPtr() : nullptr;
			if (!ProcessedMesh || !FPCGUtilsDynMeshProcessFunctions::BuildOutputSelection(
				*ProcessedMesh, Policy, Outcome, Slot.ProcessSelectionData, OutputSelection))
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("CompleteSelectionOutputFailed", "DynMesh processor could not create its full-mesh selection output."),
					Context);
				// The output entry was already added; drop it again so nothing half-made is emitted.
				Context->OutputData.TaggedData.Pop();
				continue;
			}
			UPCGDynamicMeshSelectionData* OutputSelectionData =
				PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
			OutputSelectionData->Initialize(OutputData, MoveTemp(OutputSelection));
			Output.Data = OutputSelectionData;
		}
		else
		{
			Output.Data = OutputData;
		}
		Output.Pin = Settings->GetMainOutputPinLabel();

		// Generic secondary mesh results (e.g. a Boolean operand partition). Each rides its own named pin and
		// inherits this input's tags. Deferred Builder chains never reach here - they carry a single mesh.
		for (const FPCGUtilsDynMeshAuxiliaryMeshOutput& Aux : Outcome.AuxiliaryMeshOutputs)
		{
			if (Aux.Pin.IsNone() || !Aux.MeshData) { continue; }
			FPCGTaggedData& AuxOutput = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			AuxOutput.Data = Aux.MeshData;
			AuxOutput.Pin = Aux.Pin;
		}

		// Generic companion data inherits the corresponding primary input's tags.
		for (const FPCGUtilsDynMeshAuxiliaryDataOutput& Aux : Outcome.AuxiliaryDataOutputs)
		{
			if (Aux.Pin.IsNone() || !Aux.Data) { continue; }
			FPCGTaggedData& AuxOutput = Context->OutputData.TaggedData.Emplace_GetRef(Input);
			AuxOutput.Data = Aux.Data;
			AuxOutput.Pin = Aux.Pin;
			AuxOutput.Tags.Append(Aux.Tags);
		}
	}
	if (!PieceInputs.IsEmpty())
	{
		check(Operation);
		TArray<const UPCGData*> PieceSelectors;
		for (const FPCGTaggedData& SelectorInput : Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin))
		{
			if (PCGUtilsDynMeshPieceProviders::FindForSelector(SelectorInput.Data))
			{
				PieceSelectors.AddUnique(SelectorInput.Data);
			}
		}
		const bool bParallelPieces = Settings->AllowsParallelInputs() && Operation->SupportsParallelExecute();
		if (Settings->bOutputSelectionData || FreeProperties || ComputedProperties)
		{
			PCGLog::LogWarningOnGraph(LOCTEXT("PieceInputsNoMeshOutputs",
				"Output Selection Data and output properties describe a DynMesh; they are not written for inputs made of pieces (GC inputs)."), Context);
		}
		for (const FPieceInput& PieceInput : PieceInputs)
		{
			if (const UPCGData* Result = RunPieceInput(Context, *Operation, *PieceInput.Provider, PieceInput.Input->Data,
				PieceSelectors, SelectionFactory, InlineSelectors, Policy, PieceInput.InvocationInputIndex, ConcreteInputCount, bParallelPieces))
			{
				FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(*PieceInput.Input);
				Output.Data = Result;
				Output.Pin = Settings->GetMainOutputPinLabel();
			}
		}
	}
	else if (ConcreteInputCount > 0)
	{
		for (const FPCGTaggedData& SelectorInput : Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin))
		{
			if (PCGUtilsDynMeshPieceProviders::FindForSelector(SelectorInput.Data))
			{
				PCGLog::LogWarningOnGraph(LOCTEXT("PieceSelectorWithoutPieces",
					"Selector pin: a piece selector (GC Selector) is connected, but no input is made of pieces, so it chose nothing. On a DynMesh input use a DynMesh Selector."), Context);
				break;
			}
		}
	}

	Settings->EmitAdditionalOutputs(Context);
	Settings->EmitSelectorOutputs(Context);
	return true;
}

const UPCGData* FPCGUtilsDynMeshProcessBaseElement::RunPieceInput(
	FPCGContext* Context,
	const FPCGUtilsDynMeshProcessOperation& Operation,
	const IPCGUtilsDynMeshPieceProvider& Provider,
	const UPCGData* InputData,
	TConstArrayView<const UPCGData*> PieceSelectors,
	const UPCGUtilsDynMeshSelectionFactoryData* SelectionFactory,
	TConstArrayView<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>> InlineSelectors,
	const FPCGUtilsDynMeshProcessSelectionPolicy& Policy,
	int32 InputIndex,
	int32 InputCount,
	bool bParallel)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsDynMeshProcessBaseElement::RunPieceInput);
	const TSharedPtr<IPCGUtilsDynMeshPieceSession> Session = Provider.Open(Context, InputData, PieceSelectors, InputIndex);
	if (!Session)
	{
		return nullptr;
	}

	// The same three passes as mesh inputs. Prepare, in order: take each piece and resolve its element selection
	// (selectors are evaluated on the executing thread). Execute: the operation on every piece, then the piece is given
	// back; the first piece alone, the rest in parallel. Then one publish.
	struct FPieceWork
	{
		FPCGUtilsDynMeshPiece Piece;
		const UPCGDynamicMeshSelectionData* SelectionData = nullptr;
		bool bRun = false;
		bool bGivenBack = false;
		FPCGUtilsDynMeshProcessOutcome Outcome;
		FText Error;
	};
	TArray<FPieceWork> Works;
	Works.SetNum(Session->Num());
	const bool bHasElementSelector = SelectionFactory != nullptr || !InlineSelectors.IsEmpty();
	int32 NumToRun = 0;
	for (int32 Index = 0; Index < Works.Num(); ++Index)
	{
		FPieceWork& Work = Works[Index];
		if (!Session->Take(Context, Index, Work.Piece) || !Work.Piece.MeshData)
		{
			return nullptr;
		}
		const FPCGUtilsDynMeshResolvedInput Resolved = FPCGUtilsDynMeshProcessFunctions::ResolveInput(
			Work.Piece.MeshData, SelectionFactory, Policy, Context, InlineSelectors);
		if (!Resolved.IsValid())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PieceSelectionFailed",
				"Input {0}, {1}: the selection for this piece could not be resolved (see the message above); the input was skipped."),
				FText::AsNumber(InputIndex), Work.Piece.Label), Context);
			return nullptr;
		}
		Work.SelectionData = Resolved.SelectionData;
		// A Selector that chooses nothing on this piece leaves the piece alone, as it leaves an island alone.
		Work.bRun = !(bHasElementSelector && Work.SelectionData && Work.SelectionData->GetSelection().IsEmpty());
		NumToRun += Work.bRun ? 1 : 0;
	}

	TArray<int32> ToRun;
	ToRun.Reserve(NumToRun);
	for (int32 Index = 0; Index < Works.Num(); ++Index)
	{
		if (Works[Index].bRun) { ToRun.Add(Index); }
	}

	const PCGUtilsWorkUnits::FRunResult RunResult = PCGUtilsWorkUnits::Run(Context, ToRun.Num(), bParallel, [&](int32 Unit)
	{
		const int32 Index = ToRun[Unit];
		FPieceWork& Work = Works[Index];
		FPCGUtilsDynMeshProcessInvocation Invocation;
		Invocation.Context = Context;
		Invocation.MeshData = Work.Piece.MeshData;
		Invocation.SelectionData = Work.SelectionData;
		// The piece's own data carries the values its settings read (@Data of the piece).
		Invocation.SourceMeshData = Work.Piece.MeshData;
		Invocation.InputIndex = InputIndex;
		Invocation.InputCount = InputCount;
		// One of several runs for this input: summaries go to the report and are logged once, below.
		Invocation.bIsIsland = true;
		Invocation.IslandIndex = Unit;
		if (!Operation.Execute(Invocation, Work.Outcome))
		{
			return false;
		}
		Work.bGivenBack = Session->GiveBack(Context, Index, Work.Piece, Work.Error);
		return Work.bGivenBack;
	});

	TSharedPtr<FPCGUtilsDynMeshIslandReport> Report;
	int32 NumRefused = 0;
	FText FirstRefusal;
	for (const int32 Index : ToRun)
	{
		FPieceWork& Work = Works[Index];
		if (Work.Outcome.IslandReport)
		{
			if (Report) { Report->Merge(*Work.Outcome.IslandReport); }
			else { Report = Work.Outcome.IslandReport; }
		}
		if (!Work.Error.IsEmpty())
		{
			if (NumRefused++ == 0) { FirstRefusal = Work.Error; }
		}
	}
	if (Report)
	{
		FPCGUtilsDynMeshProcessInvocation WholeInput;
		WholeInput.Context = Context;
		WholeInput.InputIndex = InputIndex;
		WholeInput.InputCount = InputCount;
		Operation.LogIslandReport(WholeInput, *Report);
	}
	if (NumRefused > 0)
	{
		// One message for the input: the first refused piece in full, and how many more there were.
		PCGLog::LogErrorOnGraph(NumRefused == 1
			? FText::Format(LOCTEXT("PieceRefused", "Input {0}: {1} That piece keeps its input geometry."), FText::AsNumber(InputIndex), FirstRefusal)
			: FText::Format(LOCTEXT("PiecesRefused", "Input {0}: {1} {2} more pieces were refused for the same kind of reason. Those pieces keep their input geometry."),
				FText::AsNumber(InputIndex), FirstRefusal, FText::AsNumber(NumRefused - 1)), Context);
	}
	if (RunResult.FirstFailed == 0 && NumRefused == 0)
	{
		// The first piece's operation failed and logged why; every piece would fail the same way.
		return nullptr;
	}

	UE_LOG(LogPCGUtilsDynMesh, Verbose, TEXT("Piece input %d: %d of %d pieces processed%s."), InputIndex, ToRun.Num(), Works.Num(),
		RunResult.bRanInParallel ? TEXT(" (in parallel)") : TEXT(""));
	return Session->Publish(Context);
}

#undef LOCTEXT_NAMESPACE
