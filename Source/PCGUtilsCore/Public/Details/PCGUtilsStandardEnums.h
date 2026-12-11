// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsStandardEnums.generated.h"

/**
 * Shared choices used by several PCGUtils nodes, so the same concept has one type, one set of names and one tooltip
 * everywhere. Saved by name: new values may be added, existing names must stay.
 */

/**
 * Which part of a point a distance is measured to. Same choices and values as PCGEx's distance Target method
 * (deliberately not BlueprintType, to stay out of the way of the PCGEx enum in Blueprint menus).
 */
UENUM()
enum class EPCGUtilsDistanceShape : uint8
{
	Center UMETA(DisplayName="Center", ToolTip="The point's location."),
	SphereBounds UMETA(DisplayName="Sphere Bounds", ToolTip="A sphere at the point's location whose radius is the length of its scaled extents."),
	BoxBounds UMETA(DisplayName="Box Bounds", ToolTip="The point's oriented bounds box.")
};

/** How a distance is measured. Same choices and values as PCGEx's distance Type (not BlueprintType, as above). */
UENUM()
enum class EPCGUtilsDistanceMetric : uint8
{
	Euclidean UMETA(DisplayName="Euclidean", ToolTip="Straight-line distance: round shapes."),
	Manhattan UMETA(DisplayName="Manhattan", ToolTip="Sum of the X, Y and Z differences: diamond (octahedron) shapes."),
	Chebyshev UMETA(DisplayName="Chebyshev", ToolTip="Largest of the X, Y and Z differences: square (cube) shapes.")
};

/** How several values that reach the same place become one value. A node may offer only some of these. */
UENUM(BlueprintType)
enum class EPCGUtilsBlendOperator : uint8
{
	Nearest UMETA(DisplayName="Nearest", ToolTip="Only the nearest contributor counts."),
	Max UMETA(DisplayName="Max", ToolTip="Largest value."),
	Min UMETA(DisplayName="Min", ToolTip="Smallest value."),
	Average UMETA(DisplayName="Average", ToolTip="Mean of the values."),
	Add UMETA(DisplayName="Add", ToolTip="Sum of the values."),
	Multiply UMETA(DisplayName="Multiply", ToolTip="Product of the values.")
};

/**
 * How elements a node creates or rebuilds take attributes from the source elements they came from (points of a source
 * path, corners of a source triangle). The owning setting's tooltip says what is inherited.
 */
UENUM(BlueprintType)
enum class EPCGUtilsAttributeInheritance : uint8
{
	Interpolate UMETA(DisplayName="Interpolate", ToolTip="Values that allow interpolation are blended between the source elements either side; everything else comes from the nearer one. Preserves the most."),
	Nearest UMETA(DisplayName="Nearest", ToolTip="Every value comes from the single nearest source element, with no blending. Use this when a float is really an identifier or an index."),
	None UMETA(DisplayName="None", ToolTip="Nothing is inherited: new elements get default values. What the owning node still keeps is stated in its setting's tooltip.")
};

/** One of the three axes X, Y and Z. The owning setting's tooltip says what the axis is used for and in which frame. */
UENUM(BlueprintType)
enum class EPCGUtilsAxis : uint8
{
	X,
	Y,
	Z
};

/** Whether each input path loops back on itself. */
UENUM(BlueprintType)
enum class EPCGUtilsPathClosedMode : uint8
{
	/** Read the Data-domain bool attribute named by the node's closed attribute setting. A path without that attribute is open (the PCGEx convention). */
	FromAttribute UMETA(DisplayName = "From Attribute"),
	/** Treat every input as open. */
	Open,
	/** Treat every input as closed: the last point connects back to the first. */
	Closed
};

namespace PCGUtilsDistance
{
	/** The length of Delta under Metric. */
	inline double MetricLength(EPCGUtilsDistanceMetric Metric, const FVector& Delta)
	{
		switch (Metric)
		{
		case EPCGUtilsDistanceMetric::Manhattan:
			return FMath::Abs(Delta.X) + FMath::Abs(Delta.Y) + FMath::Abs(Delta.Z);
		case EPCGUtilsDistanceMetric::Chebyshev:
			return FMath::Max3(FMath::Abs(Delta.X), FMath::Abs(Delta.Y), FMath::Abs(Delta.Z));
		case EPCGUtilsDistanceMetric::Euclidean:
		default:
			return Delta.Size();
		}
	}
}
