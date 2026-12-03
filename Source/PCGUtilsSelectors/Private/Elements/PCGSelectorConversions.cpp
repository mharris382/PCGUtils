// Copyright Max Harris

#include "Elements/PCGSelectorConversions.h"

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Selectors/PCGUtilsPointSelectorWrappers.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectorConversions"

namespace PCGSelectorConversionsPrivate
{
	/** False, with the exact failed invariant logged, when a match fraction in use is outside 0 to 1. */
	bool CheckMatchFraction(FPCGContext* Context, const FText& NodeTitle, EPCGUtilsElementPointMatch Match, double Fraction)
	{
		if (Match != EPCGUtilsElementPointMatch::AtLeastFraction || (Fraction >= 0.0 && Fraction <= 1.0))
		{
			return true;
		}
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("MatchFraction", "{0}: Conversion > Match Fraction is {1}; expected a value from 0 to 1."),
			NodeTitle, FText::AsNumber(Fraction)), Context);
		return false;
	}

	FText ToVoxelTitle() { return LOCTEXT("ToVoxelTitle", "Selector | To Voxel"); }
	FText ToDynMeshTitle() { return LOCTEXT("ToDynMeshTitle", "Selector | To DynMesh"); }
	FText ToGCTitle() { return LOCTEXT("ToGCTitle", "Selector | To GC"); }

	/** The registry handles RegisterConversions made, for UnregisterConversions. Game thread only. */
	TArray<FPCGUtilsConversionHandle>& ConversionHandles()
	{
		static TArray<FPCGUtilsConversionHandle> Handles;
		return Handles;
	}
}

#if WITH_EDITOR
EPCGSettingsType UPCGUtilsSelectorConversionSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Selectors);
}

FLinearColor UPCGUtilsSelectorConversionSettings::GetNodeTitleColor() const
{
	return PCGUtilsSelectorColors::Neutral();
}

bool UPCGUtilsSelectorConversionSettings::GetCompactNodeIcon(FName& OutCompactNodeIcon) const
{
	OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
	return true;
}
#endif

TArray<FPCGPinProperties> UPCGUtilsSelectorConversionSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Selector = Pins.Emplace_GetRef(PCGUtilsSelectorPins::SelectorLabel, FPCGUtilsSelectorDataTypeInfo::AsId(), true, true);
	Selector.SetRequiredPin();
#if WITH_EDITOR
	Selector.Tooltip = LOCTEXT("SelectorPinTooltip",
		"Selectors: the output of any Selector | node. One selector of this node's domain comes out per input, in input order, with the input's tags.");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGUtilsSelectorConversionSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(GetOutputPinLabel(), GetOutputTypeId(), true, true);
	return Pins;
}

FPCGElementPtr UPCGUtilsSelectorConversionSettings::CreateElement() const
{
	return MakeShared<FPCGUtilsSelectorConversionElement>();
}

bool FPCGUtilsSelectorConversionElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	const UPCGUtilsSelectorConversionSettings* Settings = Context->GetInputSettings<UPCGUtilsSelectorConversionSettings>();
	check(Settings);
	if (!Settings->ValidateSettings(Context))
	{
		return true;
	}

	const FName OutputPin = Settings->GetOutputPinLabel();
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGUtilsSelectorPins::SelectorLabel);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGUtilsPointSelectorData* Selector = Cast<UPCGUtilsPointSelectorData>(Inputs[Index].Data);
		if (!Selector)
		{
			if (Inputs[Index].Data)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("NotASelector", "Selector input {0} is {1}; the Selector pin takes Selector data only (the output of a Selector | node)."),
					FText::AsNumber(Index), FText::FromString(Inputs[Index].Data->GetClass()->GetName())), Context);
			}
			continue;
		}
		if (UPCGUtilsFactoryData* Wrapped = Settings->WrapSelector(Context, Selector))
		{
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Inputs[Index]);
			Output.Data = Wrapped;
			Output.Pin = OutputPin;
		}
	}
	return true;
}

// ── To Voxel ────────────────────────────────────────────────────────────────

#if WITH_EDITOR
FText UPCGSelectorToVoxelSettings::GetDefaultNodeTitle() const
{
	return PCGSelectorConversionsPrivate::ToVoxelTitle();
}

FText UPCGSelectorToVoxelSettings::GetNodeTooltipText() const
{
	return LOCTEXT("ToVoxelTooltip",
		"Turns a Selector (the output of any Selector | node) into a Voxel Selector. Conversion says how each voxel "
		"cell is shown to the selector as a point. Inserted for you when a Selector wire is dropped on a Voxel Selector pin.");
}
#endif

