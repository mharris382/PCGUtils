// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshProcessOperation.h"

#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"

namespace PCGUtilsDynMeshProcess
{
	UE::Geometry::EGeometryElementType ToGeometryElementType(
		EPCGUtilsDynMeshSelectionElementType Domain)
	{
		switch (Domain)
		{
		case EPCGUtilsDynMeshSelectionElementType::Vertex:
			return UE::Geometry::EGeometryElementType::Vertex;
		case EPCGUtilsDynMeshSelectionElementType::Edge:
			return UE::Geometry::EGeometryElementType::Edge;
		case EPCGUtilsDynMeshSelectionElementType::Triangle:
		default:
			return UE::Geometry::EGeometryElementType::Face;
		}
	}
}

FTransform FPCGUtilsDynMeshProcessInvocation::ResolveSpaceFrame(
	EPCGUtilsDynMeshTransformSpace Space, const UE::Geometry::FDynamicMesh3* BoundsMesh) const
{
	switch (Space)
	{
	case EPCGUtilsDynMeshTransformSpace::World:
		return Context
			? PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, MeshData, true).Inverse()
			: FTransform::Identity;

	case EPCGUtilsDynMeshTransformSpace::BuilderLocal:
		if (bHasBuilderFrame)
		{
			return BuilderFrame;
		}
		[[fallthrough]];

	case EPCGUtilsDynMeshTransformSpace::DynMeshLocal:
		return BoundsMesh
			? PCGUtilsDynMeshSpaceHelpers::BoundsCentreFrame(BoundsMesh)
			: PCGUtilsDynMeshSpaceHelpers::BoundsCentreFrame(MeshData);

	case EPCGUtilsDynMeshTransformSpace::ActorLocal:
	default:
		return FTransform::Identity;
	}
}
