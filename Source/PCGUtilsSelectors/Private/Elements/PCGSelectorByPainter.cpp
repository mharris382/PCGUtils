// Copyright Max Harris

#include "Elements/PCGSelectorByPainter.h"

#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selectors/PCGUtilsPainterPointSelector.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectorByPainter"

#if WITH_EDITOR
FText UPCGSelectorByPainterSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Selector | By Painter");
}

FText UPCGSelectorByPainterSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Turns a Painter into a Selector. The Painter is evaluated at every point the selector is shown, as Point | Paint "
		"evaluates it (the point's position, its up axis as the normal), and a point is selected when its value passes "
		"Comparison against Threshold. A color Painter is read through Color Channel. Wire it onto a Voxel, DynMesh or GC "
		"selector pin and the matching Selector | To node is inserted, or set Domain. Painters that need mesh triangles "
		"or DynMesh vertex IDs (By Vertex ID, Random Value By Mesh Island, Selection Switch) cannot be evaluated on points.");
}
#endif

TArray<FPCGPinProperties> UPCGSelectorByPainterSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Painter = Pins.Emplace_GetRef(PCGSelectorByPainterPins::PainterLabel,
		FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	Painter.SetRequiredPin();
#if WITH_EDITOR
	Painter.Tooltip = LOCTEXT("PainterTooltip", "The one Painter evaluated at every point the selector is shown.");
#endif
	return Pins;
}

UPCGUtilsPointSelectorData* UPCGSelectorByPainterSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	const bool bNearly = Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual;
	if (bNearly && !(Tolerance >= 0.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NegativeTolerance", "Selector | By Painter: Tolerance is {0}; expected 0 or more."),
			FText::AsNumber(Tolerance)), InContext);
		return nullptr;
	}
	if (!FMath::IsFinite(Threshold))
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("ThresholdNotFinite", "Selector | By Painter: Threshold is not a finite number."), InContext);
		return nullptr;
	}

	const UPCGUtilsDynMeshPainterFactoryData* Painter = nullptr;
	if (!PCGUtilsDynMeshPainterFactories::GetSinglePainter(InContext, PCGSelectorByPainterPins::PainterLabel, Painter, /*bRequired=*/true) || !Painter)
	{
		return nullptr;
	}

	UPCGUtilsPainterPointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsPainterPointSelectorData>(InContext);
	Selector->Painter = Painter;
	Selector->Comparison = Comparison;
	Selector->Threshold = Threshold;
	Selector->Tolerance = Tolerance;
	Selector->Channel = Channel;
	return Selector;
}

#undef LOCTEXT_NAMESPACE
