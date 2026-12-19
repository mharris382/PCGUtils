// Copyright Max Harris

#include "Compound/PCGUtilsCompoundPointSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PCGUtilsCompoundPointSelector"

namespace PCGUtilsCompoundPointSelectorPrivate
{
	const FText& PalettePrefix()
	{
		static const FText Prefix = LOCTEXT("Prefix", "Selector");
		return Prefix;
	}

	FText NodeLabel(EPCGUtilsCompoundSelectorMode Mode)
	{
		return PCGUtilsCompoundSelectors::MakePaletteLabel(PalettePrefix(), Mode);
	}

	/** Per point, for a caller that asks about bare points: each input's points with its Invert, then combined. */
	class FCompoundPointSelectorOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		struct FOperand
		{
			TSharedPtr<const FPCGUtilsPointSelectorOperation> Operation;
			bool bInvert = false;
		};

		FCompoundPointSelectorOperation(EPCGUtilsCompoundSelectorMode InMode, TArray<FOperand>&& InOperands)
			: Mode(InMode), Operands(MoveTemp(InOperands))
		{
		}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			return PCGUtilsCompoundSelectors::CombineSets(Mode, Operands.Num(), Points.NumPoints(),
				[this, &Points, Context](int32 Index, TBitArray<>& OperandMask)
				{
					if (!Operands[Index].Operation->Select(Points, Context, OperandMask))
					{
						return false;
					}
					if (Operands[Index].bInvert)
					{
						OperandMask.BitwiseNOT();
					}
					return true;
				}, OutMask);
		}

	private:
		EPCGUtilsCompoundSelectorMode Mode;
		TArray<FOperand> Operands;
	};
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsCompoundPointSelectorData::CreateOperation(FPCGContext* Context) const
{
	using namespace PCGUtilsCompoundPointSelectorPrivate;
	if (!PCGUtilsCompoundSelectors::ValidateInputs(Context, Mode, ChildSelectors.Num(), PCGUtilsCompoundSelectors::SelectorsInputPin, NodeLabel(Mode)))
	{
		return nullptr;
	}
	TArray<FCompoundPointSelectorOperation::FOperand> Operands;
	for (const UPCGUtilsPointSelectorData* Child : ChildSelectors)
	{
		TSharedPtr<const FPCGUtilsPointSelectorOperation> Operation = Child ? Child->CreateOperation(Context) : nullptr;
		if (!Operation)
		{
			return nullptr;
		}
		Operands.Add({ MoveTemp(Operation), Child->bInvert });
	}
	return MakeShared<FCompoundPointSelectorOperation>(Mode, MoveTemp(Operands));
}

bool UPCGUtilsCompoundPointSelectorData::SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context,
	TBitArray<>& OutElementMask) const
{
	using namespace PCGUtilsCompoundPointSelectorPrivate;
	if (!PCGUtilsCompoundSelectors::ValidateInputs(Context, Mode, ChildSelectors.Num(), PCGUtilsCompoundSelectors::SelectorsInputPin, NodeLabel(Mode)))
	{
		return false;
	}
	const int32 NumElements = Points.NumElements();
	return PCGUtilsCompoundSelectors::CombineSets(Mode, ChildSelectors.Num(), NumElements,
		[this, &Points, Context, NumElements](int32 Index, TBitArray<>& OperandMask)
		{
			const UPCGUtilsPointSelectorData* Child = ChildSelectors[Index];
			if (!Child)
			{
				return false;
			}
			// A constant input answers every element directly, as the wrappers do, so an element with no points
			// (a GC piece without valid bounds) is still selected by All.
			if (const TOptional<bool> Constant = Child->GetConstantAnswer())
			{
				OperandMask.Init(*Constant, NumElements);
			}
			else if (!Child->SelectElements(Points, Context, OperandMask))
			{
				return false;
			}
			if (Child->bInvert)
			{
				OperandMask.BitwiseNOT();
			}
			return true;
		}, OutElementMask);
}

TOptional<bool> UPCGUtilsCompoundPointSelectorData::GetConstantAnswer() const
{
	if (!PCGUtilsCompoundSelectors::IsValidInputCount(Mode, ChildSelectors.Num()))
	{
		return {};
	}
	TArray<bool> Answers;
	for (const UPCGUtilsPointSelectorData* Child : ChildSelectors)
	{
		const TOptional<bool> Constant = Child ? Child->GetConstantAnswer() : TOptional<bool>();
		if (!Constant)
		{
			return {};
		}
		Answers.Add(*Constant != Child->bInvert);
	}
	return PCGUtilsCompoundSelectors::CombinePerElement(Mode, Answers.Num(), [&Answers](int32 Index) { return Answers[Index]; });
}

void UPCGUtilsCompoundPointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	TArray<uint32> ChildCrcs;
	ChildCrcs.Reserve(ChildSelectors.Num());
	for (const UPCGUtilsPointSelectorData* Child : ChildSelectors)
	{
		ChildCrcs.Add(Child ? Child->GetOrComputeCrc(true).GetValue() : 0);
	}
	PCGUtilsCompoundSelectors::AddToCrc(Ar, Mode, ChildCrcs);
}

#if WITH_EDITOR
FText UPCGUtilsCompoundPointSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGUtilsCompoundSelectors::GetModeTitle(Mode);
}

FText UPCGUtilsCompoundPointSelectorSettings::GetNodeTooltipText() const
{
	return PCGUtilsCompoundSelectors::MakeTooltip(LOCTEXT("Family", "Selector"),
		LOCTEXT("Note", "The result is a Selector: wire it onto a Voxel, DynMesh or GC pin and the matching Selector | To "
			"node is inserted. It combines per element of that domain, each input reduced with the To node's match "
			"rule first, so it answers as the domain's own AND / OR / NOT over the same inputs would."));
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGUtilsCompoundPointSelectorSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, PCGUtilsCompoundSelectors::MakeModePresets(PCGUtilsCompoundPointSelectorPrivate::PalettePrefix()));
}

void UPCGUtilsCompoundPointSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (!PCGUtilsCompoundSelectors::ModeFromPresetIndex(PreconfiguredInfo.PreconfiguredIndex, Mode))
	{
		ensureMsgf(false, TEXT("Unknown Selector compound preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

TArray<FPCGPinProperties> UPCGUtilsCompoundPointSelectorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGUtilsCompoundSelectors::SelectorsInputPin, FPCGUtilsSelectorDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsPointSelectorData* UPCGUtilsCompoundPointSelectorSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	const FName Pin = PCGUtilsCompoundSelectors::SelectorsInputPin;
	static const TSet<FPCGDataTypeBaseId> SelectorTypes = { FPCGUtilsSelectorDataTypeInfo::AsId() };
	TArray<TObjectPtr<const UPCGUtilsPointSelectorData>> Children;
	PCGUtilsFactories::GetInputFactories<UPCGUtilsPointSelectorData>(InContext, Pin, Children, SelectorTypes, /*bRequired=*/false);
	if (!PCGUtilsCompoundSelectors::ValidateInputs(InContext, Mode, Children.Num(), Pin, PCGUtilsCompoundPointSelectorPrivate::NodeLabel(Mode)))
	{
		return nullptr;
	}
	UPCGUtilsCompoundPointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsCompoundPointSelectorData>(InContext);
	Selector->Mode = Mode;
	Selector->ChildSelectors = MoveTemp(Children);
	return Selector;
}

#undef LOCTEXT_NAMESPACE
