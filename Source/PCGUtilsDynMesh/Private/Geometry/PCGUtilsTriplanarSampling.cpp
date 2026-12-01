// Copyright Max Harris

#include "Geometry/PCGUtilsTriplanarSampling.h"

namespace PCGUtilsTriplanar
{
	FVector2d ProjectAlongAxis(const FVector3d& Position, int32 Axis, const FPCGUtilsTriplanarParams& Params)
	{
		auto SafeDivide = [](double Value, double Size) { return FMath::IsNearlyZero(Size) ? 0.0 : Value / Size; };
		FVector2d UV;
		switch (Axis)
		{
		case 0:
			UV = FVector2d(SafeDivide(Position.Y, Params.Size.Y), SafeDivide(-Position.Z, Params.Size.Z));
			break;
		case 1:
			UV = FVector2d(SafeDivide(Position.X, Params.Size.X), SafeDivide(-Position.Z, Params.Size.Z));
			break;
		default:
			UV = FVector2d(SafeDivide(Position.X, Params.Size.X), SafeDivide(Position.Y, Params.Size.Y));
			break;
		}
		return UV + Params.Offset;
	}

	void ComputeWeights(const FVector3d& Normal, double Sharpness, double OutWeights[3])
	{
		const double Exponent = FMath::Max(Sharpness, UE_SMALL_NUMBER);
		double Sum = 0.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutWeights[Axis] = FMath::Pow(FMath::Abs(Normal[Axis]), Exponent);
			Sum += OutWeights[Axis];
		}
		if (Sum <= UE_DOUBLE_SMALL_NUMBER)
		{
			OutWeights[0] = OutWeights[1] = OutWeights[2] = 1.0 / 3.0;
			return;
		}
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			OutWeights[Axis] /= Sum;
		}
	}

	FPCGUtilsTriplanarProjection ComputeProjection(const FVector3d& Position, const FVector3d& Normal, const FPCGUtilsTriplanarParams& Params)
	{
		FPCGUtilsTriplanarProjection Result;
		ComputeWeights(Normal, Params.Sharpness, Result.Weight);
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Result.UV[Axis] = ProjectAlongAxis(Position, Axis, Params);
		}
		return Result;
	}
}
