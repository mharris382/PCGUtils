// Copyright Max Harris
// Distance filter concepts adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#include "Selectors/PCGUtilsDistancePointSelector.h"

#include "Data/PCGBasePointData.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDistancePointSelector"

namespace PCGUtilsDistancePointSelectorPrivate
{
	using FTarget = UPCGUtilsDistancePointSelectorData::FTarget;
	using FPrepared = UPCGUtilsDistancePointSelectorData::FPrepared;

	/** The point of Target's oriented box nearest Probe; from inside, the nearest face unless an overlap is zero. */
	FVector ClosestBoxPoint(const FTarget& Target, const FVector& Probe, bool bOverlapIsZero)
	{
		const FVector LocalProbe = Target.Transform.InverseTransformPosition(Probe);
		const bool bInside = LocalProbe.X >= Target.BoundsMin.X && LocalProbe.X <= Target.BoundsMax.X &&
			LocalProbe.Y >= Target.BoundsMin.Y && LocalProbe.Y <= Target.BoundsMax.Y &&
			LocalProbe.Z >= Target.BoundsMin.Z && LocalProbe.Z <= Target.BoundsMax.Z;

		FVector LocalClosest = LocalProbe.ComponentMax(Target.BoundsMin).ComponentMin(Target.BoundsMax);
		if (bInside && !bOverlapIsZero)
		{
			double BestFaceDistance = TNumericLimits<double>::Max();
			int32 BestAxis = 0;
			double BestCoordinate = Target.BoundsMin.X;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double ToMin = LocalProbe[Axis] - Target.BoundsMin[Axis];
				const double ToMax = Target.BoundsMax[Axis] - LocalProbe[Axis];
				if (ToMin < BestFaceDistance)
				{
					BestFaceDistance = ToMin;
					BestAxis = Axis;
					BestCoordinate = Target.BoundsMin[Axis];
				}
				if (ToMax < BestFaceDistance)
				{
					BestFaceDistance = ToMax;
					BestAxis = Axis;
					BestCoordinate = Target.BoundsMax[Axis];
				}
			}
			LocalClosest[BestAxis] = BestCoordinate;
		}
		return Target.Transform.TransformPosition(LocalClosest);
	}

	class FDistanceOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		FDistanceOperation(TSharedRef<const FPrepared> InPrepared, const UPCGUtilsDistancePointSelectorData& Data)
			: Prepared(MoveTemp(InPrepared))
			, Comparison(Data.Comparison)
			, Threshold(Data.Threshold)
			, Tolerance(Data.Tolerance)
			, Shape(Data.TargetShape)
			, bOverlapIsZero(Data.bOverlapIsZero)
			, Metric(Data.Metric)
		{
		}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			const int32 Num = Points.NumPoints();
			OutMask.Init(false, Num);
			if (Prepared->Targets.IsEmpty())
			{
				return true;
			}

			// Transforms are all this selector reads: it never asks for point data.
			const TArray<FTransform>& Transforms = Points.GetTransforms();
			for (int32 Index = 0; Index < Num; ++Index)
			{
				const FVector Probe = Transforms[Index].GetLocation();
				double Best = TNumericLimits<double>::Max();
				for (const FTarget& Target : Prepared->Targets)
				{
					Best = FMath::Min(Best, UPCGUtilsDistancePointSelectorData::DistanceTo(Target, Probe, Shape, bOverlapIsZero, Metric));
				}
				OutMask[Index] = PCGUtilsComparison::Compare(Best, Threshold, Tolerance, Comparison);
			}
			return true;
		}

	private:
		TSharedRef<const FPrepared> Prepared;
		EPCGUtilsComparison Comparison;
		double Threshold;
		double Tolerance;
		EPCGUtilsDistanceShape Shape;
		bool bOverlapIsZero;
		EPCGUtilsDistanceMetric Metric;
	};
}

