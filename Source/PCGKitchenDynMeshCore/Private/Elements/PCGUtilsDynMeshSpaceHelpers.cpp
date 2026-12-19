#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshTransforms.h"
#include "GameFramework/Actor.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshSpaceHelpers"

namespace PCGUtilsDynMeshSpaceHelpers
{
	FTransform ResolveMeshActorTransform(FPCGContext* Context, const UPCGDynamicMeshData* MeshData, bool bConvertToLocalSpace)
	{
		if (!bConvertToLocalSpace)
		{
			return FTransform::Identity;
		}

		if (const AActor* TargetActor = Context->GetTargetActor(MeshData))
		{
			return TargetActor->GetActorTransform();
		}

		PCGLog::LogWarningOnGraph(LOCTEXT("MissingTargetActor",
			"Could not resolve a PCG target actor for coordinate-space conversion; treating the input as already being in the Dynamic Mesh's coordinate space."), Context);
		return FTransform::Identity;
	}
	void TransformMeshBetweenSpaces(UE::Geometry::FDynamicMesh3& Mesh,
		const FTransform& SourceToWorld, const FTransform& DestinationToWorld)
	{
		const UE::Geometry::FTransformSRT3d Source(SourceToWorld);
		const UE::Geometry::FTransformSRT3d Destination(DestinationToWorld);
		MeshTransforms::ApplyTransform(Mesh,
			[&](const FVector3d& Position) { return Destination.InverseTransformPosition(Source.TransformPosition(Position)); },
			[&](const FVector3f& Normal) { return FVector3f(Destination.InverseTransformNormal(Source.TransformNormal(FVector3d(Normal)))); },
			[&](const FVector3f& Tangent) { return FVector3f(Destination.InverseTransformVector(Source.TransformVector(FVector3d(Tangent)))).GetSafeNormal(); });
		if ((Source.GetDeterminant() < 0) != (Destination.GetDeterminant() < 0))
		{
			Mesh.ReverseOrientation(false);
		}
	}

	FVector TransformNormalToWorld(const FTransform& MeshToWorld, const FVector& Normal)
	{
		return FVector(UE::Geometry::FTransformSRT3d(MeshToWorld).TransformNormal(FVector3d(Normal))).GetSafeNormal();
	}

	FTransform TransformSurfaceFrameToWorld(const FTransform& MeshToWorld,
		const FVector& Position, const FVector& Normal, const FVector& Tangent)
	{
		FVector OutputNormal = TransformNormalToWorld(MeshToWorld, Normal);
		if (OutputNormal.ContainsNaN() || !OutputNormal.Normalize())
		{
			OutputNormal = FVector::ZAxisVector;
		}
		FQuat Rotation = FRotationMatrix::MakeFromZ(OutputNormal).ToQuat();
		if (!Tangent.ContainsNaN())
		{
			FVector OutputTangent = MeshToWorld.TransformVector(Tangent);
			OutputTangent -= OutputNormal * FVector::DotProduct(OutputTangent, OutputNormal);
			if (OutputTangent.Normalize())
			{
				Rotation = FRotationMatrix::MakeFromZX(OutputNormal, OutputTangent).ToQuat();
			}
		}
		return FTransform(Rotation, MeshToWorld.TransformPosition(Position), FVector::OneVector);
	}

	FTransform BoundsCentreFrame(const UE::Geometry::FDynamicMesh3* Mesh)
	{
		return Mesh && Mesh->VertexCount() > 0 ? FTransform(FVector(Mesh->GetBounds().Center())) : FTransform::Identity;
	}

	FTransform BoundsCentreFrame(const UPCGDynamicMeshData* MeshData)
	{
		const UDynamicMesh* MeshObject = MeshData ? MeshData->GetDynamicMesh() : nullptr;
		return BoundsCentreFrame(MeshObject ? MeshObject->GetMeshPtr() : nullptr);
	}

	FBox ComputeBoundsInFrame(const UE::Geometry::FDynamicMesh3& Mesh, const FTransform& Frame)
	{
		FBox Bounds(ForceInit);
		const bool bIdentity = Frame.Equals(FTransform::Identity, 0.0);
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const FVector Position(Mesh.GetVertex(VertexID));
			Bounds += bIdentity ? Position : Frame.InverseTransformPosition(Position);
		}
		return Bounds;
	}

	FVector AxisNormalOutOfFrame(const FTransform& Frame, const FVector& AxisNormalInFrame)
	{
		const FVector Scale = Frame.GetScale3D();
		const FVector Signs(Scale.X < 0.0 ? -1.0 : 1.0, Scale.Y < 0.0 ? -1.0 : 1.0, Scale.Z < 0.0 ? -1.0 : 1.0);
		return Frame.GetRotation().RotateVector(AxisNormalInFrame * Signs).GetSafeNormal();
	}

	double BoundsAnchorCoordinate(const FBox& Bounds, int32 Axis, EPCGUtilsJustifyFrom Anchor, double CustomValue)
	{
		if (!Bounds.IsValid)
		{
			return 0.0;
		}
		const int32 Index = FMath::Clamp(Axis, 0, 2);
		const double Min = Bounds.Min[Index];
		const double Max = Bounds.Max[Index];
		switch (Anchor)
		{
		case EPCGUtilsJustifyFrom::Min: return Min;
		case EPCGUtilsJustifyFrom::Max: return Max;
		case EPCGUtilsJustifyFrom::Pivot: return 0.0;
		case EPCGUtilsJustifyFrom::Custom: return FMath::Lerp(Min, Max, CustomValue);
		default: return 0.5 * (Min + Max);
		}
	}

}

#undef LOCTEXT_NAMESPACE
