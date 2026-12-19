// Copyright Max Harris

#include "Target/PCGUtilsPainterPreparedOperation.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPainterTarget"

FPCGUtilsPainterPreparedOperation::FPCGUtilsPainterPreparedOperation(
	const UPCGDynamicMeshData* InMeshData,
	const UE::Geometry::FDynamicMesh3& InMesh,
	const FTransform& InLocalToWorld,
	int32 InDataSetIndex,
	int32 InDataSetCount,
	bool bInIsNativeDynMeshTarget)
	: PainterContext(InMeshData, InMesh, InLocalToWorld, InDataSetIndex, InDataSetCount, bInIsNativeDynMeshTarget)
	, SampleBuilder(InMesh, InLocalToWorld)
{
}

bool FPCGUtilsPainterPreparedOperation::Prepare(const UPCGUtilsDynMeshPainterFactoryData* Painter, FPCGContext* Context)
{
	Operation.Reset();
	if (!Painter)
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter", "Painter execution was given no Painter."), Context);
		return false;
	}

	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Created = Painter->CreateOperation(Context);
	if (!Created || !Created->Initialize(PainterContext))
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("PainterInitFailed", "The Painter could not initialize against this target's canonical mesh."),
			Context);
		return false;
	}

	// One-off mesh-wide preparation (connected components, selector evaluation, ...) before any Evaluate().
	if (!Created->Prepare(PainterContext))
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("PainterPrepareFailed", "The Painter could not complete its preparation pass against this target's canonical mesh."),
			Context);
		return false;
	}

	Operation = MoveTemp(Created);
	return true;
}

FPCGUtilsDynMeshPainterValue FPCGUtilsPainterPreparedOperation::Evaluate(int32 VertexID) const
{
	check(Operation);
	return Operation->Evaluate(SampleBuilder.MakeSample(VertexID));
}

FPCGUtilsDynMeshPainterValue FPCGUtilsPainterPreparedOperation::Evaluate(int32 VertexID, int32 TriangleID) const
{
	check(Operation);
	FPCGUtilsDynMeshPainterSample Sample = SampleBuilder.MakeSample(VertexID);
	Sample.TriangleID = TriangleID;
	return Operation->Evaluate(Sample);
}

bool FPCGUtilsPainterPreparedOperation::UsesTriangles() const
{
	check(Operation);
	return Operation->UsesTriangles();
}

EPCGUtilsDynMeshPainterValueType FPCGUtilsPainterPreparedOperation::GetOutputType() const
{
	check(Operation);
	return Operation->GetOutputType();
}

#undef LOCTEXT_NAMESPACE
