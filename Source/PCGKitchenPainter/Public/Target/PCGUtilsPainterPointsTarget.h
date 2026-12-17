// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Target/PCGUtilsPainterTarget.h"

class UPCGBasePointData;
class UPCGDynamicMeshData;
struct FPCGContext;

/**
 * Painter target for point data (Point | Paint). The canonical mesh holds one vertex per sample and no
 * triangles: vertex ID = point index, vertex position = the sample position the caller resolved for that point
 * (its pivot or a point of its bounds), vertex normal = the point's up axis.
 *
 * Point data is world space, so the canonical mesh is too and `GetLocalToWorld()` is identity: a Painter sample's
 * LocalPosition and WorldPosition are the same world position, and Local / World coordinate-space options on a
 * Painter give the same result.
 *
 * The canonical mesh lives inside a transient `UPCGDynamicMeshData` whose @Data domain is a copy of the point
 * data's @Data domain, so `@Data` input shorthands on Painters (Painter | Constant, Painter | Blur Radius) read
 * the point data's own values. `IsNativeDynMeshTarget()` is false, so Painter by Vertex ID rejects it; Painters
 * that need triangles reject a non-native target that has none.
 *
 * Commit is a no-op: the consumer reads the values through `PCGUtilsPainter::EvaluatePainterGraph` and writes
 * them to the points itself.
 */
struct PCGKITCHENPAINTER_API FPCGUtilsPainterPointsTarget final : public FPCGUtilsPainterTarget
{
	/**
	 * @param SamplePositions  World-space sample position per point, indexed by point.
	 * @param SampleNormals    World-space sample normal per point (unit length), indexed by point.
	 */
	FPCGUtilsPainterPointsTarget(
		FPCGContext* Context,
		const UPCGBasePointData* PointData,
		TConstArrayView<FVector> SamplePositions,
		TConstArrayView<FVector> SampleNormals,
		int32 InDataSetIndex = 0,
		int32 InDataSetCount = 1);

	virtual bool IsValid() const override { return CanonicalMesh != nullptr; }
	virtual UE::Geometry::FDynamicMesh3* GetCanonicalMesh() override { return CanonicalMesh; }
	virtual const UPCGDynamicMeshData* GetCanonicalMeshData() const override { return MeshData; }
	virtual bool IsNativeDynMeshTarget() const override { return false; }
	virtual FTransform GetLocalToWorld() const override { return FTransform::Identity; }
	virtual int32 GetDataSetIndex() const override { return DataSetIndex; }
	virtual int32 GetDataSetCount() const override { return DataSetCount; }
	virtual bool Commit(FPCGContext* Context) override { return true; }

private:
	UPCGDynamicMeshData* MeshData = nullptr;
	UE::Geometry::FDynamicMesh3* CanonicalMesh = nullptr;
	int32 DataSetIndex = 0;
	int32 DataSetCount = 1;
};
