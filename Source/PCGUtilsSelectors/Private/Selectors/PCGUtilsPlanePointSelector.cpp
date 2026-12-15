// Copyright Max Harris

#include "Selectors/PCGUtilsPlanePointSelector.h"

#include "Data/PCGBasePointData.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"


#define LOCTEXT_NAMESPACE "PCGUtilsPlanePointSelector"

FPCGUtilsSelectorSlab PCGUtilsSelectorPlaneMaths::MakeSlab(const FVector& Origin, const FVector& Normal, double Thickness, double Slide)
{
	FPCGUtilsSelectorSlab Slab;
	Slab.Origin = Origin;
	Slab.Normal = Normal.GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector::ZAxisVector);
	const double Half = 0.5 * FMath::Max(Thickness, 0.0);
	const double Centre = Half * FMath::Clamp(Slide, -1.0, 1.0);
	Slab.Min = Centre - Half;
	Slab.Max = Centre + Half;
	return Slab;
}

bool PCGUtilsSelectorPlaneMaths::ElementAngle(TConstArrayView<FVector> Positions, const FVector& PlaneNormal, double& OutDegrees)
{
	if (Positions.Num() == 2)
	{
		FVector Direction = Positions[1] - Positions[0];
		if (!Direction.Normalize())
		{
			return false;
		}
		OutDegrees = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FMath::Abs(Direction | PlaneNormal), 0.0, 1.0)));
		return true;
	}
	if (Positions.Num() == 3)
	{
		FVector FaceNormal = (Positions[1] - Positions[0]) ^ (Positions[2] - Positions[0]);
		if (!FaceNormal.Normalize())
		{
			return false;
		}
		OutDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FMath::Abs(FaceNormal | PlaneNormal), 0.0, 1.0)));
		return true;
	}
	return false;
}

namespace PCGUtilsPlanePointSelectorPrivate
{
	/** Each point on its own: what a caller that asks per point gets. No angle test (one point has no direction). */
	class FPlaneOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		explicit FPlaneOperation(const UPCGUtilsPlanePointSelectorData* InData) : Data(InData) {}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			// One element per point, tested the same way SelectElements tests an element.
			FPCGUtilsElementPoints Single;
			Single.Kind = Points.Kind;
			Single.Reserve(Points.NumPoints(), Points.NumPoints());
			for (int32 Index = 0; Index < Points.NumPoints(); ++Index)
			{
				Single.BeginElement(Index);
				Single.AddPoint(Points.GetTransforms()[Index], Points.GetLocalBounds()[Index]);
			}
			return Data->SelectElements(Single, Context, OutMask);
		}

	private:
		const UPCGUtilsPlanePointSelectorData* Data = nullptr;
	};
}

