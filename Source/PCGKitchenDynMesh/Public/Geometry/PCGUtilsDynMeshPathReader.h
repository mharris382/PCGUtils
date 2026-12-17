// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Geometry/PCGUtilsDynMeshPathSweep.h"

class UPCGData;

/**
 * Reads PCG path data into a sweep path (PCGUtilsDynMeshPathSweep::FPath): point data whose points are in path order,
 * or spline data. Shared by every node that sweeps along a path (DynMesh | Extrude Along Path, Fracture | Path), so
 * they agree on what a path is.
 *
 * Point data: position, rotation and scale (Y, Z as the cross-section's width and height) come from each point; the
 * path is closed when the @Data Boolean named ClosedAttributeName is true; tangents are derived from the points
 * (Catmull-Rom) unless bReadPointTangents is on. Spline data: closed as the spline says, tangents from the spline,
 * with straight tangents on Linear and Constant points.
 */
namespace PCGUtilsDynMeshPathReader
{
	struct FOptions
	{
		/** Optional @Data Boolean on point-data paths ("IsClosed" or "@Data.IsClosed"). None: point paths are open. */
		FName ClosedAttributeName = NAME_None;
		/** Read each point's tangents from the two Vector point attributes below instead of deriving them. */
		bool bReadPointTangents = false;
		FName ArriveTangentAttributeName = NAME_None;
		FName LeaveTangentAttributeName = NAME_None;
	};

	/** Drops a leading "@Data." from an attribute name. */
	PCGKITCHENDYNMESH_API FName StripDataPrefix(FName Name);

	/**
	 * Reads an optional @Data Boolean. True and the value when present. False with OutError set when present but not
	 * readable as a Boolean; false with no error when absent.
	 */
	PCGKITCHENDYNMESH_API bool ReadOptionalDataBool(const UPCGData* Data, FName AttributeName, bool& OutValue, FText& OutError);

	/**
	 * Reads Data into OutPath, in the space of ToLocal's actor (positions and directions are inverse-transformed by
	 * ActorTransform; pass identity to keep world space). PathIndex names the input in messages. False with the exact
	 * reason in OutError: not a path, an unreadable closed flag, a missing or mistyped tangent attribute.
	 */
	PCGKITCHENDYNMESH_API bool ReadPath(const UPCGData* Data, const FOptions& Options, const FTransform& ActorTransform,
		int32 PathIndex, PCGUtilsDynMeshPathSweep::FPath& OutPath, FText& OutError);
}
