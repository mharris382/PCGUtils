// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Selectors/PCGUtilsInBoundsPointSelector.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsPlanePointSelector.generated.h"

/** One plane, or the slab between two parallel planes, in the world. */
struct PCGKITCHENSELECTORS_API FPCGUtilsSelectorSlab
{
	FVector Origin = FVector::ZeroVector;
	/** Unit length. */
	FVector Normal = FVector::ZAxisVector;
	/** Signed distances along Normal from Origin: the slab is Min to Max. Equal for a single plane. */
	double Min = 0.0;
	double Max = 0.0;
};

namespace PCGUtilsSelectorPlaneMaths
{
	/**
	 * The slab a plane, a Thickness and a Slide give. Thickness 0 is the plane itself. Slide moves the slab across the
	 * plane: -1 puts it all below (the second plane Thickness below), 0 centres it, 1 puts it all above.
	 */
	PCGKITCHENSELECTORS_API FPCGUtilsSelectorSlab MakeSlab(const FVector& Origin, const FVector& Normal, double Thickness, double Slide);

	/**
	 * The angle, 0 to 90 degrees, at which an element meets a plane, from the points that stand for it. Two points are
	 * an edge: the angle between the edge and the plane (0 lies along it, 90 goes straight through). Three points are
	 * a triangle: the angle between the triangle and the plane (0 parallel, 90 square to it). False for any other
	 * count, or when the points give no direction (a zero-length edge, a triangle with no area).
	 */
	PCGKITCHENSELECTORS_API bool ElementAngle(TConstArrayView<FVector> Positions, const FVector& PlaneNormal, double& OutDegrees);
}

/**
 * The By Plane point selector: selects what meets a plane, or the slab between two parallel planes, and optionally
 * only what meets it within a range of angles. It answers per element, from all the points that stand for the element
 * (an edge as its two vertices is tested as the segment between them), so the match rule is not used.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsPlanePointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	/** Points that each give a plane: through the point, facing along its Z axis. Empty: Origin and Normal are used. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PlanePoints;

	UPROPERTY()
	FVector Origin = FVector::ZeroVector;

	UPROPERTY()
	FVector Normal = FVector::ZAxisVector;

	UPROPERTY()
	double Thickness = 0.0;

	UPROPERTY()
	double Slide = 0.0;

	/** Center: the middle of the element's points. Any Part: the element reaches the slab. Fully Inside: all of it is in the slab. */
	UPROPERTY()
	EPCGUtilsSelectorContainment Containment = EPCGUtilsSelectorContainment::AnyPart;

	/** Any Part only: an element that only touches the slab from outside is not selected. */
	UPROPERTY()
	bool bExcludeTouching = false;

	/** How close to a slab face counts as on it, in world units. */
	UPROPERTY()
	double Tolerance = 0.001;

	UPROPERTY()
	bool bCompareAngle = false;

	UPROPERTY()
	double MinAngle = 0.0;

	UPROPERTY()
	double MaxAngle = 90.0;

	virtual bool Prepare(FPCGContext* InContext) override;
	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;
	virtual bool SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const override;

	/** The slabs Prepare made, for tests. */
	const TArray<FPCGUtilsSelectorSlab>& GetSlabs() const { return Slabs; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

private:
	/** Whether the element whose points are Points[First .. First + Num) meets any slab. */
	bool TestElement(const FPCGUtilsElementPoints& Points, int32 First, int32 Num, bool& bOutAngleUnknown) const;

	/** Set by Prepare, never changed after. */
	TArray<FPCGUtilsSelectorSlab> Slabs;
};
