// Copyright Max Harris

#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "PCGUtilsSettingsBase.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshFactoryData.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshSelectionSource"

namespace
{
	UE::Geometry::EGeometryElementType ToGeometryElementType(
		EPCGUtilsDynMeshSelectionElementType ElementType)
	{
		switch (ElementType)
		{
		case EPCGUtilsDynMeshSelectionElementType::Vertex:
			return UE::Geometry::EGeometryElementType::Vertex;
		case EPCGUtilsDynMeshSelectionElementType::Edge:
			return UE::Geometry::EGeometryElementType::Edge;
		case EPCGUtilsDynMeshSelectionElementType::Triangle:
		default:
			return UE::Geometry::EGeometryElementType::Face;
		}
	}
}

FName UPCGUtilsDynMeshSelectionSourceSettings::GetMainOutputPin() const
{
	return Representation == EPCGUtilsDynMeshSelectionRepresentation::Selector
		? PCGUtilsDynMeshSelectionFactoryConstants::OutputPin
		: PCGUtilsDynMeshSelectionSourceConstants::SelectionPin;
}

UPCGUtilsDynMeshFactoryData* UPCGUtilsDynMeshSelectionSourceSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	UPCGUtilsDynMeshSelectionFactoryData* Selector =
		Cast<UPCGUtilsDynMeshSelectionFactoryData>(InFactory);
	if (!Selector)
	{
		return nullptr;
	}
	Selector->bInvertSelection = bInvertSelection;
	Selector->SelectionDomain = SelectionDomain;

	UE::Geometry::EGeometryElementType FixedElementType;
	if (Selector->GetFixedElementType(FixedElementType) && !Selector->SupportsSelectionDomain(FixedElementType))
	{
		// Exact failed invariant: the chosen domain, and the domains this selector can test instead.
		TArray<FString> Supported;
		const TPair<UE::Geometry::EGeometryElementType, const TCHAR*> Domains[] = {
			{UE::Geometry::EGeometryElementType::Vertex, TEXT("Vertices")},
			{UE::Geometry::EGeometryElementType::Edge, TEXT("Edges")},
			{UE::Geometry::EGeometryElementType::Face, TEXT("Triangles")}};
		for (const TPair<UE::Geometry::EGeometryElementType, const TCHAR*>& Domain : Domains)
		{
			if (Selector->SupportsSelectionDomain(Domain.Key))
			{
				Supported.Add(Domain.Value);
			}
		}
		const UEnum* DomainEnum = StaticEnum<EPCGUtilsDynMeshSelectorDomain>();
#if WITH_EDITOR
		const FText NodeName = GetUndecoratedNodeTitle();
#else
		const FText NodeName = FText::FromString(GetClass()->GetName());
#endif
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("UnsupportedSelectionDomain",
			"{0}: Selection Domain is '{1}', but this selector can only test {2}. Set Selection Domain to Auto or to one of those."),
			NodeName, DomainEnum->GetDisplayNameTextByValue(static_cast<int64>(SelectionDomain)),
			FText::FromString(Supported.IsEmpty() ? FString(TEXT("no element type directly")) : FString::Join(Supported, TEXT(", ")))),
			InContext);
		return nullptr;
	}
	return Super::CreateFactory(InContext, Selector);
}

void UPCGUtilsDynMeshSelectionSourceSettings::PostInitProperties()
{
	Super::PostInitProperties();
	bShowSelectionDomain = ExposesSelectionDomain();
}

#if WITH_EDITOR
TArray<FPCGPreConfiguredSettingsInfo> UPCGUtilsDynMeshSelectionSourceSettings::MakeRepresentationPresets(
	const FText& DisplayName, int32 SelectorIndex, int32 SelectionIndex)
{
	// SelectionIndex stays part of the contract - ApplyPreconfiguredSettings still honours it for graphs
	// created before the alias was withdrawn - it simply no longer earns a palette entry of its own.
	(void)SelectionIndex;
	return {
		{SelectorIndex,
			DisplayName,
			LOCTEXT("SelectorPresetTooltip",
				"Authors the selection as a deferred, composable Selector. Switch Representation on the placed "
				"node to materialize a mesh-bound Selection instead."),
			LOCTEXT("SelectorPresetSearchHints", "select selector selection deferred materialized DynMesh")}
	};
}