double UPCGUtilsDistancePointSelectorData::DistanceTo(const FTarget& Target, const FVector& WorldPosition,
	EPCGUtilsDistanceShape Shape, bool bOverlapIsZero, EPCGUtilsDistanceMetric Metric)
{
	FVector TargetPosition = Target.Transform.GetLocation();
	switch (Shape)
	{
	case EPCGUtilsDistanceShape::SphereBounds:
	{
		const double Radius = (((Target.BoundsMax - Target.BoundsMin) * 0.5) * Target.Transform.GetScale3D().GetAbs()).Length();
		const FVector Delta = WorldPosition - TargetPosition;
		const double CenterDistance = Delta.Length();
		if (bOverlapIsZero && CenterDistance <= Radius)
		{
			return 0.0;
		}
		const FVector Direction = CenterDistance > UE_DOUBLE_SMALL_NUMBER ? Delta / CenterDistance : FVector::XAxisVector;
		TargetPosition += Direction * Radius;
		break;
	}
	case EPCGUtilsDistanceShape::BoxBounds:
		TargetPosition = PCGUtilsDistancePointSelectorPrivate::ClosestBoxPoint(Target, WorldPosition, bOverlapIsZero);
		break;
	case EPCGUtilsDistanceShape::Center:
	default:
		break;
	}
	return PCGUtilsDistance::MetricLength(Metric, WorldPosition - TargetPosition);
}

TSharedPtr<const UPCGUtilsDistancePointSelectorData::FPrepared> UPCGUtilsDistancePointSelectorData::BuildPrepared() const
{
	TSharedRef<FPrepared> Out = MakeShared<FPrepared>();
	for (const UPCGBasePointData* Points : TargetPointData)
	{
		if (!Points)
		{
			continue;
		}
		const TConstPCGValueRange<FTransform> Transforms = Points->GetConstTransformValueRange();
		const TConstPCGValueRange<FVector> Mins = Points->GetConstBoundsMinValueRange();
		const TConstPCGValueRange<FVector> Maxs = Points->GetConstBoundsMaxValueRange();
		Out->Targets.Reserve(Out->Targets.Num() + Points->GetNumPoints());
		for (int32 Index = 0; Index < Points->GetNumPoints(); ++Index)
		{
			const FVector Min = Mins[Index];
			const FVector Max = Maxs[Index];
			// Bounds only matter when the shape reads them.
			if (TargetShape != EPCGUtilsDistanceShape::Center && (Max.X < Min.X || Max.Y < Min.Y || Max.Z < Min.Z))
			{
				++Out->NumSkipped;
				continue;
			}
			FTarget& Target = Out->Targets.AddDefaulted_GetRef();
			Target.Transform = Transforms[Index];
			Target.BoundsMin = Min;
			Target.BoundsMax = Max;
		}
	}
	return Out;
}

bool UPCGUtilsDistancePointSelectorData::Prepare(FPCGContext* InContext)
{
	Prepared = BuildPrepared();
	if (Prepared->NumSkipped > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("InvertedBounds", "Selector | By Distance: skipped {0} point(s) on the Targets pin whose bounds are inside out (a Bounds Max below its Bounds Min)."),
			FText::AsNumber(Prepared->NumSkipped)), InContext);
	}
	return true;
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsDistancePointSelectorData::CreateOperation(FPCGContext* Context) const
{
	// Prepare is the normal path; a selector made by hand and never prepared still works, without the warning.
	const TSharedPtr<const FPrepared> Targets = Prepared ? Prepared : BuildPrepared();
	return MakeShared<PCGUtilsDistancePointSelectorPrivate::FDistanceOperation>(Targets.ToSharedRef(), *this);
}

void UPCGUtilsDistancePointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	uint8 LocalComparison = static_cast<uint8>(Comparison);
	double LocalThreshold = Threshold;
	double LocalTolerance = Tolerance;
	uint8 LocalShape = static_cast<uint8>(TargetShape);
	bool bLocalOverlap = bOverlapIsZero;
	uint8 LocalMetric = static_cast<uint8>(Metric);
	Ar << LocalComparison;
	Ar << LocalThreshold;
	Ar << LocalTolerance;
	Ar << LocalShape;
	Ar << bLocalOverlap;
	Ar << LocalMetric;
	// The target points are data dependencies (added by the node), so the base already folded their Crcs in.
}

#undef LOCTEXT_NAMESPACE
