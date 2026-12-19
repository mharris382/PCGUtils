// Copyright Max Harris

#include "Compound/PCGGeometryCollectionCompoundSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PCGGeometryCollectionCompoundSelector"

namespace PCGGeometryCollectionCompoundSelectorPrivate
{
	const FText& PalettePrefix()
	{
		static const FText Prefix = LOCTEXT("Prefix", "GC | Select");
		return Prefix;
	}
}

bool UPCGGeometryCollectionCompoundSelectorData::Evaluate(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FPCGContext* InContext,
	FDataflowTransformSelection& OutSelection) const
{
	if (!PCGUtilsCompoundSelectors::ValidateInputs(InContext, Mode, ChildFactories.Num(),
		PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		PCGUtilsCompoundSelectors::MakePaletteLabel(PCGGeometryCollectionCompoundSelectorPrivate::PalettePrefix(), Mode)))
	{
		return false;
	}

	const int32 NumBones = InEvaluationContext.NumTransforms();
	TBitArray<> Combined;
	const bool bCombined = PCGUtilsCompoundSelectors::CombineSets(Mode, ChildFactories.Num(), NumBones,
		[this, &InEvaluationContext, InContext](int32 Index, TBitArray<>& OutMask)
		{
			// One operand through the shared union: it sizes the selection, checks it was made against this
			// collection state, and applies the operand's own Invert, exactly as on any Selection pin.
			FDataflowTransformSelection OperandSelection;
			const TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData> Operand[] = { ChildFactories[Index] };
			if (!PCGUtilsGeometryCollectionSelectionFactories::EvaluateAndUnion(Operand, InEvaluationContext, InContext, OperandSelection))
			{
				return false;
			}
			OutMask = OperandSelection.GetBitArray();
			return true;
		}, Combined);
	if (!bCombined)
	{
		return false;
	}
	OutSelection.Initialize(Combined);
	return true;
}

void UPCGGeometryCollectionCompoundSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}
	TArray<uint32> ChildCrcs;
	ChildCrcs.Reserve(ChildFactories.Num());
	for (const UPCGUtilsGeometryCollectionSelectionFactoryData* Child : ChildFactories)
	{
		ChildCrcs.Add(Child ? Child->GetOrComputeCrc(true).GetValue() : 0);
	}
	PCGUtilsCompoundSelectors::AddToCrc(Ar, Mode, ChildCrcs);
}

#if WITH_EDITOR
EPCGSettingsType UPCGGeometryCollectionCompoundSelectorSettings::GetType() const
{
	// Explicit: the GC base maps categories from the class's source folder, which is in PCGUtilsSelectors here.
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::GeometryCollectionSelection);
}

FText UPCGGeometryCollectionCompoundSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGUtilsCompoundSelectors::GetModeTitle(Mode);
}

FText UPCGGeometryCollectionCompoundSelectorSettings::GetNodeTooltipText() const
{
	return PCGUtilsCompoundSelectors::MakeTooltip(LOCTEXT("Family", "GC Selection"),
		LOCTEXT("Note", "Each input is evaluated as a whole set of bones; AND stops once no bone is left and OR once "
			"every bone is in. NOT is the complement over every bone, clusters included. Several GC Selections wired "
			"onto any other GC node's Selection pin already mean their union."));
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGGeometryCollectionCompoundSelectorSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, PCGUtilsCompoundSelectors::MakeModePresets(PCGGeometryCollectionCompoundSelectorPrivate::PalettePrefix()));
}

void UPCGGeometryCollectionCompoundSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (!PCGUtilsCompoundSelectors::ModeFromPresetIndex(PreconfiguredInfo.PreconfiguredIndex, Mode))
	{
		ensureMsgf(false, TEXT("Unknown GC compound selector preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

FName UPCGGeometryCollectionCompoundSelectorSettings::GetMainOutputPin() const
{
	return PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGGeometryCollectionCompoundSelectorSettings::GetFactoryTypeId() const
{
	return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGGeometryCollectionCompoundSelectorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsGeometryCollectionFactoryData* UPCGGeometryCollectionCompoundSelectorSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	const FName Pin = PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin;
	TArray<TObjectPtr<const UPCGUtilsGeometryCollectionSelectionFactoryData>> Children;
	PCGUtilsGeometryCollectionFactories::GetInputFactories<UPCGUtilsGeometryCollectionSelectionFactoryData>(
		InContext, Pin, Children, PCGUtilsGeometryCollectionSelectionFactories::GetSelectionFactoryTypes(), /*bRequired=*/false);
	if (!PCGUtilsCompoundSelectors::ValidateInputs(InContext, Mode, Children.Num(), Pin,
		PCGUtilsCompoundSelectors::MakePaletteLabel(PCGGeometryCollectionCompoundSelectorPrivate::PalettePrefix(), Mode)))
	{
		return nullptr;
	}

	UPCGGeometryCollectionCompoundSelectorData* Factory = InFactory
		? Cast<UPCGGeometryCollectionCompoundSelectorData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGGeometryCollectionCompoundSelectorData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}
	Factory->Priority = Priority;
	Factory->Mode = Mode;
	Factory->ChildFactories = MoveTemp(Children);
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
