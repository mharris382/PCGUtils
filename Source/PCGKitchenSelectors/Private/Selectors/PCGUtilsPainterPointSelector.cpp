// Copyright Max Harris

#include "Selectors/PCGUtilsPainterPointSelector.h"

#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Target/PCGUtilsPainterPointValues.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPainterPointSelector"

namespace PCGUtilsPainterPointSelectorPrivate
{
	class FPainterPointSelectorOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		explicit FPainterPointSelectorOperation(const UPCGUtilsPainterPointSelectorData* InData) : Data(InData) {}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			const int32 NumPoints = Points.NumPoints();
			OutMask.Init(false, NumPoints);
			if (NumPoints == 0)
			{
				return true;
			}

			// The samples Point | Paint takes at Point Position: the point's position, its up axis as the normal.
			TArray<FVector> Positions;
			TArray<FVector> Normals;
			Positions.SetNumUninitialized(NumPoints);
			Normals.SetNumUninitialized(NumPoints);
			const TArray<FTransform>& Transforms = Points.GetTransforms();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				Positions[Index] = Transforms[Index].GetLocation();
				Normals[Index] = Transforms[Index].GetRotation().GetUpVector();
			}

			// Kept by the Painter module per Painter and sample set, so a Painter shared by several selectors is
			// resolved once for these points.
			const TSharedPtr<const PCGUtilsPainter::FPainterPointValues> Values =
				PCGUtilsPainter::EvaluatePainterAtPoints(Context, Data->Painter, Positions, Normals);
			if (!Values || Values->Num() != NumPoints)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("NotEvaluated", "Selector | By Painter: the Painter could not be evaluated on {0} sample points (see the Painter's own error above)."),
					FText::AsNumber(NumPoints)), Context);
				return false;
			}

			TPCGUtilsPointValues<double> Thresholds;
			FText ThresholdError;
			if (!Data->ResolveThresholds(Points, Thresholds, ThresholdError))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ThresholdFailed", "Selector | By Painter: {0}"), ThresholdError), Context);
				return false;
			}

			const EPCGPaintPointsFloatChannel Channel = Data->Channel;
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				OutMask[Index] = PCGUtilsComparison::Compare(
					UPCGUtilsPainterPointSelectorData::ReadValue((*Values)[Index], Channel),
					Thresholds.Get(Index), Data->Tolerance, Data->Comparison);
			}
			return true;
		}

	private:
		TObjectPtr<const UPCGUtilsPainterPointSelectorData> Data;
	};
}

float UPCGUtilsPainterPointSelectorData::ReadValue(const FPCGUtilsDynMeshPainterValue& Value, EPCGPaintPointsFloatChannel Channel)
{
	if (Value.Type == EPCGUtilsDynMeshPainterValueType::Scalar)
	{
		return Value.Scalar;
	}
	FVector4f Color = FVector4f::Zero();
	PCGUtilsDynMeshPainters::ResolveValueToColor(Value, EPCGUtilsDynMeshPainterColorChannel::All, Color);
	switch (Channel)
	{
	case EPCGPaintPointsFloatChannel::G: return Color.Y;
	case EPCGPaintPointsFloatChannel::B: return Color.Z;
	case EPCGPaintPointsFloatChannel::A: return Color.W;
	case EPCGPaintPointsFloatChannel::R:
	default: return Color.X;
	}
}

