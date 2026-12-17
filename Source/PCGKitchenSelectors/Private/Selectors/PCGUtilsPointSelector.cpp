// Copyright Max Harris

#include "Selectors/PCGUtilsPointSelector.h"

#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPointSelector"

PCG_DEFINE_TYPE_INFO(FPCGUtilsSelectorDataTypeInfo, UPCGUtilsPointSelectorData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGUtilsSelectorDataTypeInfo)

void UPCGUtilsPointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	bool bLocalInvert = bInvert;
	Ar << bLocalInvert;
}

bool PCGUtilsPointSelectors::SelectElements(const UPCGUtilsPointSelectorData* Selector, const FPCGUtilsElementPoints& Points,
	FPCGContext* Context, TBitArray<>& OutElementMask)
{
	return Selector && Selector->SelectElements(Points, Context, OutElementMask);
}

bool UPCGUtilsPointSelectorData::SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context,
	TBitArray<>& OutElementMask) const
{
	const UPCGUtilsPointSelectorData* Selector = this;
	const TSharedPtr<const FPCGUtilsPointSelectorOperation> Operation = Selector->CreateOperation(Context);
	if (!Operation)
	{
		return false;
	}

	TBitArray<> PointMask;
	if (!Operation->Select(Points, Context, PointMask))
	{
		return false;
	}
	if (PointMask.Num() != Points.NumPoints())
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("MaskSize", "Point selector {0} answered for {1} point(s); it was given {2}."),
			FText::FromString(Selector->GetClass()->GetName()), FText::AsNumber(PointMask.Num()), FText::AsNumber(Points.NumPoints())), Context);
		return false;
	}
	Points.Reduce(PointMask, OutElementMask);
	return true;
}

#undef LOCTEXT_NAMESPACE
