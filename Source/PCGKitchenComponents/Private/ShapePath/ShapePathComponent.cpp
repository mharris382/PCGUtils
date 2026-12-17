#include "ShapePath/ShapePathComponent.h"
#include "PCGUtilsHelpers.h"
UShapePathComponent::UShapePathComponent()
{
	Generator = CreateDefaultSubobject<UCircleGenerator>(TEXT("DefaultGenerator"));
}

void UShapePathComponent::RebuildPoints()
{
	CachedPoints.Reset();
	if (Generator)
	{
		Generator->GeneratePoints(CachedPoints);
	}
}

void UShapePathComponent::OnRegister()
{
	Super::OnRegister();
	RebuildPoints();
}

const TArray<FVector>& UShapePathComponent::GetGeneratedPathPoints()
{
	if (CachedPoints.IsEmpty())
	{
		RebuildPoints();
	}
	return CachedPoints;
}

int32 UShapePathComponent::GetNumPoints() const
{
	return CachedPoints.Num();
}

bool UShapePathComponent::IsClosedLoop() const
{
	return Generator ? Generator->IsClosedLoop() : false;
}

TArray<FPCGPathPoint> UShapePathComponent::GetPCGPathPoints_Implementation(
	bool& bIsLocalSpace, bool& bIsLinearPath, bool& bIsClosedLoop) const
{
	bIsLocalSpace = true;
	bIsLinearPath = true;
	bIsClosedLoop = IsClosedLoop();
	UShapePathComponent* MutableThis = const_cast<UShapePathComponent*>(this);
	const TArray<FVector>& LocalPoints = MutableThis->GetGeneratedPathPoints();
	TArray<FPCGPathPoint> Result;
	Result.Reserve(LocalPoints.Num());
	for (const FVector& LocalPosition : LocalPoints)
	{
		FPCGPathPoint& Point = Result.Emplace_GetRef();
		Point.Transform = FTransform(LocalPosition);
		Point.Density = PathData.GetPathDensity();
		Point.SetColor(PathData.GetPathColor());
	}
	return Result;
}

FVector UShapePathComponent::GetPathPoint(int32 PointIndex) const
{
	if (!CachedPoints.IsValidIndex(PointIndex))
	{
		return  FVector(0.0f, 0.0f, 0.0f);
	}
	return CachedPoints[PointIndex];
}

#if WITH_EDITOR
void UShapePathComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Generator edits arrive here too (the chain event forwards to this one); the base regenerates PCG.
	RebuildPoints();
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif
