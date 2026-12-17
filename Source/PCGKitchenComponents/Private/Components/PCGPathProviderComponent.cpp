// Copyright Max Harris

#include "Components/PCGPathProviderComponent.h"

#include "GameFramework/Actor.h"
#include "PCGUtilsHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPathProviderComponent)

namespace PCGPathProviderComponent
{
	/** Steps a curved segment is sampled in for drawing and bounds. */
	constexpr int32 CurveSteps = 8;

	FPCGPathVisualization ToPolyline(const TArray<FPCGPathPoint>& Points, bool bIsLinear, bool bIsClosed, bool bIsHole)
	{
		FPCGPathVisualization Polyline;
		Polyline.bClosed = bIsClosed;
		Polyline.Role = bIsHole ? EPCGPathVisualizationRole::Hole : EPCGPathVisualizationRole::Path;
		const int32 Num = Points.Num();
		if (bIsLinear || Num < 2)
		{
			for (const FPCGPathPoint& Point : Points)
			{
				Polyline.Points.Add(Point.Transform.GetLocation());
			}
			return Polyline;
		}

		// Hermite segments, as PCG splines read them. The closing segment of a closed path is sampled too, and the
		// polyline is then left open, because its last sample is the first point again.
		const int32 SegmentCount = bIsClosed ? Num : Num - 1;
		Polyline.Points.Add(Points[0].Transform.GetLocation());
		for (int32 Index = 0; Index < SegmentCount; ++Index)
		{
			const FPCGPathPoint& A = Points[Index];
			const FPCGPathPoint& B = Points[(Index + 1) % Num];
			const FVector P0 = A.Transform.GetLocation();
			const FVector P1 = B.Transform.GetLocation();
			for (int32 Step = 1; Step <= CurveSteps; ++Step)
			{
				const float T = static_cast<float>(Step) / CurveSteps;
				Polyline.Points.Add(FMath::CubicInterp(P0, A.LeaveTangent, P1, B.ArriveTangent, T));
			}
		}
		Polyline.bClosed = false;
		return Polyline;
	}
}

UPCGPathProviderComponent::UPCGPathProviderComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UPCGPathProviderComponent::GetPathVisualization(TArray<FPCGPathVisualization>& OutPolylines) const
{
	const int32 PathCount = IPCGPathProvider::Execute_GetPCGPathCount(this);
	bool bIsLocalSpace = true;
	bool bIsLinear = true;
	bool bIsClosed = false;
	bool bIsHole = false;
	if (PathCount <= 0)
	{
		// One path, read through GetPCGPathPoints.
		const TArray<FPCGPathPoint> Points = IPCGPathProvider::Execute_GetPCGPathPoints(this, bIsLocalSpace, bIsLinear, bIsClosed);
		if (!Points.IsEmpty())
		{
			OutPolylines.Add(PCGPathProviderComponent::ToPolyline(Points, bIsLinear, bIsClosed, false));
		}
		return;
	}
	for (int32 PathIndex = 0; PathIndex < PathCount; ++PathIndex)
	{
		const TArray<FPCGPathPoint> Points = IPCGPathProvider::Execute_GetPCGPathPointsAt(this, PathIndex, bIsLocalSpace, bIsLinear, bIsClosed, bIsHole);
		if (!Points.IsEmpty())
		{
			OutPolylines.Add(PCGPathProviderComponent::ToPolyline(Points, bIsLinear, bIsClosed, bIsHole));
		}
	}
}

#if WITH_EDITOR
FLinearColor UPCGPathProviderComponent::GetEditorColor(EPCGPathVisualizationRole Role) const
{
	switch (Role)
	{
	case EPCGPathVisualizationRole::Hole:
		return EditorHoleColor;
	case EPCGPathVisualizationRole::Frame:
		return EditorFrameColor;
	default:
		return bEditorColorMatchesPathColor && PathData.bSetPathColor ? PathData.PathColor : EditorPathColor;
	}
}
#endif

bool UPCGPathProviderComponent::GetPCGActorBoundingBox_Implementation(AActor* Actor, FBox& OutBounds) const
{
	OutBounds.Init();
	if (!IsValid(Actor))
	{
		return false;
	}

	TArray<FPCGPathVisualization> Polylines;
	GetPathVisualization(Polylines);
	const FTransform ComponentTransform = GetComponentTransform();
	const FTransform ActorTransform = Actor->GetActorTransform();
	for (const FPCGPathVisualization& Polyline : Polylines)
	{
		for (const FVector& Point : Polyline.Points)
		{
			OutBounds += ActorTransform.InverseTransformPosition(ComponentTransform.TransformPosition(Point));
		}
	}
	if (!OutBounds.IsValid)
	{
		return false;
	}
	OutBounds = OutBounds.ExpandBy(1.0f);
	return true;
}

void UPCGPathProviderComponent::RefreshPCG()
{
#if WITH_EDITORONLY_DATA
	if (bAllowRegeneratePCGOnEdits)
	{
		UPCGUtilsHelpers::TryRefreshPCGGeneration(this, true);
	}
#endif
}

#if WITH_EDITOR
void UPCGPathProviderComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// The Editor category only changes how the component is drawn.
	const FProperty* Property = PropertyChangedEvent.MemberProperty;
	if (Property && Property->GetMetaData(TEXT("Category")) == TEXT("Editor"))
	{
		return;
	}
	RefreshPCG();
}

void UPCGPathProviderComponent::PostEditComponentMove(bool bFinished)
{
	Super::PostEditComponentMove(bFinished);
	if (bFinished)
	{
		RefreshPCG();
	}
}
#endif
