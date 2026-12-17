// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"

/**
 * Triplanar and planar projection maths, free of PCG and of any texture type.
 *
 * A triplanar sample projects a texture along each of the three axes and blends the three samples by how much the
 * surface faces each axis, the way the material function World Aligned Texture does. Nothing here knows what a
 * texture is: the caller passes a callable `UV -> FVector4f` (or anything convertible to it), so the same code
 * serves DynMesh | Displace today and a future "bake triplanar to vertex colour / texture" node later.
 *
 * Projection planes and UV orientation (identical for every caller, so a bake matches a displacement):
 *   Plane 0, along X (faces +X/-X): UV = ( P.Y, -P.Z) / (Size.Y, Size.Z)
 *   Plane 1, along Y (faces +Y/-Y): UV = ( P.X, -P.Z) / (Size.X, Size.Z)
 *   Plane 2, along Z (faces +Z/-Z): UV = ( P.X,  P.Y) / (Size.X, Size.Y)
 * then UV += Offset. V runs down (-Z) on the two side planes, so an image reads upright on walls; the two
 * opposite faces of one axis share one projection (the far side is mirrored), as in World Aligned Texture.
 *
 * Blend weights: w_i = |N_i|^Sharpness, normalized to sum to 1. A face pointing straight along an axis takes only
 * that axis's sample; at 45 degrees between two axes the two samples are averaged whatever the sharpness. A zero
 * normal gives each plane one third.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsTriplanarParams
{
	/** World (or mesh) units covered by one repeat of the texture, per axis. Components must be non-zero. */
	FVector3d Size = FVector3d(100.0, 100.0, 100.0);

	/** Added to every projected UV after the division by Size, in texture repeats. */
	FVector2d Offset = FVector2d::ZeroVector;

	/** Blend exponent on the normal's components. 1 is a soft blend; larger values narrow the blend zones. Must be > 0. */
	double Sharpness = 4.0;
};

/** The three projected UVs of one position and their normalized blend weights. Index = axis (0 X, 1 Y, 2 Z). */
struct PCGKITCHENDYNMESH_API FPCGUtilsTriplanarProjection
{
	FVector2d UV[3];
	double Weight[3] = {0.0, 0.0, 0.0};
};

namespace PCGUtilsTriplanar
{
	/** UV of Position projected along one axis (0 X, 1 Y, 2 Z), using the plane conventions above. */
	PCGKITCHENDYNMESH_API FVector2d ProjectAlongAxis(const FVector3d& Position, int32 Axis, const FPCGUtilsTriplanarParams& Params);

	/** Blend weights for a normal (need not be unit length). Sum to 1. */
	PCGKITCHENDYNMESH_API void ComputeWeights(const FVector3d& Normal, double Sharpness, double OutWeights[3]);

	/** The three UVs and weights for one surface point. */
	PCGKITCHENDYNMESH_API FPCGUtilsTriplanarProjection ComputeProjection(
		const FVector3d& Position, const FVector3d& Normal, const FPCGUtilsTriplanarParams& Params);

	/**
	 * Blended triplanar sample. SampleFn is called once per plane whose weight is above zero (at most three times),
	 * with that plane's UV, and must return something convertible to FVector4f (FLinearColor and FVector4f both are).
	 */
	template <typename SampleFnType>
	FVector4f Sample(const FVector3d& Position, const FVector3d& Normal, const FPCGUtilsTriplanarParams& Params, SampleFnType&& SampleFn)
	{
		const FPCGUtilsTriplanarProjection Projection = ComputeProjection(Position, Normal, Params);
		FVector4f Result(0.0f, 0.0f, 0.0f, 0.0f);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (Projection.Weight[Axis] > 0.0)
			{
				const FVector4f Value(SampleFn(Projection.UV[Axis]));
				Result += Value * static_cast<float>(Projection.Weight[Axis]);
			}
		}
		return Result;
	}

	/** Single-plane sample along Axis: SampleFn called once with ProjectAlongAxis's UV. */
	template <typename SampleFnType>
	FVector4f SamplePlanar(const FVector3d& Position, int32 Axis, const FPCGUtilsTriplanarParams& Params, SampleFnType&& SampleFn)
	{
		return FVector4f(SampleFn(ProjectAlongAxis(Position, Axis, Params)));
	}
}
