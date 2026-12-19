// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Selectors/PCGUtilsPlanePointSelector.h"

#include "PCGSelectorByPlane.generated.h"

namespace PCGSelectorByPlanePins
{
	inline const FName PlanesLabel = TEXT("Planes");
}

/**
 * Selector | By Plane: selects what meets a plane, or the slab between two parallel planes, and optionally only what
 * meets it within a range of angles. Unlike the other Selector | nodes its Domain starts on Mesh (edges), with edges
 * and triangles shown as their vertices, so the test is exact and the angle can be read.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Plane Planar Intersect Intersection Slice Cut Between Slab Angle Edge Edges Loop Ring DynMesh elements with"))
class PCGKITCHENSELECTORS_API UPCGSelectorByPlaneSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
	UPCGSelectorByPlaneSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorByPlane"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** A point the plane passes through, in world space. Not used while the Planes pin has points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Plane", meta=(PCG_Overridable))
	FVector Origin = FVector::ZeroVector;

	/** The direction the plane faces, in world space. Not used while the Planes pin has points (a point's plane faces along its Z axis). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Plane", meta=(PCG_Overridable))
	FVector Normal = FVector::ZAxisVector;

	/** 0: one plane. Above 0: a second, parallel plane this far from the first, and the selector tests the slab between them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Plane", meta=(PCG_Overridable, ClampMin="0"))
	double Thickness = 0.0;

	/** Where the slab sits across the plane: -1 the second plane is Thickness below it, 0 the two are centred on it, 1 the second plane is Thickness above it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Plane",
		meta=(PCG_Overridable, ClampMin="-1", ClampMax="1", EditCondition="Thickness > 0", EditConditionHides))
	double Slide = 0.0;

	/**
	 * What of an element must be in the slab. Any Part: the element reaches it (for one plane, the element crosses or
	 * touches the plane). Fully Inside: all of it lies between the two planes. Center: the middle of its points does.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsSelectorContainment Containment = EPCGUtilsSelectorContainment::AnyPart;

	/**
	 * Any Part only. On: an element that only touches the plane or slab from outside (an edge that ends on the plane)
	 * is not selected; it must pass through. Use it when the plane sits exactly on a row of vertices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Containment == EPCGUtilsSelectorContainment::AnyPart", EditConditionHides))
	bool bExcludeTouching = false;

	/** How close to a plane counts as on it, in world units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable, ClampMin="0"))
	double Tolerance = 0.001;

	/**
	 * Also test the angle at which the element meets the plane. Mesh edges and triangles only, shown as Vertices. An
	 * edge's angle is between the edge and the plane: 0 lies along it, 90 goes straight through. A triangle's is
	 * between the triangle and the plane: 0 parallel, 90 square to it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Angle", meta=(PCG_Overridable))
	bool bCompareAngle = false;

	/** The smallest angle selected, 0 to 90 degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Angle",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="90", EditCondition="bCompareAngle", EditConditionHides))
	double MinAngle = 45.0;

	/** The largest angle selected, 0 to 90 degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Angle",
		meta=(PCG_Overridable, ClampMin="0", ClampMax="90", EditCondition="bCompareAngle", EditConditionHides))
	double MaxAngle = 90.0;

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
