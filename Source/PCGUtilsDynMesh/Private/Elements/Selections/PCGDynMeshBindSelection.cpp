// Copyright Max Harris

#include "Elements/Selections/PCGDynMeshBindSelection.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshBindSelection"

#if WITH_EDITOR
FText UPCGDynMeshBindSelectionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Select | Bind");
}

FText UPCGDynMeshBindSelectionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Binds a Selector to a mesh or Builder so you can see it: inspect the output (A) and the mesh is shown with the "
		"selection solved on it (a Builder through its preview), with the counts in the Summary.\n\n"
		"Binding does not change what is selected. The bound Selector keeps the rule and selects exactly what the rule "
		"selects on whatever mesh a node uses it on, in that node's element type (vertices, edges or triangles). Nothing "
		"is written to the mesh and no element IDs are stored. AND, OR, NOT, Expand, Contract, Select Connected and "
		"Select Boundary keep a bound input bound, so their output can be inspected too.\n\n"
		"What can go stale: only the picture. Used after the mesh has changed (an Extrude, a Remesh, a weld), the Selector "
		"selects what its rule selects on the changed mesh, which can differ from what inspecting it showed. A bound "
		"PolyGroup-layer Selector (a Result pin, Planar Cut or Boolean outputs) selects nothing once a node drops that "
		"layer (Remesh), and a weld keeps one face's value.\n\n"
		"Several meshes give one bound Selector each; several Selectors are each bound to every mesh. A DynMesh Selection "
		"binds to its mesh (its selection is not applied). A bound Selector wired in is re-bound to this mesh. "
		"DynMesh | Realize Selection is different: it applies Selectors and outputs DynMesh Selection data.");
}
#endif

const FPCGDataTypeBaseId& UPCGDynMeshBindSelectionSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGDynMeshBindSelectionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGDataTypeIdentifier MeshTypes(EPCGDataType::DynamicMesh);
	MeshTypes |= FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass());
	MeshTypes |= FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	FPCGPinProperties& MeshPin = Pins.Emplace_GetRef(PCGDynMeshBindSelectionConstants::MeshPin, MoveTemp(MeshTypes), true, true);
	MeshPin.SetRequiredPin();
#if WITH_EDITOR
	MeshPin.Tooltip = LOCTEXT("MeshPinTooltip", "The mesh to bind to: DynMesh data, DynMesh Selection data (bound to its mesh) or a Builder (shown through its preview).");
#endif
	FPCGPinProperties& SelectorPin = Pins.Emplace_GetRef(PCGDynMeshBindSelectionConstants::SelectorInputPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), true, true);
	SelectorPin.SetRequiredPin();
#if WITH_EDITOR
	SelectorPin.Tooltip = LOCTEXT("SelectorPinTooltip", "The Selector to bind: any rule Selector, or a bound one (re-bound to this mesh).");
#endif
	return Pins;
}

FPCGElementPtr UPCGDynMeshBindSelectionSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshBindSelectionElement>();
}

bool FPCGDynMeshBindSelectionElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);

	const TArray<FPCGTaggedData> Meshes = Context->InputData.GetInputsByPin(PCGDynMeshBindSelectionConstants::MeshPin);
	const TArray<FPCGTaggedData> Selectors = Context->InputData.GetInputsByPin(PCGDynMeshBindSelectionConstants::SelectorInputPin);

	TArray<TPair<const UPCGUtilsDynMeshSelectionFactoryData*, int32>> Rules;
	for (int32 Index = 0; Index < Selectors.Num(); ++Index)
	{
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Selectors[Index].Data);
		if (!Selector)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotASelector",
				"Select | Bind: Selector input {0} is {1}, not a DynMesh Selector; it was skipped."),
				FText::AsNumber(Index), FText::FromString(Selectors[Index].Data ? Selectors[Index].Data->GetClass()->GetName() : FString(TEXT("empty")))), Context);
			continue;
		}
		Rules.Emplace(Selector, Index);
	}

	for (int32 MeshIndex = 0; MeshIndex < Meshes.Num(); ++MeshIndex)
	{
		const FPCGTaggedData& MeshInput = Meshes[MeshIndex];
		const UPCGData* Target = PCGUtilsDynMeshBoundSelectors::NormalizeTarget(MeshInput.Data);
		if (!Target)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotAMesh",
				"Select | Bind: Mesh input {0} is {1}; expected DynMesh data, a DynMesh Selection with a mesh, or a Builder. It was skipped."),
				FText::AsNumber(MeshIndex), FText::FromString(MeshInput.Data ? MeshInput.Data->GetClass()->GetName() : FString(TEXT("empty")))), Context);
			continue;
		}
		const UPCGData* Targets[] = { Target };
		for (const TPair<const UPCGUtilsDynMeshSelectionFactoryData*, int32>& Rule : Rules)
		{
			UPCGDynMeshBoundSelectionFactoryData* Bound = PCGUtilsDynMeshBoundSelectors::Bind(Context, Rule.Key, Targets, TEXT("Bind"));
			if (!Bound) { continue; }
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
			Output.Data = Bound;
			Output.Pin = PCGDynMeshBindSelectionConstants::SelectorOutputPin;
			Output.Tags = MeshInput.Tags;
			Output.Tags.Append(Selectors[Rule.Value].Tags);
		}
	}
	return true;
}

void FPCGDynMeshBindSelectionElement::DisabledPassThroughData(FPCGContext* Context) const
{
	if (Context)
	{
		Context->OutputData.TaggedData.Reset();
	}
}

#undef LOCTEXT_NAMESPACE
