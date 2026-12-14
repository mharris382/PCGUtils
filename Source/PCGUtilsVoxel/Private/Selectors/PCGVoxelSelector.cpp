// Copyright Max Harris

#include "Selectors/PCGVoxelSelector.h"

#include "Points/PCGUtilsElementPoints.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelGrid.h"

PCG_DEFINE_TYPE_INFO(FPCGVoxelSelectorDataTypeInfo, UPCGVoxelSelectorData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGVoxelSelectorDataTypeInfo)

void UPCGVoxelSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	bool bLocalInvert = bInvert;
	Ar << bLocalInvert;
}

const TSet<FPCGDataTypeBaseId>& PCGVoxelSelectors::GetSelectorTypes()
{
	static const TSet<FPCGDataTypeBaseId> Types = { FPCGVoxelSelectorDataTypeInfo::AsId() };
	return Types;
}

void PCGVoxelSelectors::CellsToPoints(const FPCGVoxelPointConversion& Conversion, const FPCGVoxelGrid& Grid,
	TConstArrayView<FIntVector> Cells, FPCGUtilsElementPoints& OutPoints)
{
	OutPoints.Kind = EPCGUtilsElementKind::VoxelCell;
	OutPoints.Reserve(OutPoints.NumElements() + Cells.Num(), OutPoints.NumPoints() + Cells.Num());
	const FQuat Rotation = Grid.GridToWorld.GetRotation();
	const FBox CellBox(-Grid.VoxelSize * 0.5, Grid.VoxelSize * 0.5);
	const bool bWithBounds = Conversion.CellPoints == EPCGVoxelCellPoints::CenterWithBounds;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		OutPoints.BeginElement(Index);
		const FVector Center = Grid.CellCenterWorld(Cells[Index]);
		if (bWithBounds)
		{
			OutPoints.AddPoint(FTransform(Rotation, Center), CellBox);
		}
		else
		{
			OutPoints.AddPoint(Center);
		}
	}
}

bool PCGVoxelSelectors::FSet::Prepare(FPCGContext* Context, TConstArrayView<TObjectPtr<const UPCGVoxelSelectorData>> Selectors,
	const FPCGVoxelGrid& Grid, const UPCGVoxelSelectorData** OutFailed)
{
	Operations.Reset();
	for (const UPCGVoxelSelectorData* Selector : Selectors)
	{
		if (!Selector)
		{
			continue;
		}
		TSharedPtr<FPCGVoxelSelectorOperation> Operation = Selector->CreateOperation(Context, Grid);
		if (!Operation)
		{
			if (OutFailed)
			{
				*OutFailed = Selector;
			}
			Operations.Reset();
			return false;
		}
		Operations.Add({ MoveTemp(Operation), Selector->bInvert });
	}
	return true;
}

bool PCGVoxelSelectors::SelectGridCells(FPCGContext* Context, TConstArrayView<TObjectPtr<const UPCGVoxelSelectorData>> Selectors,
	const FPCGVoxelGrid& Grid, const FText& NodeTitle, int32 InputIndex, TBitArray<>& OutSelected)
{
	OutSelected.Reset();
	if (Selectors.IsEmpty())
	{
		return true;
	}
	FSet Set;
	const UPCGVoxelSelectorData* Failed = nullptr;
	if (!Set.Prepare(Context, Selectors, Grid, &Failed))
	{
		const int32 FailedIndex = Selectors.IndexOfByPredicate([Failed](const TObjectPtr<const UPCGVoxelSelectorData>& Each) { return Each.Get() == Failed; });
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(NodeTitle, InputIndex, FText::Format(
			NSLOCTEXT("PCGVoxelSelector", "SelectorNotPrepared",
				"Selector input {0} (a {1}) could not be evaluated against this input's grid (see that selector's own error)."),
			FText::AsNumber(FailedIndex), FText::FromString(Failed ? Failed->GetClass()->GetName() : FString(TEXT("missing selector"))))), Context);
		return false;
	}
	OutSelected.Init(false, Grid.NumCells());
	for (int32 Index = 0; Index < Grid.NumCells(); ++Index)
	{
		OutSelected[Index] = Set.Test(Grid.Cells[Index]);
	}
	return true;
}

bool PCGVoxelSelectors::FSet::Test(const FIntVector& Cell) const
{
	if (Operations.IsEmpty())
	{
		return true;
	}
	for (const FEntry& Entry : Operations)
	{
		if (Entry.Operation->Test(Cell) != Entry.bInvert)
		{
			return true;
		}
	}
	return false;
}