bool UPCGUtilsDynMeshSelectionSourceSettings::ApplyRepresentationPreset(
	int32 PreconfiguredIndex, int32 SelectorIndex, int32 SelectionIndex,
	EPCGUtilsDynMeshSelectionRepresentation& OutRepresentation)
{
	if (PreconfiguredIndex == SelectorIndex)
	{
		OutRepresentation = EPCGUtilsDynMeshSelectionRepresentation::Selector;
		return true;
	}
	if (PreconfiguredIndex == SelectionIndex)
	{
		OutRepresentation = EPCGUtilsDynMeshSelectionRepresentation::Selection;
		return true;
	}
	return false;
}

FString UPCGUtilsDynMeshSelectionSourceSettings::GetNodeTitleDomainGlyph() const
{
	if (Representation == EPCGUtilsDynMeshSelectionRepresentation::Selection)
	{
		if (!bSupportsMaterializedElementTypeOverride)
		{
			return FString();
		}
		switch (SelectionElementType)
		{
		case EPCGUtilsDynMeshSelectionElementType::Vertex:
			return PCGUtilsNodeTitleMarks::VertexGlyph;
		case EPCGUtilsDynMeshSelectionElementType::Edge:
			return PCGUtilsNodeTitleMarks::EdgeGlyph;
		case EPCGUtilsDynMeshSelectionElementType::Triangle:
		default:
			return PCGUtilsNodeTitleMarks::TriangleGlyph;
		}
	}

	if (!ExposesSelectionDomain())
	{
		return FString();
	}
	switch (SelectionDomain)
	{
	case EPCGUtilsDynMeshSelectorDomain::Vertices:
		return PCGUtilsNodeTitleMarks::VertexGlyph;
	case EPCGUtilsDynMeshSelectorDomain::Edges:
		return PCGUtilsNodeTitleMarks::EdgeGlyph;
	case EPCGUtilsDynMeshSelectorDomain::Triangles:
		return PCGUtilsNodeTitleMarks::TriangleGlyph;
	case EPCGUtilsDynMeshSelectorDomain::Auto:
	default:
		return FString();
	}
}

bool UPCGUtilsDynMeshSelectionSourceSettings::IsNodeTitleDecorationProperty(const FName& InPropertyName) const
{
	return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshSelectionSourceSettings, bInvertSelection) ||
		InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshSelectionSourceSettings, SelectionDomain) ||
		InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshSelectionSourceSettings, Representation) ||
		InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsDynMeshSelectionSourceSettings, SelectionElementType);
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGUtilsDynMeshSelectionSourceSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, MakeRepresentationPresets(GetUndecoratedNodeTitle(),
		PCGUtilsDynMeshSelectionSourceConstants::SelectorPreconfiguredIndex,
		PCGUtilsDynMeshSelectionSourceConstants::SelectionPreconfiguredIndex));
}

void UPCGUtilsDynMeshSelectionSourceSettings::ApplyPreconfiguredSettings(
	const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	ApplyRepresentationPreset(PreconfiguredInfo.PreconfiguredIndex,
		PCGUtilsDynMeshSelectionSourceConstants::SelectorPreconfiguredIndex,
		PCGUtilsDynMeshSelectionSourceConstants::SelectionPreconfiguredIndex, Representation);
}
#endif

const FPCGDataTypeBaseId& UPCGUtilsDynMeshSelectionSourceSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

#if WITH_EDITOR
void UPCGUtilsDynMeshSelectionSourceSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
	TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode)
	{
		InOutNode->RenameInputPin(TEXT("In"), PCGUtilsDynMeshSelectionSourceConstants::CandidatesPin);
		InOutNode->RenameInputPin(TEXT("Factories"), TEXT("Selectors"));
		InOutNode->RenameInputPin(TEXT("Mesh"), PCGUtilsDynMeshSelectionSourceConstants::CandidatesPin);
		InOutNode->RenameOutputPin(TEXT("Selection Factory"), PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
	}
}
#endif

TArray<FPCGPinProperties> UPCGUtilsDynMeshSelectionSourceSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (Representation == EPCGUtilsDynMeshSelectionRepresentation::Selection)
	{
		FPCGDataTypeIdentifier CandidateTypes(EPCGDataType::DynamicMesh);
		CandidateTypes |= FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass());
		Pins.Emplace_GetRef(PCGUtilsDynMeshSelectionSourceConstants::CandidatesPin,
			MoveTemp(CandidateTypes), true, true).SetRequiredPin();
	}
	Pins.Append(SourceInputPinProperties());
	return Pins;
}

