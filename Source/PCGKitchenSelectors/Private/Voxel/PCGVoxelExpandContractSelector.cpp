// Copyright Max Harris

#include "Voxel/PCGVoxelExpandContractSelector.h"
#include "PCGUtilsSettingsBase.h"

#include "Adjacency/PCGUtilsAdjacency.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsVoxel.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelAdjacency.h"

#define LOCTEXT_NAMESPACE "PCGVoxelExpandContractSelector"

namespace PCGVoxelExpandContractSelectorPrivate
{
	FText Title(bool bContract)
	{
		return bContract
			? LOCTEXT("ContractTitle", "Voxel | Select | Contract")
			: LOCTEXT("ExpandTitle", "Voxel | Select | Expand");
	}

	/** The grown or shrunk selection of the grid's filled cells, worked out once; empty cells go to the seed selectors. */
	class FOperation final : public FPCGVoxelSelectorOperation
	{
	public:
		const FPCGVoxelGrid* Grid = nullptr;
		PCGVoxelSelectors::FSet Seeds;
		TBitArray<> Selected;

		virtual bool Test(const FIntVector& Cell) override
		{
			const int32 Index = Grid->FindCellIndex(Cell);
			return Index != INDEX_NONE ? Selected[Index] : Seeds.Test(Cell);
		}
	};
}

TSharedPtr<FPCGVoxelSelectorOperation> UPCGVoxelExpandContractSelectorData::CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const
{
	using namespace PCGVoxelExpandContractSelectorPrivate;
	const FText NodeTitle = Title(bContract);
	if (SeedSelectors.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoSeeds", "{0}: nothing is connected to its '{1}' pin; expected at least one Voxel Selector."),
			NodeTitle, FText::FromName(PCGVoxelExpandContractSelectorPins::SeedSelectorsLabel)), Context);
		return nullptr;
	}

	TSharedPtr<FOperation> Operation = MakeShared<FOperation>();
	Operation->Grid = &Grid;
	const UPCGVoxelSelectorData* Failed = nullptr;
	if (!Operation->Seeds.Prepare(Context, SeedSelectors, Grid, &Failed))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("SeedFailed",
			"{0}: input {1} on its '{2}' pin ({3}) could not be evaluated against this voxel set."),
			NodeTitle, FText::AsNumber(SeedSelectors.IndexOfByKey(Failed)),
			FText::FromName(PCGVoxelExpandContractSelectorPins::SeedSelectorsLabel),
			FText::FromString(Failed ? Failed->GetClass()->GetName() : FString(TEXT("null")))), Context);
		return nullptr;
	}

	const int32 NumCells = Grid.NumCells();
	Operation->Selected.Init(false, NumCells);
	for (int32 Cell = 0; Cell < NumCells; ++Cell)
	{
		if (Operation->Seeds.Test(Grid.Cells[Cell]))
		{
			Operation->Selected[Cell] = true;
		}
	}

	if (Iterations > 0 && NumCells > 0)
	{
		FPCGUtilsAdjacency Adjacency;
		PCGVoxel::BuildCellAdjacency(Grid, Connectivity, Adjacency);
		PCGUtilsAdjacencyOps::FStepFilter StepFilter;
		if (bRandom)
		{
			StepFilter = [this](int32 Step, TArray<int32>& InOutChanged)
			{
				PCGUtilsRandomSubset::Pick(Random, Step, InOutChanged);
			};
		}
		if (bContract)
		{
			PCGUtilsAdjacencyOps::Contract(Adjacency, Operation->Selected, Iterations, bContractFromSurface, StepFilter);
		}
		else
		{
			PCGUtilsAdjacencyOps::Expand(Adjacency, Operation->Selected, Iterations, StepFilter);
		}
	}
	return Operation;
}

void UPCGVoxelExpandContractSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		int32 IterationCount = Iterations;
		bool bIsContract = bContract;
		uint8 ConnectivityValue = static_cast<uint8>(Connectivity);
		bool bFromSurface = bContractFromSurface;
		bool bLocalRandom = bRandom;
		Ar << IterationCount;
		Ar << bIsContract;
		Ar << ConnectivityValue;
		Ar << bFromSurface;
		Ar << bLocalRandom;
		if (bRandom)
		{
			PCGUtilsRandomSubset::AddToCrc(Ar, Random);
		}
		for (const UPCGVoxelSelectorData* Seed : SeedSelectors)
		{
			uint32 SeedCrc = Seed ? Seed->GetOrComputeCrc(true).GetValue() : 0;
			Ar << SeedCrc;
		}
	}
}

