// Copyright Max Harris

#include "Elements/PCGSelectorByDistance.h"

#include "Data/PCGBasePointData.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selectors/PCGUtilsDistancePointSelector.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectorByDistance"

#if WITH_EDITOR
FText UPCGSelectorByDistanceSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "Selector | By Distance");
}

FText UPCGSelectorByDistanceSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects what lies within (or beyond) a distance of the nearest point on the Targets pin, measured from each "
		"point's position to a target's centre, bounding sphere or bounds box. The output is a Selector for any domain: "
		"wire it onto a Voxel, DynMesh or GC selector pin and the matching Selector | To node is inserted, or set Domain. "
		"No target points selects nothing. Invert selects everything else.");
}

FString UPCGSelectorByDistanceSettings::GetAdditionalTitleInformation() const
{
	return FString::Printf(TEXT("Distance %s %.3f"), PCGUtilsComparison::GetOperator(Comparison), Threshold);
}
#endif

TArray<FPCGPinProperties> UPCGSelectorByDistanceSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Targets = Pins.Emplace_GetRef(PCGSelectorByDistancePins::TargetsLabel, EPCGDataType::Point, true, true);
	Targets.SetRequiredPin();
#if WITH_EDITOR
	Targets.Tooltip = LOCTEXT("TargetsTooltip", "Points measured to, in world space: each point's position, or its Bounds Min / Max placed by its transform.");
#endif
	return Pins;
}

UPCGUtilsPointSelectorData* UPCGSelectorByDistanceSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	if (!FMath::IsFinite(Threshold))
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("ThresholdNotFinite", "Selector | By Distance: Distance is not a finite number."), InContext);
		return nullptr;
	}
	if (Threshold < 0.0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NegativeThreshold", "Selector | By Distance: Distance is {0}; expected 0 or more."),
			FText::AsNumber(Threshold)), InContext);
		return nullptr;
	}
	const bool bNearly = Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual;
	if (bNearly && !(Tolerance >= 0.0))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NegativeTolerance", "Selector | By Distance: Tolerance is {0}; expected 0 or more."),
			FText::AsNumber(Tolerance)), InContext);
		return nullptr;
	}

	UPCGUtilsDistancePointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsDistancePointSelectorData>(InContext);
	Selector->Comparison = Comparison;
	Selector->Threshold = Threshold;
	Selector->Tolerance = Tolerance;
	Selector->TargetShape = TargetShape;
	Selector->bOverlapIsZero = bOverlapIsZero;
	Selector->Metric = Metric;

	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGSelectorByDistancePins::TargetsLabel);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Inputs[Index].Data))
		{
			Selector->TargetPointData.Add(Points);
			// Folds the target points into the selector's Crc.
			Selector->AddDataDependency(Points);
		}
		else if (Inputs[Index].Data)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("NotPoints", "Selector | By Distance: Targets input {0} is {1}; the Targets pin takes point data only."),
				FText::AsNumber(Index), FText::FromString(Inputs[Index].Data->GetClass()->GetName())), InContext);
			return nullptr;
		}
	}
	return Selector;
}

#undef LOCTEXT_NAMESPACE