FName UPCGSelectorToVoxelSettings::GetOutputPinLabel() const
{
	return PCGVoxelSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGSelectorToVoxelSettings::GetOutputTypeId() const
{
	return FPCGVoxelSelectorDataTypeInfo::AsId();
}

UPCGUtilsFactoryData* UPCGSelectorToVoxelSettings::WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const
{
	UPCGVoxelPointSelectorData* Wrapper = FPCGContext::NewObject_AnyThread<UPCGVoxelPointSelectorData>(InContext);
	Wrapper->PointSelector = Selector;
	Wrapper->Conversion = Conversion;
	Wrapper->bInvert = Selector->bInvert;
	return Wrapper;
}

// ── To DynMesh ──────────────────────────────────────────────────────────────

#if WITH_EDITOR
FText UPCGSelectorToDynMeshSettings::GetDefaultNodeTitle() const
{
	return PCGSelectorConversionsPrivate::ToDynMeshTitle();
}

FText UPCGSelectorToDynMeshSettings::GetNodeTooltipText() const
{
	return LOCTEXT("ToDynMeshTooltip",
		"Turns a Selector (the output of any Selector | node) into a DynMesh Selector. Conversion says how vertices, "
		"edges and triangles are shown to the selector as points, and how many of an element's points must be "
		"selected. Inserted for you when a Selector wire is dropped on a DynMesh Selector pin.");
}
#endif

FName UPCGSelectorToDynMeshSettings::GetOutputPinLabel() const
{
	return PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGSelectorToDynMeshSettings::GetOutputTypeId() const
{
	return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
}

bool UPCGSelectorToDynMeshSettings::ValidateSettings(FPCGContext* InContext) const
{
	return PCGSelectorConversionsPrivate::CheckMatchFraction(InContext, PCGSelectorConversionsPrivate::ToDynMeshTitle(), Conversion.Match, Conversion.MatchFraction);
}

UPCGUtilsFactoryData* UPCGSelectorToDynMeshSettings::WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const
{
	UPCGUtilsDynMeshPointSelectorData* Wrapper = FPCGContext::NewObject_AnyThread<UPCGUtilsDynMeshPointSelectorData>(InContext);
	Wrapper->PointSelector = Selector;
	Wrapper->Conversion = Conversion;
	Wrapper->bInvertSelection = Selector->bInvert;
	Wrapper->Priority = Priority;
	return Wrapper;
}

// ── To GC ───────────────────────────────────────────────────────────────────

#if WITH_EDITOR
FText UPCGSelectorToGCSettings::GetDefaultNodeTitle() const
{
	return PCGSelectorConversionsPrivate::ToGCTitle();
}

FText UPCGSelectorToGCSettings::GetNodeTooltipText() const
{
	return LOCTEXT("ToGCTooltip",
		"Turns a Selector (the output of any Selector | node) into a GC Selection of pieces (never clusters). "
		"Conversion says how each piece is shown to the selector as points, and how many of them must be selected. "
		"Inserted for you when a Selector wire is dropped on a GC Selection pin.");
}
#endif

FName UPCGSelectorToGCSettings::GetOutputPinLabel() const
{
	return PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGSelectorToGCSettings::GetOutputTypeId() const
{
	return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
}

bool UPCGSelectorToGCSettings::ValidateSettings(FPCGContext* InContext) const
{
	return PCGSelectorConversionsPrivate::CheckMatchFraction(InContext, PCGSelectorConversionsPrivate::ToGCTitle(), Conversion.Match, Conversion.MatchFraction);
}

UPCGUtilsFactoryData* UPCGSelectorToGCSettings::WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const
{
	UPCGUtilsGeometryCollectionPointSelectorData* Wrapper = FPCGContext::NewObject_AnyThread<UPCGUtilsGeometryCollectionPointSelectorData>(InContext);
	Wrapper->PointSelector = Selector;
	Wrapper->Conversion = Conversion;
	Wrapper->bInvertSelection = Selector->bInvert;
	return Wrapper;
}

// ── Registration ────────────────────────────────────────────────────────────

void PCGUtilsSelectorConversions::RegisterConversions()
{
	using namespace PCGSelectorConversionsPrivate;
	TArray<FPCGUtilsConversionHandle>& Handles = ConversionHandles();
	if (!Handles.IsEmpty())
	{
		return;
	}

	auto Register = [&Handles](const FPCGDataTypeBaseId& ToType, TSubclassOf<UPCGSettings> SettingsClass, const FText& Message)
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FPCGUtilsSelectorDataTypeInfo::AsId();
		Conversion.ToType = ToType;
		Conversion.SettingsClass = SettingsClass;
		Conversion.Message = Message;
		if (const FPCGUtilsConversionHandle Handle = PCGUtilsConversions::Register(MoveTemp(Conversion)); Handle != 0)
		{
			Handles.Add(Handle);
		}
	};
	Register(FPCGVoxelSelectorDataTypeInfo::AsId(), UPCGSelectorToVoxelSettings::StaticClass(),
		LOCTEXT("ToVoxelMessage", "Insert Selector | To Voxel"));
	Register(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToDynMeshSettings::StaticClass(),
		LOCTEXT("ToDynMeshMessage", "Insert Selector | To DynMesh"));
	Register(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToGCSettings::StaticClass(),
		LOCTEXT("ToGCMessage", "Insert Selector | To GC"));
}

void PCGUtilsSelectorConversions::UnregisterConversions()
{
	TArray<FPCGUtilsConversionHandle>& Handles = PCGSelectorConversionsPrivate::ConversionHandles();
	for (const FPCGUtilsConversionHandle Handle : Handles)
	{
		PCGUtilsConversions::Unregister(Handle);
	}
	Handles.Reset();
}

#undef LOCTEXT_NAMESPACE
