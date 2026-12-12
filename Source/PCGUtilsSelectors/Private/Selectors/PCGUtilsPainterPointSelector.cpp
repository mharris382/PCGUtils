// Copyright Max Harris

#include "Selectors/PCGUtilsPainterPointSelector.h"

#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "Target/PCGUtilsPainterPointsTarget.h"
#include "Target/PCGUtilsPainterTarget.h"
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

			FPCGUtilsPainterPointsTarget Target(Context, /*PointData=*/nullptr, Positions, Normals);
			if (!Target.IsValid())
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("NoTarget", "Selector | By Painter: could not build the {0} sample points the Painter is evaluated on."),
					FText::AsNumber(NumPoints)), Context);
				return false;
			}

			TArray<float> Values;
			Values.SetNumZeroed(NumPoints);
			const EPCGPaintPointsFloatChannel Channel = Data->Channel;
			const bool bEvaluated = PCGUtilsPainter::EvaluatePainterGraph(Target, Data->Painter, nullptr, Context,
				[&Values, Channel](int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)
				{
					if (Values.IsValidIndex(VertexID))
					{
						Values[VertexID] = UPCGUtilsPainterPointSelectorData::ReadValue(Value, Channel);
					}
				});
			if (!bEvaluated)
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("NotEvaluated", "Selector | By Painter: the Painter could not be evaluated on {0} sample points (see the Painter's own error above)."),
					FText::AsNumber(NumPoints)), Context);
				return false;
			}

			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				OutMask[Index] = PCGUtilsComparison::Compare(Values[Index], Data->Threshold, Data->Tolerance, Data->Comparison);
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
	double ThresholdValue = Threshold;
	Ar << ThresholdValue;
	double ToleranceValue = Tolerance;
	Ar << ToleranceValue;
	uint8 ChannelValue = static_cast<uint8>(Channel);
	Ar << ChannelValue;
}

#undef LOCTEXT_NAMESPACE
