// Copyright Max Harris

#include "Elements/PCGUtilsDynMeshProcessOperation.h"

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
