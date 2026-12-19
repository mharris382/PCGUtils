// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshMirrorOp.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Operations/MeshMirror.h"
#include "Operations/MeshPlaneCut.h"

namespace PCGUtilsDynMeshMirrorOp
{
	FVector AxisPlaneNormal(const FTransform& Plane, int32 Axis)
	{
		const EAxis::Type EngineAxis = Axis == 0 ? EAxis::X : (Axis == 1 ? EAxis::Y : EAxis::Z);
		return Plane.ToMatrixNoScale().GetUnitAxis(EngineAxis);
	}

	double AxisPlaneDistance(const FTransform& Plane, int32 Axis, const FVector& Point)
	{
		return FVector::DotProduct(Point - Plane.GetLocation(), AxisPlaneNormal(Plane, Axis));
	}

	FMatrix AxisPlaneReflection(const FTransform& Plane, int32 Axis)
	{
		// Into the plane's frame (no scale: a scaled plane is still a plane), flip the axis, back out.
		const FMatrix PlaneToOuter = Plane.ToMatrixNoScale();
		FVector Flip = FVector::OneVector;
		Flip[FMath::Clamp(Axis, 0, 2)] = -1.0;
		return PlaneToOuter.Inverse() * FScaleMatrix(Flip) * PlaneToOuter;
	}

	void Apply(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<FPCGUtilsDynMeshMirrorPlane> Planes, const FPCGUtilsDynMeshMirrorOptions& Options)
	{
		using namespace UE::Geometry;

		for (const FPCGUtilsDynMeshMirrorPlane& Plane : Planes)
		{
			if (Plane.Normal.IsNearlyZero())
			{
				continue;
			}
			const FVector3d Origin(Plane.Origin);
			FVector3d Normal(Plane.Normal);
			if (Options.bApplyPlaneCut)
			{
				// The cut removes the side the normal points to.
				switch (Options.CutSide)
				{
				case EPCGUtilsDynMeshMirrorCutSide::TowardNormal:
					Normal = -Normal;
					break;
				case EPCGUtilsDynMeshMirrorCutSide::BoundsCentre:
					if (Mesh.VertexCount() > 0 && FVector3d::DotProduct(Mesh.GetBounds().Center() - Origin, Normal) > 0.0)
					{
						Normal = -Normal;
					}
					break;
				case EPCGUtilsDynMeshMirrorCutSide::AwayFromNormal:
				default:
					break;
				}
				FMeshPlaneCut Cutter(&Mesh, Origin, Normal);
				Cutter.PlaneTolerance = Options.PlaneTolerance;
				Cutter.Cut();
			}

			FMeshMirror Mirrorer(&Mesh, Origin, Normal);
			Mirrorer.bWeldAlongPlane = Options.bWeldAlongPlane;
			Mirrorer.bAllowBowtieVertexCreation = false;
			Mirrorer.PlaneTolerance = Options.PlaneTolerance;
			Mirrorer.MirrorAndAppend(nullptr);
		}
	}
}
