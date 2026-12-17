// Copyright Max Harris

#include "PCGUtilsComponentHelpers.h"

#include "Components/PCGMarkerComponent.h"
#include "Components/PCGVolumeComponent.h"
#include "Components/SplineComponent.h"
#include "Data/PCGPathPoint.h"
#include "Data/PCGSplineData.h"
#include "GameFramework/Actor.h"
#include "Interfaces/PCGBoundsProvider.h"
#include "PCGContext.h"
#include "PCGUtilsComponents.h"
#include "PCGUtilsHelpers.h"
#include "ShapePath/ShapePathComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsComponentHelpers)

FBox UPCGUtilsComponentHelpers::ComputePathBoundingBox(UShapePathComponent* PathComponent, bool bLocalSpace)
{
	if (!PathComponent)
	{
		return FBox(EForceInit::ForceInit).ExpandBy(1.0f);
	}
	FBox Result(EForceInit::ForceInit);
	PathComponent->RebuildPoints();
	const int32 NumPoints =PathComponent->GetNumPoints();
	if (NumPoints == 0)
	{
		return Result;
	}
	
	const AActor* Owner = PathComponent->GetOwner();
	const FTransform LocalSpaceTransform = Owner ? Owner->GetActorTransform() : PathComponent->GetComponentTransform();
	auto ToOutputSpace = [&](const FVector& WorldPos) -> FVector
	{
		return bLocalSpace ? LocalSpaceTransform.InverseTransformPosition(WorldPos) : WorldPos;
	};
	
	for (int32 PointIndex = 0; PointIndex < NumPoints; ++PointIndex)
	{
		const FVector WorldPos =  PathComponent->GetComponentTransform().TransformPosition(PathComponent->GetPathPoint(PointIndex));
		Result += ToOutputSpace(WorldPos);
	}
	return Result.ExpandBy(1.0f);
}

FBox UPCGUtilsComponentHelpers::ComputeActorPCGBoundingBox(
	const AActor* Actor,
	bool bLocalSpace,
	int32 SampleSubdivisionCount)
{
	if (!Actor)
	{
		return FBox(EForceInit::ForceInit).ExpandBy(1.0f);
	}
	FBox Result(EForceInit::ForceInit);
	Result = Result.ExpandBy(1.0);
#if WITH_EDITOR
	// A NaN or infinite box would poison the whole result (and the actor's bounds box, which Chaos then rejects), so a
	// component that reports one is left out, with a warning that names it and the offending corner values.
	auto AddFinite = [Actor, &Result](const FBox& Box, const UActorComponent* Source)
	{
		if (Box.Min.ContainsNaN() || Box.Max.ContainsNaN())
		{
			UE_LOG(LogPCGUtilsComponents, Warning,
				TEXT("%s.%s: its PCG bounds are not finite (Min %s, Max %s), so they were left out of the actor's PCG bounds."),
				*Actor->GetActorNameOrLabel(), *GetNameSafe(Source), *Box.Min.ToString(), *Box.Max.ToString());
			return;
		}
		Result += Box;
	};

	TArray<USplineComponent*> SplineComponents;
	Actor->GetComponents<USplineComponent>(SplineComponents);

	for (const USplineComponent* Spline : SplineComponents)
	{
		const FBox SplineBox = UPCGUtilsHelpers::ComputeSplineBoundingBox(Spline, bLocalSpace, SampleSubdivisionCount);
		if (SplineBox.IsValid)
		{
			AddFinite(SplineBox, Spline);
		}
	}
	
	TInlineComponentArray<UActorComponent*, 8> Components;
	Actor->GetComponents(Components);
	for (UActorComponent* Component : Components)
	{
		if (!IsValid(Component))
		{
			continue;
		}

		// Markers and volumes are measured directly rather than through the bounds interface.
		if (Component->IsA<UPCGMarkerComponent>() || Component->IsA<UPCGVolumeComponent>())
		{
			FBox ComponentBounds(EForceInit::ForceInit);
			if (ComputePCGComponentBounds(Cast<USceneComponent>(Component), Actor, ComponentBounds))
			{
				AddFinite(bLocalSpace ? ComponentBounds : ComponentBounds.TransformBy(Actor->GetActorTransform()), Component);
			}
			continue;
		}

		if (!Component->GetClass()->ImplementsInterface(UPCGBoundsProvider::StaticClass()))
		{
			continue;
		}

		FBox ActorRelativeBounds(EForceInit::ForceInit);
		if (IPCGBoundsProvider::Execute_GetPCGActorBoundingBox(Component, const_cast<AActor*>(Actor), ActorRelativeBounds)
			&& ActorRelativeBounds.IsValid)
		{
			AddFinite(bLocalSpace
				? ActorRelativeBounds
				: ActorRelativeBounds.TransformBy(Actor->GetActorTransform()), Component);
		}
	}
#endif
	return Result;
}