#if WITH_EDITOR
EPCGSettingsType UPCGVoxelExpandContractSelectorSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
}

FLinearColor UPCGVoxelExpandContractSelectorSettings::GetNodeTitleColor() const
{
	return PCGUtilsVoxelNodeColor::Title;
}

FText UPCGVoxelExpandContractSelectorSettings::GetUndecoratedNodeTitle() const
{
	return PCGVoxelExpandContractSelectorPrivate::Title(bContract);
}

FText UPCGVoxelExpandContractSelectorSettings::GetNodeTooltipText() const
{
	return bContract
		? LOCTEXT("ContractTooltip", "Shrinks what the Voxel Selectors on its pin select: each iteration removes the selected cells "
			"that have an unselected filled neighbour (and, with Contract From Surface, an empty one). Connectivity says which "
			"cells are neighbours; Random removes only a random share each step. Empty cells are answered as the seed selectors answer them.")
		: LOCTEXT("ExpandTooltip", "Grows what the Voxel Selectors on its pin select: each iteration adds the filled cells next to a "
			"selected cell, so growth never crosses a gap. Connectivity says which cells are neighbours; Random adds only a random "
			"share each step. Empty cells are answered as the seed selectors answer them.");
}

EPCGChangeType UPCGVoxelExpandContractSelectorSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGVoxelExpandContractSelectorSettings, bContract))
	{
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGVoxelExpandContractSelectorSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		FPCGPreConfiguredSettingsInfo(0, PCGVoxelExpandContractSelectorPrivate::Title(false)),
		FPCGPreConfiguredSettingsInfo(1, PCGVoxelExpandContractSelectorPrivate::Title(true)),
	});
}

void UPCGVoxelExpandContractSelectorSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	if (PreconfiguredInfo.PreconfiguredIndex == 0 || PreconfiguredInfo.PreconfiguredIndex == 1)
	{
		bContract = PreconfiguredInfo.PreconfiguredIndex == 1;
	}
	else
	{
		ensureMsgf(false, TEXT("Unknown Voxel Expand/Contract selector preconfiguration index: %d"), PreconfiguredInfo.PreconfiguredIndex);
	}
}
#endif

FName UPCGVoxelExpandContractSelectorSettings::GetMainOutputPin() const
{
	return PCGVoxelSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGVoxelExpandContractSelectorSettings::GetFactoryTypeId() const
{
	return FPCGVoxelSelectorDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGVoxelExpandContractSelectorSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGVoxelExpandContractSelectorPins::SeedSelectorsLabel, FPCGVoxelSelectorDataTypeInfo::AsId(), true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsFactoryData* UPCGVoxelExpandContractSelectorSettings::CreateFactoryBase(FPCGContext* InContext) const
{
	check(InContext);
	const FString NodeTitle = PCGVoxelExpandContractSelectorPrivate::Title(bContract).ToString();
	if (Iterations < 0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NegativeIterations", "{0}: Iterations is {1}; expected 0 or more."),
			FText::FromString(NodeTitle), FText::AsNumber(Iterations)), InContext);
		return nullptr;
	}
	if (bRandom && !PCGUtilsRandomSubset::Validate(InContext, NodeTitle, Random))
	{
		return nullptr;
	}

	TArray<TObjectPtr<const UPCGVoxelSelectorData>> Seeds;
	PCGUtilsFactories::GetInputFactories<UPCGVoxelSelectorData>(InContext, PCGVoxelExpandContractSelectorPins::SeedSelectorsLabel, Seeds,
		PCGVoxelSelectors::GetSelectorTypes(), /*bRequired=*/false);
	if (Seeds.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoSeedsOnNode", "{0}: nothing is connected to its '{1}' pin; expected at least one Voxel Selector."),
			FText::FromString(NodeTitle), FText::FromName(PCGVoxelExpandContractSelectorPins::SeedSelectorsLabel)), InContext);
		return nullptr;
	}

	UPCGVoxelExpandContractSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGVoxelExpandContractSelectorData>(InContext);
	Selector->Priority = Priority;
	Selector->bInvert = bInvert;
	Selector->SeedSelectors = MoveTemp(Seeds);
	Selector->Iterations = Iterations;
	Selector->bContract = bContract;
	Selector->Connectivity = Connectivity;
	Selector->bContractFromSurface = bContractFromSurface;
	Selector->bRandom = bRandom;
	Selector->Random = Random;
	return Selector;
}

#undef LOCTEXT_NAMESPACE