bool UPCGUtilsPainterPointSelectorData::ResolveThresholds(const FPCGUtilsElementPoints& Points,
	TPCGUtilsPointValues<double>& OutThresholds, FText& OutError) const
{
	OutThresholds.PerPoint.Reset();
	if (Threshold.IsConstant())
	{
		OutThresholds.Single = Threshold.Constant;
		return true;
	}

	const FText Label = LOCTEXT("ThresholdLabel", "Threshold");
	const FText Expected = LOCTEXT("ThresholdExpected", "a number (Integer32, Integer64, Float or Double)");
	const FText SelectorText = FText::FromString(Threshold.Attribute.ToString());
	const UPCGData* Source = Points.SourceData;
	if (!Source)
	{
		// Nothing stands behind these points, so there is nowhere to read an attribute from.
		OutError = Points.Kind == EPCGUtilsElementKind::VoxelCell
			? FText::Format(LOCTEXT("ThresholdVoxel",
				"Threshold is set to Attribute ('{0}', expected {1}), but voxel cells carry no attributes a Selector can read; set Threshold to Constant."),
				SelectorText, Expected)
			: FText::Format(LOCTEXT("ThresholdNoSource",
				"Threshold is set to Attribute ('{0}', expected {1}), but the points this Selector was asked about come with no data to read an attribute from; set Threshold to Constant."),
				SelectorText, Expected);
		return false;
	}
	const FText SourceName = FText::FromString(Source->GetName());

	if (Points.Kind == EPCGUtilsElementKind::GCBone)
	{
		const UPCGGeometryCollectionData* Collection = Cast<UPCGGeometryCollectionData>(Source);
		if (!Collection)
		{
			OutError = FText::Format(LOCTEXT("ThresholdNotCollection",
				"Threshold: '{0}' cannot be read: the bones selected on belong to data '{1}' of type {2}; expected Geometry Collection data."),
				SelectorText, SourceName, FText::FromString(Source->GetClass()->GetName()));
			return false;
		}

		// One per bone (Bones domain, entry = bone index), or one per collection (@Data).
		TPCGUtilsPointValues<double> PerBone;
		FText Reason;
		if (!Threshold.TryReadElements(Collection, Collection->NumTransforms(), PerBone, Reason,
			LOCTEXT("BoneNoun", "bone"), LOCTEXT("BonesNoun", "bones"), Label))
		{
			OutError = FText::Format(LOCTEXT("ThresholdGC",
				"{0}. Threshold reads {1}: one per bone from a Bones attribute, or one per collection from '@Data.Name', of the Geometry Collection selected on ('{2}')."),
				Reason, Expected, SourceName);
			return false;
		}
		if (!PerBone.IsPerPoint())
		{
			OutThresholds.Single = PerBone.Single;
			return true;
		}
		OutThresholds.PerPoint.SetNumZeroed(Points.NumPoints());
		for (int32 Element = 0; Element < Points.NumElements(); ++Element)
		{
			const int32 Bone = Points.GetElementId(Element);
			if (!PerBone.PerPoint.IsValidIndex(Bone))
			{
				OutThresholds.PerPoint.Reset();
				OutError = FText::Format(LOCTEXT("ThresholdBoneRange",
					"Threshold: '{0}' has {1} values on Geometry Collection '{2}', but bone {3} was asked about; expected a bone index from 0 to {4}."),
					SelectorText, FText::AsNumber(PerBone.PerPoint.Num()), SourceName, FText::AsNumber(Bone), FText::AsNumber(PerBone.PerPoint.Num() - 1));
				return false;
			}
			const int32 First = Points.GetFirstPoint(Element);
			for (int32 Offset = 0; Offset < Points.GetNumPointsOf(Element); ++Offset)
			{
				OutThresholds.PerPoint[First + Offset] = PerBone.PerPoint[Bone];
			}
		}
		return true;
	}

	// Mesh elements (and any other data): the data has no per-element attributes a Selector can read, so one value
	// for the whole data, from its @Data domain.
	double Value = 0.0;
	FText Reason;
	if (!PCGUtilsInputShorthands::ReadDataDomainValue(Source, Threshold.Attribute, Value, Reason))
	{
		OutError = FText::Format(LOCTEXT("ThresholdData",
			"Threshold: {0}. Threshold reads {1}: one value from the @Data domain of the data selected on ('{2}')."),
			Reason, Expected, SourceName);
		return false;
	}
	if (!FMath::IsFinite(Value))
	{
		OutError = FText::Format(LOCTEXT("ThresholdNotFinite",
			"Threshold: '{0}' on data '{1}' is {2}; expected a finite number."),
			SelectorText, SourceName, FText::FromString(LexToString(Value)));
		return false;
	}
	OutThresholds.Single = Value;
	return true;
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsPainterPointSelectorData::CreateOperation(FPCGContext* Context) const
{
	if (!Painter)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter", "Selector | By Painter: no Painter on the Painter pin."), Context);
		return nullptr;
	}
	return MakeShared<PCGUtilsPainterPointSelectorPrivate::FPainterPointSelectorOperation>(this);
}

void UPCGUtilsPainterPointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	uint32 PainterCrc = Painter ? Painter->GetOrComputeCrc(bFullDataCrc).GetValue() : 0;
	Ar << PainterCrc;
	uint8 ComparisonValue = static_cast<uint8>(Comparison);
	Ar << ComparisonValue;
	uint8 ThresholdInput = static_cast<uint8>(Threshold.Input);
	Ar << ThresholdInput;
	double ThresholdValue = Threshold.Constant;
	Ar << ThresholdValue;
	FString ThresholdAttribute = Threshold.Attribute.ToString();
	Ar << ThresholdAttribute;
	double ToleranceValue = Tolerance;
	Ar << ToleranceValue;
	uint8 ChannelValue = static_cast<uint8>(Channel);
	Ar << ChannelValue;
}

#undef LOCTEXT_NAMESPACE
