// Copyright Max Harris

#include "Target/PCGUtilsPainterTarget.h"

#include "PCGUtilsPainter.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsDynMeshAttributeHelpers.h"
#include "Target/PCGUtilsPainterPreparedOperation.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPainterTarget"

namespace PCGUtilsPainter
{
	bool EvaluatePainterGraph(
		FPCGUtilsPainterTarget& Target,
		const UPCGUtilsDynMeshPainterFactoryData* Painter,
		const TSet<int32>* SelectedVertexIDs,
		FPCGContext* Context,
		TFunctionRef<void(int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)> OnValue)
	{
		using namespace UE::Geometry;

		if (!Painter)
		{
			PCGLog::LogErrorOnGraph(LOCTEXT("NoPainter", "Painter execution was given no Painter."), Context);
			return false;
		}

		FDynamicMesh3* Mesh = Target.IsValid() ? Target.GetCanonicalMesh() : nullptr;
		if (!Mesh)
		{
			PCGLog::LogErrorOnGraph(
				LOCTEXT("NoCanonicalMesh", "Painter execution has no canonical mesh for its target."), Context);
			return false;
		}

		// One context construction for every target type: the canonical mesh is always available, and so is a
		// UPCGDynamicMeshData view of it. `bIsNativeDynMeshTarget` is the only thing that varies — Painter by
		// Vertex ID rejects a target where it is false. The lifecycle (create, Initialize, Prepare) and the shared
		// sample definition live in FPCGUtilsPainterPreparedOperation, which the DynMesh vertex value modifier uses too.
		FPCGUtilsPainterPreparedOperation Prepared(
			Target.GetCanonicalMeshData(), *Mesh, Target.GetLocalToWorld(),
			Target.GetDataSetIndex(), Target.GetDataSetCount(), Target.IsNativeDynMeshTarget());
		if (!Prepared.Prepare(Painter, Context))
		{
			return false;
		}

		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			if (SelectedVertexIDs && !SelectedVertexIDs->Contains(VertexID))
			{
				continue;
			}
			OnValue(VertexID, Prepared.Evaluate(VertexID));
		}

		return true;
	}

	bool EvaluatePainterGraphOntoTarget(
		FPCGUtilsPainterTarget& Target,
		const FPCGUtilsPainterGraphEvaluation& Evaluation,
		FPCGContext* Context)
	{
		using namespace UE::Geometry;

		// The overlay is ensured before the Painter initializes, as it always was. A missing Painter or mesh is
		// reported by EvaluatePainterGraph below.
		FDynamicMesh3* Mesh = Target.IsValid() ? Target.GetCanonicalMesh() : nullptr;
		FDynamicMeshColorOverlay* ColorOverlay = nullptr;
		if (Mesh && Evaluation.Painter)
		{
			ColorOverlay = PCGUtilsDynMeshAttributeHelpers::EnsurePrimaryColorOverlay(*Mesh, Evaluation.ConstantBaseColor);
			if (!ColorOverlay)
			{
				PCGLog::LogErrorOnGraph(
					LOCTEXT("NoColorOverlay", "Painter execution could not initialize the primary color overlay."), Context);
				return false;
			}
		}

		const EPCGUtilsDynMeshPainterColorChannel RequestedChannels = Evaluation.WriteChannels;
		return EvaluatePainterGraph(Target, Evaluation.Painter, Evaluation.SelectedVertexIDs, Context,
			[&](int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)
			{
				FVector4f Color = (Evaluation.BaseColorSource == EPCGUtilsPainterBaseColorSource::CanonicalExisting)
					? PCGUtilsDynMeshAttributeHelpers::GetVertexColor(*Mesh, *ColorOverlay, VertexID, Evaluation.ConstantBaseColor)
					: Evaluation.ConstantBaseColor;

				PCGUtilsDynMeshPainters::ResolveValueToColor(Value, RequestedChannels, Color);
				PCGUtilsDynMeshAttributeHelpers::SetVertexColor(*Mesh, *ColorOverlay, VertexID, Color);
			});
	}
}

#undef LOCTEXT_NAMESPACE
