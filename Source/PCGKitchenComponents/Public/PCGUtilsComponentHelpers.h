// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "PCGUtilsComponentHelpers.generated.h"

class AActor;
class UPCGSplineData;
class USceneComponent;
class UShapePathComponent;
struct FPCGContext;
struct FPCGPathPoint;

/**
 * Bounds helpers that read the PCGUtils authoring components (PCG Marker, PCG Volume, Shape Path). They lived on
 * UPCGUtilsHelpers in PCGUtils until the components moved to this module; FunctionRedirects in
 * Config/DefaultPCGUtils.ini keep Blueprint calls to the old functions working.
 */
UCLASS()
class PCGKITCHENCOMPONENTS_API UPCGUtilsComponentHelpers : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Bounds of a Shape Path Component's generated points, padded by 1 cm. bLocalSpace: in the owner actor's space
	 * (the component's when it has no owner); otherwise world space. Rebuilds the points first.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "PCGUtils|Spline",
		meta = (Keywords = "spline bounds bounding box AABB"))
	static FBox ComputePathBoundingBox(
		UShapePathComponent* PathComponent,
		bool bLocalSpace = true);

	/**
	 * Computes a bounding box that encloses every spline and PCG bounds-provider component on the actor.
	 *
	 * Samples all USplineComponent instances and combines their bounds with the PCG Marker and
	 * PCG Volume Components on the actor (ComputePCGComponentBounds) and actor-relative boxes
	 * returned by any other components implementing PCGBoundsProvider.
	 *
	 * @param Actor                  The actor whose spline components are measured.
	 * @param bLocalSpace            When true each spline is measured in its own local space
	 *                               before accumulation; when false world-space coordinates
	 *                               are used throughout.
	 * @param SampleSubdivisionCount Number of extra sample positions per segment (0 = control
	 *                               points only). Forwarded to ComputeSplineBoundingBox.
	 * @return                       A box that encloses all spline components on the actor.
	 *                               Returns an empty (invalid) FBox if Actor is null or has
	 *                               no spline components.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "PCGUtils|Spline",
		meta = (Keywords = "spline bounds bounding box AABB actor"))
	static FBox ComputeActorPCGBoundingBox(
		const AActor* Actor,
		bool bLocalSpace = true,
		int32 SampleSubdivisionCount = 1);

	/**
	 * The bounds of one PCG Marker or PCG Volume Component, in the space of RelativeTo (normally the component's
	 * owner). Corners are transformed one by one, so rotation and non-uniform scale anywhere in the attachment
	 * chain are honoured. Returns false, with OutBounds invalid, for any other component, for a volume reading its
	 * owner's brush (Owner Volume), or when either argument is null.
	 */
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "PCGUtils|Bounds",
		meta = (Keywords = "marker volume bounds bounding box AABB actor"))
	static bool ComputePCGComponentBounds(
		const USceneComponent* Component,
		const AActor* RelativeTo,
		FBox& OutBounds);
};

/** Conversions between authored path points and PCG spline data, used by the Get nodes that apply modifier stacks. */
struct PCGKITCHENCOMPONENTS_API FPCGUtilsComponentPathHelpers
{
	/**
	 * Spline data from path points. bIsLocalSpace: the points are relative to LocalToWorld. Linear paths get linear
	 * control points; curved ones keep their tangents (or auto tangents where none are given).
	 */
	static UPCGSplineData* MakeSpline(FPCGContext* PCGContext, const TArray<FPCGPathPoint>& Points, bool bIsLocalSpace,
		const FTransform& LocalToWorld, bool bIsLinearPath, bool bIsClosed);

	/** A spline's control points as world-space path points (transform, tangents). */
	static TArray<FPCGPathPoint> SplineToPathPoints(const UPCGSplineData* Spline);
};
