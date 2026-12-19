// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Target/PCGUtilsPainterSampling.h"

class UPCGDynamicMeshData;
class UPCGUtilsDynMeshPainterFactoryData;
struct FPCGContext;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * One Painter graph bound to one mesh: the operation lifecycle (CreateOperation -> Initialize -> Prepare) plus the
 * shared sample definition, kept together so a consumer can then evaluate any vertex it likes.
 *
 * The shared traversal (PCGUtilsPainter::EvaluatePainterGraph) walks every vertex with one of these; a consumer that
 * needs values for a few vertices only (the DynMesh vertex value modifier) uses it directly. It owns the evaluation
 * context the operation keeps a pointer to, so it must not be copied or moved once prepared, and the mesh must stay
 * alive and unmodified until it is destroyed. Evaluate is const and safe for concurrent calls after Prepare.
 */
class PCGKITCHENPAINTER_API FPCGUtilsPainterPreparedOperation
{
public:
	FPCGUtilsPainterPreparedOperation(
		const UPCGDynamicMeshData* InMeshData,
		const UE::Geometry::FDynamicMesh3& InMesh,
		const FTransform& InLocalToWorld,
		int32 InDataSetIndex = 0,
		int32 InDataSetCount = 1,
		bool bInIsNativeDynMeshTarget = true);

	FPCGUtilsPainterPreparedOperation(const FPCGUtilsPainterPreparedOperation&) = delete;
	FPCGUtilsPainterPreparedOperation& operator=(const FPCGUtilsPainterPreparedOperation&) = delete;

	/**
	 * Creates, initializes and prepares Painter's operation against the mesh. Returns false after logging on the graph
	 * ("The Painter could not initialize ..." / "... complete its preparation pass ...") when either step fails.
	 */
	bool Prepare(const UPCGUtilsDynMeshPainterFactoryData* Painter, FPCGContext* Context);

	/** The raw Painter result at VertexID. Only valid after Prepare returned true. */
	FPCGUtilsDynMeshPainterValue Evaluate(int32 VertexID) const;

	/** The raw Painter result at VertexID's corner of TriangleID. Differs from Evaluate(VertexID) only when UsesTriangles(). */
	FPCGUtilsDynMeshPainterValue Evaluate(int32 VertexID, int32 TriangleID) const;

	/** Whether the Painter can give one vertex different values in different triangles. Only valid after Prepare. */
	bool UsesTriangles() const;

	EPCGUtilsDynMeshPainterValueType GetOutputType() const;

private:
	FPCGUtilsDynMeshPainterEvaluationContext PainterContext;
	FPCGUtilsPainterSampleBuilder SampleBuilder;
	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation;
};
