// Copyright Max Harris

#include "Voxel/PCGVoxelCompareSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGBasePointData.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "PCGContext.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsVoxel.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelGrid.h"

#define LOCTEXT_NAMESPACE "PCGVoxelCompareSelector"

namespace PCGVoxelCompareSelectorPrivate
{
	FText Title(EPCGVoxelCompareSelectorMode Mode)
	{
		return Mode == EPCGVoxelCompareSelectorMode::Bool
			? LOCTEXT("BoolTitle", "Voxel | Select | Bool Compare")
			: LOCTEXT("NumericTitle", "Voxel | Select | Numeric Compare");
	}

	/** One answer per point of the grid's source data, worked out once; a cell answers as its point does. */
	class FOperation final : public FPCGVoxelSelectorOperation
	{
	public:
		const FPCGVoxelGrid* Grid = nullptr;
		TBitArray<> PointSelected;
		bool bSelectEmptyCells = false;

		virtual bool Test(const FIntVector& Cell) override
		{
			const int32 Index = Grid->FindCellIndex(Cell);
			return Index == INDEX_NONE ? bSelectEmptyCells : PointSelected[Grid->CellPoint[Index]];
		}
	};
}

TSharedPtr<FPCGVoxelSelectorOperation> UPCGVoxelCompareSelectorData::CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const
{
	using namespace PCGVoxelCompareSelectorPrivate;
	const FText NodeTitle = Title(Mode);

	const UPCGBasePointData* Points = Grid.SourcePoints;
	if (!Points)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoSourcePoints",
			"{0}: the voxel set it is used on was not read from point data, so there are no attributes to compare."), NodeTitle), Context);
		return nullptr;
	}

	const FPCGAttributePropertyInputSelector Selector = Attribute.CopyAndFixLast(Points);
	const FText AttributeText = Selector.GetDisplayText();
	const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Points, Selector);
	const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Points, Selector);
	if (!Accessor || !Keys)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingAttribute",
			"{0}: Attribute '{1}' does not exist on the voxel set this selector is used on."), NodeTitle, AttributeText), Context);
		return nullptr;
	}

	const int32 NumPoints = Grid.NumPoints();
	const int32 NumKeys = Keys->GetNum();
	if (NumKeys != NumPoints && NumKeys != 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WrongValueCount",
			"{0}: Attribute '{1}' has {2} values; expected one per point ({3}) or a single value."),
			NodeTitle, AttributeText, FText::AsNumber(NumKeys), FText::AsNumber(NumPoints)), Context);
		return nullptr;
	}

	// Numbers first; a Boolean attribute that does not convert to a number is read as Boolean.
	TArray<double> Values;
	Values.SetNumUninitialized(NumKeys);
	if (NumKeys > 0 && !Accessor->GetRange<double>(Values, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
	{
		TArray<bool> Flags;
		Flags.SetNumUninitialized(NumKeys);
		if (!Accessor->GetRange<bool>(Flags, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotComparable",
				"{0}: Attribute '{1}' is neither a number nor a Boolean, so it cannot be compared."), NodeTitle, AttributeText), Context);
			return nullptr;
		}
		for (int32 Index = 0; Index < NumKeys; ++Index)
		{
			Values[Index] = Flags[Index] ? 1.0 : 0.0;
		}
	}

	TSharedPtr<FOperation> Operation = MakeShared<FOperation>();
	Operation->Grid = &Grid;
	Operation->bSelectEmptyCells = bSelectEmptyCells;
	Operation->PointSelected.Init(false, NumPoints);
	for (int32 Point = 0; Point < NumPoints; ++Point)
	{
		const double PointValue = Values[NumKeys == 1 ? 0 : Point];
		Operation->PointSelected[Point] = Mode == EPCGVoxelCompareSelectorMode::Bool
			? (PointValue != 0.0) == bExpected
			: PCGUtilsComparison::Compare(PointValue, Value, Tolerance, Comparison);
	}
	return Operation;
}

void UPCGVoxelCompareSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 ModeValue = static_cast<uint8>(Mode);
		uint8 ComparisonValue = static_cast<uint8>(Comparison);
		FString AttributeString = Attribute.ToString();
		double LocalValue = Value;
		double LocalTolerance = Tolerance;
		bool bLocalExpected = bExpected;
		bool bLocalEmpty = bSelectEmptyCells;
		Ar << ModeValue << ComparisonValue << AttributeString << LocalValue << LocalTolerance << bLocalExpected << bLocalEmpty;
	}
}

UPCGVoxelCompareSelectorSettings::UPCGVoxelCompareSelectorSettings()
{
	Attribute.SetAttributeName(TEXT("OpenSideCount"));
}

#if WITH_EDITOR
EPCGSettingsType UPCGVoxelCompareSelectorSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
}

FLinearColor UPCGVoxelCompareSelectorSettings::GetNodeTitleColor() const
{
	return PCGUtilsVoxelNodeColor::Title;
}

FText UPCGVoxelCompareSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGVoxelCompareSelectorPrivate::Title(Mode);
}

FText UPCGVoxelCompareSelectorSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects the cells of a voxel set by a point attribute: a number compared with Value (Numeric Compare), or true / "
		"false (Bool Compare). The attribute is read from the voxel set of the node this selector is wired into, when that "
		"node runs, so the attributes Voxel | Properties writes (OpenSideCount, IsSurrounded, Depth, ...) filter cells "
		"directly. Every cell of a chunk has its point's value. An empty cell has no value and is not selected unless "
		"Select Empty Cells is on. It is an error when the voxel set does not have the attribute.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGVoxelCompareSelectorSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		FPCGPreConfiguredSettingsInfo(0, PCGVoxelCompareSelectorPrivate::Title(EPCGVoxelCompareSelectorMode::Numeric)),
		FPCGPreConfiguredSettingsInfo(1, PCGVoxelCompareSelectorPrivate::Title(EPCGVoxelCompareSelectorMode::Bool)),
	});
}

void UPCGVoxelCompareSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (PreconfiguredInfo.PreconfiguredIndex == 1)
	{
		Mode = EPCGVoxelCompareSelectorMode::Bool;
		Attribute.SetAttributeName(TEXT("IsSurrounded"));
	}
	else
	{
		Mode = EPCGVoxelCompareSelectorMode::Numeric;
	}
}
#endif

FString UPCGVoxelCompareSelectorSettings::GetAdditionalTitleInformation() const
{
	const FString Name = Attribute.GetDisplayText().ToString();
	if (Mode == EPCGVoxelCompareSelectorMode::Bool)
	{
		return bExpected ? Name : FString::Printf(TEXT("!%s"), *Name);
	}
	return FString::Printf(TEXT("%s %s %s"), *Name, PCGUtilsComparison::GetOperator(Comparison), *FString::SanitizeFloat(Value));
}

FName UPCGVoxelCompareSelectorSettings::GetMainOutputPin() const
{
	return PCGVoxelSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGVoxelCompareSelectorSettings::GetFactoryTypeId() const
{
	return FPCGVoxelSelectorDataTypeInfo::AsId();
}

UPCGUtilsFactoryData* UPCGVoxelCompareSelectorSettings::CreateFactoryBase(FPCGContext* InContext) const
{
	check(InContext);
	const FText NodeTitle = PCGVoxelCompareSelectorPrivate::Title(Mode);
	if (Mode == EPCGVoxelCompareSelectorMode::Numeric && !FMath::IsFinite(Value))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ValueNotFinite", "{0}: Value is not a finite number."), NodeTitle), InContext);
		return nullptr;
	}
	if (Mode == EPCGVoxelCompareSelectorMode::Numeric && Tolerance < 0.0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NegativeTolerance", "{0}: Tolerance is {1}; expected 0 or more."),
			NodeTitle, FText::AsNumber(Tolerance)), InContext);
		return nullptr;
	}

	UPCGVoxelCompareSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGVoxelCompareSelectorData>(InContext);
	Selector->Priority = Priority;
	Selector->bInvert = bInvert;
	Selector->Mode = Mode;
	Selector->Attribute = Attribute;
	Selector->Comparison = Comparison;
	Selector->Value = Value;
	Selector->Tolerance = Tolerance;
	Selector->bExpected = bExpected;
	Selector->bSelectEmptyCells = bSelectEmptyCells;
	return Selector;
}

#undef LOCTEXT_NAMESPACE
