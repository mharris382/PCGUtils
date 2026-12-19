// Copyright Max Harris

#include "Compound/PCGVoxelCompoundSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsVoxel.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGVoxelCompoundSelector"

namespace PCGVoxelCompoundSelectorPrivate
{
	const FText& PalettePrefix()
	{
		static const FText Prefix = LOCTEXT("Prefix", "Voxel | Select");
		return Prefix;
	}

	/** Asks the operands about one cell, each with its own Invert, stopping at the operand that decides. */
	class FVoxelCompoundSelectorOperation final : public FPCGVoxelSelectorOperation
	{
	public:
		struct FOperand
		{
			TSharedPtr<FPCGVoxelSelectorOperation> Operation;
			bool bInvert = false;
		};

		FVoxelCompoundSelectorOperation(EPCGUtilsCompoundSelectorMode InMode, TArray<FOperand>&& InOperands)
			: Mode(InMode), Operands(MoveTemp(InOperands))
		{
		}

		virtual bool Test(const FIntVector& Cell) override
		{
			return PCGUtilsCompoundSelectors::CombinePerElement(Mode, Operands.Num(),
				[this, &Cell](int32 Index) { return Operands[Index].Operation->Test(Cell) != Operands[Index].bInvert; });
		}

	private:
		EPCGUtilsCompoundSelectorMode Mode;
		TArray<FOperand> Operands;
	};
}

TSharedPtr<FPCGVoxelSelectorOperation> UPCGVoxelCompoundSelectorData::CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const
{
	using namespace PCGVoxelCompoundSelectorPrivate;
	if (!PCGUtilsCompoundSelectors::ValidateInputs(Context, Mode, ChildSelectors.Num(), PCGUtilsCompoundSelectors::SelectorsInputPin,
		PCGUtilsCompoundSelectors::MakePaletteLabel(PalettePrefix(), Mode)))
	{
		return nullptr;
	}

	// Lowest Priority first, as every voxel Selector pin hands them over; the order never changes the answer.
	TArray<const UPCGVoxelSelectorData*> Ordered;
	for (const UPCGVoxelSelectorData* Child : ChildSelectors)
	{
		if (Child)
		{
			Ordered.Add(Child);
		}
	}
	Ordered.StableSort([](const UPCGVoxelSelectorData& A, const UPCGVoxelSelectorData& B) { return A.Priority < B.Priority; });

	TArray<FVoxelCompoundSelectorOperation::FOperand> Operands;
	Operands.Reserve(Ordered.Num());
	for (int32 Index = 0; Index < Ordered.Num(); ++Index)
	{
		TSharedPtr<FPCGVoxelSelectorOperation> Operation = Ordered[Index]->CreateOperation(Context, Grid);
		if (!Operation)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OperandFailed",
				"{0}: input {1} on its 'Selectors' pin ({2}) could not be evaluated against this voxel set."),
				PCGUtilsCompoundSelectors::MakePaletteLabel(PalettePrefix(), Mode), FText::AsNumber(Index),
				FText::FromString(Ordered[Index]->GetClass()->GetName())), Context);
			return nullptr;
		}
		Operands.Add({ MoveTemp(Operation), Ordered[Index]->bInvert });
	}
	return MakeShared<FVoxelCompoundSelectorOperation>(Mode, MoveTemp(Operands));
}

void UPCGVoxelCompoundSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	TArray<uint32> ChildCrcs;
	ChildCrcs.Reserve(ChildSelectors.Num());
	for (const UPCGVoxelSelectorData* Child : ChildSelectors)
	{
		ChildCrcs.Add(Child ? Child->GetOrComputeCrc(true).GetValue() : 0);
	}
	PCGUtilsCompoundSelectors::AddToCrc(Ar, Mode, ChildCrcs);
}

#if WITH_EDITOR
EPCGSettingsType UPCGVoxelCompoundSelectorSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
}

FLinearColor UPCGVoxelCompoundSelectorSettings::GetNodeTitleColor() const
{
	return PCGUtilsVoxelNodeColor::Title;
}

FText UPCGVoxelCompoundSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGUtilsCompoundSelectors::GetModeTitle(Mode);
}

FText UPCGVoxelCompoundSelectorSettings::GetNodeTooltipText() const
{
	return PCGUtilsCompoundSelectors::MakeTooltip(LOCTEXT("Family", "Voxel Selector"),
		LOCTEXT("Note", "Combines per cell, filled or empty; AND and OR stop asking about a cell as soon as its result "
			"is known. Several Voxel Selectors wired onto a voxel node's Selector pin already mean any of them."));
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGVoxelCompoundSelectorSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, PCGUtilsCompoundSelectors::MakeModePresets(PCGVoxelCompoundSelectorPrivate::PalettePrefix()));
}

void UPCGVoxelCompoundSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (!PCGUtilsCompoundSelectors::ModeFromPresetIndex(PreconfiguredInfo.PreconfiguredIndex, Mode))
	{
		ensureMsgf(false, TEXT("Unknown Voxel compound selector preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

FName UPCGVoxelCompoundSelectorSettings::GetMainOutputPin() const
{
	return PCGVoxelSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGVoxelCompoundSelectorSettings::GetFactoryTypeId() const
{
	return FPCGVoxelSelectorDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGVoxelCompoundSelectorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGUtilsCompoundSelectors::SelectorsInputPin, FPCGVoxelSelectorDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsFactoryData* UPCGVoxelCompoundSelectorSettings::CreateFactoryBase(FPCGContext* InContext) const
{
	check(InContext);
	const FName Pin = PCGUtilsCompoundSelectors::SelectorsInputPin;
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> Children;
	PCGUtilsFactories::GetInputFactories<UPCGVoxelSelectorData>(InContext, Pin, Children, PCGVoxelSelectors::GetSelectorTypes(),
		/*bRequired=*/false);
	if (!PCGUtilsCompoundSelectors::ValidateInputs(InContext, Mode, Children.Num(), Pin,
		PCGUtilsCompoundSelectors::MakePaletteLabel(PCGVoxelCompoundSelectorPrivate::PalettePrefix(), Mode)))
	{
		return nullptr;
	}

	UPCGVoxelCompoundSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGVoxelCompoundSelectorData>(InContext);
	Selector->Priority = Priority;
	Selector->bInvert = bInvert;
	Selector->Mode = Mode;
	Selector->ChildSelectors = MoveTemp(Children);
	return Selector;
}

#undef LOCTEXT_NAMESPACE