bool UPCGUtilsPlanePointSelectorData::Prepare(FPCGContext* InContext)
{
	if (!Super::Prepare(InContext))
	{
		return false;
	}
	Slabs.Reset();
	if (PlanePoints.IsEmpty())
	{
		Slabs.Add(PCGUtilsSelectorPlaneMaths::MakeSlab(Origin, Normal, Thickness, Slide));
		return true;
	}
	for (const UPCGBasePointData* Data : PlanePoints)
	{
		if (!Data)
		{
			continue;
		}
		const TConstPCGValueRange<FTransform> Transforms = Data->GetConstTransformValueRange();
		for (int32 Index = 0; Index < Transforms.Num(); ++Index)
		{
			Slabs.Add(PCGUtilsSelectorPlaneMaths::MakeSlab(Transforms[Index].GetLocation(), Transforms[Index].GetRotation().GetAxisZ(), Thickness, Slide));
		}
	}
	return true;
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsPlanePointSelectorData::CreateOperation(FPCGContext* Context) const
{
	return MakeShared<PCGUtilsPlanePointSelectorPrivate::FPlaneOperation>(this);
}

bool UPCGUtilsPlanePointSelectorData::TestElement(const FPCGUtilsElementPoints& Points, int32 First, int32 Num, bool& bOutAngleUnknown) const
{
	const TArray<FTransform>& Transforms = Points.GetTransforms();
	const TArray<FBox>& Bounds = Points.GetLocalBounds();

	TArray<FVector, TInlineAllocator<3>> Positions;
	if (bCompareAngle)
	{
		for (int32 Index = First; Index < First + Num; ++Index)
		{
			Positions.Add(Transforms[Index].GetLocation());
		}
	}

	for (const FPCGUtilsSelectorSlab& Slab : Slabs)
	{
		// How far the element reaches along the normal, and where its middle is.
		double Low = TNumericLimits<double>::Max();
		double High = TNumericLimits<double>::Lowest();
		double Middle = 0.0;
		for (int32 Index = First; Index < First + Num; ++Index)
		{
			const bool bHasBounds = Bounds[Index].GetExtent().SizeSquared() > 0.0;
			const FPCGUtilsSelectorWorldBox Box(Transforms[Index], bHasBounds ? Bounds[Index] : FBox(FVector::ZeroVector, FVector::ZeroVector));
			const double Distance = (Box.Center - Slab.Origin) | Slab.Normal;
			const double Radius = bHasBounds ? Box.Radius(Slab.Normal) : 0.0;
			Low = FMath::Min(Low, Distance - Radius);
			High = FMath::Max(High, Distance + Radius);
			Middle += Distance;
		}
		Middle /= Num;

		bool bMeets = false;
		switch (Containment)
		{
		case EPCGUtilsSelectorContainment::Center:
			bMeets = Middle >= Slab.Min - Tolerance && Middle <= Slab.Max + Tolerance;
			break;
		case EPCGUtilsSelectorContainment::FullyInside:
			bMeets = Low >= Slab.Min - Tolerance && High <= Slab.Max + Tolerance;
			break;
		case EPCGUtilsSelectorContainment::AnyPart:
		default:
			bMeets = bExcludeTouching
				? (High > Slab.Min + Tolerance && Low < Slab.Max - Tolerance)
				: (High >= Slab.Min - Tolerance && Low <= Slab.Max + Tolerance);
			break;
		}
		if (!bMeets)
		{
			continue;
		}
		if (!bCompareAngle)
		{
			return true;
		}
		double Degrees = 0.0;
		if (!PCGUtilsSelectorPlaneMaths::ElementAngle(Positions, Slab.Normal, Degrees))
		{
			// A zero-length edge or a triangle with no area has no angle; a wrong point count is reported by the caller.
			bOutAngleUnknown = bOutAngleUnknown || (Num != 2 && Num != 3);
			continue;
		}
		if (Degrees >= MinAngle - UE_DOUBLE_KINDA_SMALL_NUMBER && Degrees <= MaxAngle + UE_DOUBLE_KINDA_SMALL_NUMBER)
		{
			return true;
		}
	}
	return false;
}

bool UPCGUtilsPlanePointSelectorData::SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const
{
	if (bCompareAngle)
	{
		// Each condition has its own message, naming what the angle cannot be read from.
		const TCHAR* Unsupported = nullptr;
		switch (Points.Kind)
		{
		case EPCGUtilsElementKind::MeshVertex: Unsupported = TEXT("mesh vertices"); break;
		case EPCGUtilsElementKind::GCBone: Unsupported = TEXT("GC bones"); break;
		case EPCGUtilsElementKind::VoxelCell: Unsupported = TEXT("voxel cells"); break;
		default: break;
		}
		if (Unsupported)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("AngleDomain",
				"Selector | By Plane: Compare Angle is on, but the selector is evaluated on {0}, which have no angle to a plane. "
				"Turn Compare Angle off, or use it on mesh edges or triangles."), FText::FromString(Unsupported)), Context);
			return false;
		}
	}

	OutElementMask.Init(false, Points.NumElements());
	bool bAngleUnknown = false;
	for (int32 Element = 0; Element < Points.NumElements(); ++Element)
	{
		const int32 Num = Points.GetNumPointsOf(Element);
		if (Num > 0 && TestElement(Points, Points.GetFirstPoint(Element), Num, bAngleUnknown))
		{
			OutElementMask[Element] = true;
		}
	}
	if (bAngleUnknown)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("AnglePoints",
			"Selector | By Plane: Compare Angle is on, but an element is shown as a number of points other than 2 (an edge's "
			"vertices) or 3 (a triangle's vertices). Set Edge Points or Triangle Points to Vertices."), Context);
		return false;
	}
	return true;
}

void UPCGUtilsPlanePointSelectorData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	FVector LocalOrigin = Origin, LocalNormal = Normal;
	double LocalThickness = Thickness, LocalSlide = Slide, LocalTolerance = Tolerance, LocalMin = MinAngle, LocalMax = MaxAngle;
	uint8 LocalContainment = static_cast<uint8>(Containment);
	bool bLocalTouching = bExcludeTouching, bLocalAngle = bCompareAngle;
	Ar << LocalOrigin << LocalNormal << LocalThickness << LocalSlide << LocalTolerance << LocalMin << LocalMax
		<< LocalContainment << bLocalTouching << bLocalAngle;
	// The plane points are data dependencies (added by the node), so the base already folded their Crcs in.
}

#undef LOCTEXT_NAMESPACE
