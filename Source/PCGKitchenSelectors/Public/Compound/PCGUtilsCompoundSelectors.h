// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "PCGSettings.h"

#include "PCGUtilsCompoundSelectors.generated.h"

class FArchiveCrc32;
struct FPCGContext;

/*
 * The compound selectors: AND, OR and NOT, one thin typed node per selector family over the shared rules below.
 *
 *   Family                 Node title              Inputs, output                  Class
 *   DynMesh Selector       Select | AND / OR / NOT    DynMesh Selectors -> one      UPCGDynMeshCompoundSelectorSettings
 *   GC Selection           GC | Select | AND ...      GC Selections -> one          UPCGGeometryCollectionCompoundSelectorSettings
 *   Voxel Selector         Voxel | Select | AND ...   Voxel Selectors -> one        UPCGVoxelCompoundSelectorSettings
 *   Selector (spatial)     Selector | AND ...         Selectors -> one              UPCGUtilsCompoundPointSelectorSettings
 *
 * The rules are the DynMesh ones, for every family (Docs/PCGUtilsSelectors.md, "Compound selectors"):
 *  - AND and OR take any number of selectors on one multi-input pin; NOT takes exactly one, anything else is an
 *    error naming the count.
 *  - Each operand is evaluated with its own Invert first, then combined.
 *  - Evaluation stops as soon as the answer is known: per element where the family tests one element at a time
 *    (DynMesh, Voxel), per set where it evaluates whole sets (GC, Selector): AND stops once nothing is left, OR
 *    once everything is in.
 *  - The node's own Invert is applied to the result by whoever consumes it, as for any selector of that family.
 *  - Priority never changes the answer of a compound, so it is not part of its cache identity.
 *
 * Pins are typed to the family. A selector of another family does not fit and is refused when it is wired. The
 * one exception is the plugin's conversion registry: a spatial Selector dropped on a DynMesh, GC or Voxel compound
 * pin gets the matching Selector | To node inserted, exactly as on any other selector pin of that family.
 */
UENUM()
enum class EPCGUtilsCompoundSelectorMode : uint8
{
	/** Selected when every input selects it. */
	And UMETA(DisplayName="AND"),
	/** Selected when at least one input selects it. */
	Or UMETA(DisplayName="OR"),
	/** Selected when the one input does not select it. */
	Not UMETA(DisplayName="NOT")
};

namespace PCGUtilsCompoundSelectors
{
	/** The input of the DynMesh, Voxel and Selector compounds (GC keeps its own pin label, Selection). */
	inline const FName SelectorsInputPin = TEXT("Selectors");

	/** "AND", "OR", "NOT": the compact node title and the palette name. */
	PCGKITCHENSELECTORS_API FText GetModeTitle(EPCGUtilsCompoundSelectorMode Mode);

	/** "AND", "OR", "NOT" as a plain string, for descriptions of a selector tree. */
	PCGKITCHENSELECTORS_API FString GetModeName(EPCGUtilsCompoundSelectorMode Mode);

	/** "<Prefix> | AND": the palette entry. Prefix is the family's selector prefix ("Select", "GC | Select"...). */
	PCGKITCHENSELECTORS_API FText MakePaletteLabel(const FText& Prefix, EPCGUtilsCompoundSelectorMode Mode);

	/** The tooltip every compound shares, with the family's name and its own pin rule. */
	PCGKITCHENSELECTORS_API FText MakeTooltip(const FText& FamilyName, const FText& EvaluationNote);

#if WITH_EDITOR
	/** One palette entry per mode, AND, OR, NOT, with preconfigured indices FirstIndex, +1, +2. */
	PCGKITCHENSELECTORS_API TArray<FPCGPreConfiguredSettingsInfo> MakeModePresets(const FText& Prefix, int32 FirstIndex = 0);
#endif

	/** The mode of a preset made by MakeModePresets. False for an index it did not make. */
	PCGKITCHENSELECTORS_API bool ModeFromPresetIndex(int32 PreconfiguredIndex, EPCGUtilsCompoundSelectorMode& OutMode, int32 FirstIndex = 0);

