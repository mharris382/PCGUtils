// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGPrimitiveBuilderTypes.generated.h"

/** How a sphere primitive is tessellated. Used by Builder | Sphere (and the withdrawn Create Primitive's Sphere). */
UENUM()
enum class EPCGUtilsSphereTopology : uint8
{
	/** Latitude/longitude rings (UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSphereLatLong). */
	LatLong,
	/** A subdivided cube pushed out to the sphere (UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendSphereBox). */
	Box
};