bool UPCGUtilsComponentHelpers::ComputePCGComponentBounds(
	const USceneComponent* Component,
	const AActor* RelativeTo,
	FBox& OutBounds)
{
	OutBounds = FBox(EForceInit::ForceInit);
	if (!IsValid(Component) || !IsValid(RelativeTo))
	{
		return false;
	}

	FBox LocalBounds(EForceInit::ForceInit);
	if (const UPCGMarkerComponent* Marker = Cast<UPCGMarkerComponent>(Component))
	{
		LocalBounds += Marker->BoundsMin;
		LocalBounds += Marker->BoundsMax;
	}
	else if (const UPCGVolumeComponent* Volume = Cast<UPCGVolumeComponent>(Component))
	{
		if (Volume->Shape == EPCGVolumeShape::OwnerVolume)
		{
			return false;
		}
		LocalBounds = Volume->GetShapeDesc().GetLocalBounds();
	}
	if (!LocalBounds.IsValid)
	{
		return false;
	}

	const FTransform& ComponentToWorld = Component->GetComponentTransform();
	const FTransform& ActorToWorld = RelativeTo->GetActorTransform();
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector Local(
			(Corner & 1) ? LocalBounds.Max.X : LocalBounds.Min.X,
			(Corner & 2) ? LocalBounds.Max.Y : LocalBounds.Min.Y,
			(Corner & 4) ? LocalBounds.Max.Z : LocalBounds.Min.Z);
		OutBounds += ActorToWorld.InverseTransformPosition(ComponentToWorld.TransformPosition(Local));
	}
	return OutBounds.IsValid != 0;
}

UPCGSplineData* FPCGUtilsComponentPathHelpers::MakeSpline(FPCGContext* PCGContext, const TArray<FPCGPathPoint>& Points, bool bIsLocalSpace,
	const FTransform& LocalToWorld, bool bIsLinearPath, bool bIsClosed)
{
	UPCGSplineData* Spline = FPCGContext::NewObject_AnyThread<UPCGSplineData>(PCGContext);
	TArray<FSplinePoint> SplinePoints;
	SplinePoints.Reserve(Points.Num());
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FPCGPathPoint& Point = Points[Index];
		const bool bHasTangents = !Point.ArriveTangent.IsNearlyZero() || !Point.LeaveTangent.IsNearlyZero();
		const ESplinePointType::Type Type = bIsLinearPath
			? ESplinePointType::Linear
			: (bHasTangents ? ESplinePointType::CurveCustomTangent : ESplinePointType::Curve);
		SplinePoints.Emplace(static_cast<float>(Index), Point.Transform.GetLocation(), Point.ArriveTangent, Point.LeaveTangent,
			Point.Transform.Rotator(), Point.Transform.GetScale3D(), Type);
	}
	Spline->Initialize(SplinePoints, bIsClosed, bIsLocalSpace ? LocalToWorld : FTransform::Identity);
	return Spline;
}

TArray<FPCGPathPoint> FPCGUtilsComponentPathHelpers::SplineToPathPoints(const UPCGSplineData* Spline)
{
	TArray<FPCGPathPoint> Result;
	if (!Spline)
	{
		return Result;
	}
	const FTransform& SplineToWorld = Spline->SplineStruct.GetTransform();
	const TArray<FSplinePoint> Points = Spline->GetSplinePoints();
	Result.Reserve(Points.Num());
	for (const FSplinePoint& Point : Points)
	{
		FPCGPathPoint& PathPoint = Result.AddDefaulted_GetRef();
		PathPoint.Transform = FTransform(Point.Rotation, Point.Position, Point.Scale) * SplineToWorld;
		PathPoint.ArriveTangent = SplineToWorld.TransformVector(Point.ArriveTangent);
		PathPoint.LeaveTangent = SplineToWorld.TransformVector(Point.LeaveTangent);
	}
	return Result;
}