	/** Whether Mode can combine NumInputs selectors: at least one for AND and OR, exactly one for NOT. */
	PCGKITCHENSELECTORS_API bool IsValidInputCount(EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs);

	/**
	 * Checks the input count, one condition at a time, and describes the one that failed:
	 *  "<NodeTitle>: NOT takes exactly one selector on its '<Pin>' pin; 3 are connected. ..."
	 *  "<NodeTitle>: AND needs at least one selector on its '<Pin>' pin; none is connected."
	 */
	PCGKITCHENSELECTORS_API bool ValidateInputCount(EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs, FName PinLabel,
		const FText& NodeTitle, FText& OutError);

	/** ValidateInputCount, logging the error on the graph. */
	PCGKITCHENSELECTORS_API bool ValidateInputs(FPCGContext* Context, EPCGUtilsCompoundSelectorMode Mode, int32 NumInputs,
		FName PinLabel, const FText& NodeTitle);

	/** Folds a compound's identity into its Crc: the mode and each operand's full Crc, in order. Never Priority. */
	PCGKITCHENSELECTORS_API void AddToCrc(FArchiveCrc32& Ar, EPCGUtilsCompoundSelectorMode Mode, TConstArrayView<uint32> OperandCrcs);

	/**
	 * Per-element combine. TestOperand(i) answers for operand i (its Invert already applied). Stops at the first
	 * operand that decides the answer. NOT reads operand 0 only; its count is checked when the node runs.
	 */
	template<typename TTestOperand>
	bool CombinePerElement(EPCGUtilsCompoundSelectorMode Mode, int32 NumOperands, TTestOperand&& TestOperand)
	{
		switch (Mode)
		{
		case EPCGUtilsCompoundSelectorMode::And:
			for (int32 Index = 0; Index < NumOperands; ++Index)
			{
				if (!TestOperand(Index)) { return false; }
			}
			return NumOperands > 0;
		case EPCGUtilsCompoundSelectorMode::Or:
			for (int32 Index = 0; Index < NumOperands; ++Index)
			{
				if (TestOperand(Index)) { return true; }
			}
			return false;
		case EPCGUtilsCompoundSelectorMode::Not:
			return NumOperands == 1 && !TestOperand(0);
		default:
			return false;
		}
	}

	/**
	 * Whole-set combine, for families that evaluate every element at once. EvaluateOperand(i, OutMask) fills one bit
	 * per element for operand i (its Invert already applied) and returns false (already logged) when it cannot.
	 * OutMask gets NumElements bits. Operands after the answer is settled (AND: nothing left; OR: everything in) are
	 * not evaluated. False when an operand failed or answered for a different number of elements.
	 */
	template<typename TEvaluateOperand>
	bool CombineSets(EPCGUtilsCompoundSelectorMode Mode, int32 NumOperands, int32 NumElements,
		TEvaluateOperand&& EvaluateOperand, TBitArray<>& OutMask)
	{
		if (Mode == EPCGUtilsCompoundSelectorMode::Not)
		{
			if (NumOperands != 1 || !EvaluateOperand(0, OutMask) || OutMask.Num() != NumElements)
			{
				return false;
			}
			OutMask.BitwiseNOT();
			return true;
		}

		const bool bAnd = Mode == EPCGUtilsCompoundSelectorMode::And;
		OutMask.Init(bAnd && NumOperands > 0, NumElements);
		for (int32 Index = 0; Index < NumOperands; ++Index)
		{
			if (bAnd ? OutMask.Find(true) == INDEX_NONE : OutMask.Find(false) == INDEX_NONE)
			{
				break;
			}
			TBitArray<> OperandMask;
			if (!EvaluateOperand(Index, OperandMask) || OperandMask.Num() != NumElements)
			{
				return false;
			}
			if (bAnd)
			{
				OutMask.CombineWithBitwiseAND(OperandMask, EBitwiseOperatorFlags::MaintainSize);
			}
			else
			{
				OutMask.CombineWithBitwiseOR(OperandMask, EBitwiseOperatorFlags::MaintainSize);
			}
		}
		return true;
	}
}
