// Copyright Max Harris

#include "Elements/Conversion/PCGDynMeshFromBoundSelector.h"

#include "Data/PCGDynamicMeshData.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshFromBoundSelector"

#if WITH_EDITOR
FText UPCGDynMeshFromBoundSelectorSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | From Bound Selector");
}

FText UPCGDynMeshFromBoundSelectorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Gives the meshes a bound Selector is bound to, as DynMesh data: one output per bound mesh, with the Selector "
		"input's tags. The meshes are passed on as they are; nothing is selected, copied or changed. A Selector that is "
		"not bound (bind it with Select | Bind) or is bound to a Builder (build it with DynMesh | From Builder first) is "
		"an error.");
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshFromBoundSelectorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Pin = Pins.Emplace_GetRef(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin,
		FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(), true, true);
	Pin.SetRequiredPin();
#if WITH_EDITOR
	Pin.Tooltip = LOCTEXT("PinTooltip", "Bound Selectors: from Select | Bind, a Result pin, or a Selector node fed a bound Selector.");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshFromBoundSelectorSettings::OutputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true)};
}

FPCGElementPtr UPCGDynMeshFromBoundSelectorSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshFromBoundSelectorElement>();
}

bool FPCGDynMeshFromBoundSelectorElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshFromBoundSelectorElement::ExecuteInternal);
	check(Context);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGUtilsDynMeshProcessConstants::BoundSelectorInputPin);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Inputs[Index].Data);
		if (!Selector)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotSelector",
				"DynMesh | From Bound Selector: input {0} on pin 'Bound Selector' is not a DynMesh Selector."), FText::AsNumber(Index)), Context);
			continue;
		}

		const TArray<const UPCGData*> Targets = PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Selector);
		if (Targets.IsEmpty())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotBound",
				"DynMesh | From Bound Selector: Selector {0} on pin 'Bound Selector' is not bound to a mesh. Bind it with Select | Bind."),
				FText::AsNumber(Index)), Context);
			continue;
		}

		for (const UPCGData* Target : Targets)
		{
			if (!Cast<UPCGDynamicMeshData>(Target))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("IsBuilder",
					"DynMesh | From Bound Selector: Selector {0} on pin 'Bound Selector' is bound to {1}, which has no mesh until it "
					"is built. Build it with DynMesh | From Builder and bind the Selector to the result."),
					FText::AsNumber(Index), FText::FromString(PCGUtilsDynMeshBoundSelectors::DescribeTarget(Target))), Context);
				continue;
			}
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Inputs[Index]);
			Output.Data = Target;
			Output.Pin = PCGPinConstants::DefaultOutputLabel;
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
