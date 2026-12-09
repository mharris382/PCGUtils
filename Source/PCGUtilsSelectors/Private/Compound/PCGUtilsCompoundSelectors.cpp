// Copyright Max Harris

#include "Compound/PCGUtilsCompoundSelectors.h"

#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsCompoundSelectors"

namespace PCGUtilsCompoundSelectors
{
	FText GetModeTitle(EPCGUtilsCompoundSelectorMode Mode)
	{
		switch (Mode)
		{
		case EPCGUtilsCompoundSelectorMode::And: return LOCTEXT("And", "AND");
		case EPCGUtilsCompoundSelectorMode::Or: return LOCTEXT("Or", "OR");
		case EPCGUtilsCompoundSelectorMode::Not: return LOCTEXT("Not", "NOT");
		default: return LOCTEXT("Unknown", "Logic");
		}
	}

	FString GetModeName(EPCGUtilsCompoundSelectorMode Mode)
	{
		return GetModeTitle(Mode).ToString();
	}

	FText MakePaletteLabel(const FText& Prefix, EPCGUtilsCompoundSelectorMode Mode)
	{
		return FText::Format(LOCTEXT("PaletteLabel", "{0} | {1}"), Prefix, GetModeTitle(Mode));
	}

	FText MakeTooltip(const FText& FamilyName, const FText& EvaluationNote)
	{
		return FText::Format(LOCTEXT("Tooltip",
			"Combines {0}s. AND selects what every input selects, OR what at least one input selects, and NOT what its "
			"one input does not select. Each input's own Invert is applied before combining; this node's Invert is "
			"applied to the result. {1}"), FamilyName, EvaluationNote);
	}

#if WITH_EDITOR
	TArray<FPCGPreConfiguredSettingsInfo> MakeModePresets(const FText& Prefix, int32 FirstIndex)
	{
		return {
			FPCGPreConfiguredSettingsInfo(FirstIndex + 0, MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::And)),
			FPCGPreConfiguredSettingsInfo(FirstIndex + 1, MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::Or)),
			FPCGPreConfiguredSettingsInfo(FirstIndex + 2, MakePaletteLabel(Prefix, EPCGUtilsCompoundSelectorMode::Not)),
		};
	}
#endif

	bool ModeFromPresetIndex(int32 PreconfiguredIndex, EPCGUtilsCompoundSelectorMode& OutMode, int32 FirstIndex)
	{
		switch (PreconfiguredIndex - FirstIndex)
		{
		case 0: OutMode = EPCGUtilsCompoundSelectorMode::And; return true;
		case 1: OutMode = EPCGUtilsCompoundSelectorMode::Or; return true;
		case 2: OutMode = EPCGUtilsCompoundSelectorMode::Not; return true;
		default: return false;
		}
	}

	bool IsValidInputCount(EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs)
	{
		return Mode == EPCGUtilsCompoundSelectorMode::Not ? NumInputs == 1 : NumInputs >= 1;
	}

	bool ValidateInputCount(EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs, FName PinLabel, const FText& NodeTitle,
		FText& OutError)
	{
		if (Mode == EPCGUtilsCompoundSelectorMode::Not)
		{
			if (NumInputs != 1)
			{
				OutError = FText::Format(LOCTEXT("NotArity",
					"{0}: NOT takes exactly one selector on its '{1}' pin; {2} are connected. Use AND or OR to combine several, then NOT the result."),
					NodeTitle, FText::FromName(PinLabel), FText::AsNumber(NumInputs));
				return false;
			}
			return true;
		}
		if (NumInputs < 1)
		{
			OutError = FText::Format(LOCTEXT("NoInputs", "{0}: {1} needs at least one selector on its '{2}' pin; none is connected."),
				NodeTitle, GetModeTitle(Mode), FText::FromName(PinLabel));
			return false;
		}
		return true;
	}

	bool ValidateInputs(FPCGContext* Context, EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs, FName PinLabel,
		const FText& NodeTitle)
	{
		FText Error;
		if (ValidateInputCount(Mode, NumInputs, PinLabel, NodeTitle, Error))
		{
			return true;
		}
		PCGLog::LogErrorOnGraph(Error, Context);
		return false;
	}

	void AddToCrc(FArchiveCrc32& Ar, EPCGUtilsCompoundSelectorMode Mode, TConstArrayView<uint32> OperandCrcs)
	{
		uint8 ModeValue = static_cast<uint8>(Mode);
		Ar << ModeValue;
		int32 NumOperands = OperandCrcs.Num();
		Ar << NumOperands;
		for (uint32 OperandCrc : OperandCrcs)
		{
			Ar << OperandCrc;
		}
	}
}

#undef LOCTEXT_NAMESPACE