TArray<FPCGPinProperties> UPCGUtilsDynMeshSelectionSourceSettings::OutputPinProperties() const
{
	if (Representation == EPCGUtilsDynMeshSelectionRepresentation::Selector)
	{
		return Super::OutputPinProperties();
	}

	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGUtilsDynMeshSelectionSourceConstants::SelectionPin,
		FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass()), true, true).SetRequiredPin();
	return Pins;
}

FPCGElementPtr UPCGUtilsDynMeshSelectionSourceSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsDynMeshSelectionSourceElement>();
}

UE::Geometry::EGeometryElementType
UPCGUtilsDynMeshSelectionSourceSettings::GetMaterializedElementType() const
{
	return ToGeometryElementType(SelectionElementType);
}

bool FPCGUtilsDynMeshSelectionSourceElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsDynMeshSelectionSourceSettings* Settings =
		Context->GetInputSettings<UPCGUtilsDynMeshSelectionSourceSettings>();
	check(Settings);

	UPCGUtilsDynMeshSelectionFactoryData* Selector =
		Cast<UPCGUtilsDynMeshSelectionFactoryData>(Settings->CreateFactory(Context));
	if (!Selector)
	{
		return true;
	}

	if (!Selector->Prepare(Context))
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("SelectorPreparationFailed", "Selector preparation failed."), Context);
		return true;
	}

	for (const FPCGPinProperties& InputPin : Settings->SourceInputPinProperties())
	{
		for (const FPCGTaggedData& TaggedData : Context->InputData.GetInputsByPin(InputPin.Label))
		{
			Selector->AddDataDependency(TaggedData.Data);
		}
	}

	if (Settings->Representation == EPCGUtilsDynMeshSelectionRepresentation::Selector)
	{
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = Selector;
		Output.Pin = PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
		return true;
	}

	FPCGUtilsDynMeshSelectionDomain Domain;
	Domain.ElementType = Settings->GetMaterializedElementType();
	Domain.TopologyType = UE::Geometry::EGeometryTopologyType::Triangle;

	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(
		PCGUtilsDynMeshSelectionSourceConstants::CandidatesPin))
	{
		const UPCGDynamicMeshSelectionData* IncomingSelectionData =
			Cast<const UPCGDynamicMeshSelectionData>(Input.Data);
		const UPCGDynamicMeshData* MeshData = IncomingSelectionData
			? IncomingSelectionData->GetSourceMeshData()
			: Cast<const UPCGDynamicMeshData>(Input.Data);
		const UDynamicMesh* DynamicMesh = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		const UE::Geometry::FDynamicMesh3* Mesh = DynamicMesh ? DynamicMesh->GetMeshPtr() : nullptr;
		if (!MeshData || !Mesh)
		{
			PCGLog::LogWarningOnGraph(
				LOCTEXT("InvalidCandidates", "Selection query skipped invalid Candidates or a missing source mesh."), Context);
			continue;
		}

		FPCGUtilsDynMeshSelectionEvaluationContext EvaluationContext(MeshData, *Mesh, Domain);
		UE::Geometry::FGeometrySelection ResultSelection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(
			Selector, EvaluationContext, Context, ResultSelection))
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("SelectorEvaluationFailed", "Selector could not be materialized in the requested element domain."), Context);
			continue;
		}

		if (IncomingSelectionData)
		{
			UE::Geometry::FGeometrySelection ConvertedCandidates;
			if (!PCGUtilsDynMeshSelectionDomains::ConvertSelection(
				MeshData, *Mesh, IncomingSelectionData->GetSelection(), Domain.ElementType,
				true, ConvertedCandidates))
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("CandidateConversionFailed", "Incoming Selection could not be converted to the query's element domain."), Context);
				continue;
			}
			ResultSelection.Selection = ConvertedCandidates.Selection.Intersect(ResultSelection.Selection);
		}

		UPCGDynamicMeshSelectionData* OutputData =
			PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshSelectionData>(Context);
		OutputData->Initialize(MeshData, MoveTemp(ResultSelection));
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGUtilsDynMeshSelectionSourceConstants::SelectionPin;
	}

	return true;
}

void FPCGUtilsDynMeshSelectionSourceElement::DisabledPassThroughData(FPCGContext* Context) const
{
	if (Context)
	{
		Context->OutputData.TaggedData.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
