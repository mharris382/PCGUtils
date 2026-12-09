// Copyright Max Harris

#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"

#include "Data/PCGDynamicMeshData.h"
#include "Geometry/PCGUtilsDynMeshFaceAngles.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshFaceAngleSelection"

namespace
{
	class FFaceAngleSelectionOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		FFaceAngleSelectionOperation(const FPCGUtilsDynMeshDotComparison& InComparison, EPCGUtilsDynMeshEdgeFold InFold)
			: Comparison(InComparison), Fold(InFold) {}
		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& Evaluation) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(Evaluation)) { return false; }
			FText Error;
			if (!PCGUtilsDynMeshFaceAngles::ResolveComparison(Comparison, Evaluation.MeshData, ThresholdDot, Error))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ThresholdError", "Select By Face Angle: {0}"), Error), Context);
				return false;
			}
			return true;
		}
		virtual bool TestElement(int32 EdgeID) const override
		{
			if (!PCGUtilsDynMeshFaceAngles::TestEdge(SelectionContext->Mesh, EdgeID, Comparison, ThresholdDot)) { return false; }
			if (Fold == EPCGUtilsDynMeshEdgeFold::Any) { return true; }
			const int32 EdgeFold = PCGUtilsDynMeshFaceAngles::ClassifyFold(SelectionContext->Mesh, EdgeID);
			return Fold == EPCGUtilsDynMeshEdgeFold::Convex ? EdgeFold > 0 : EdgeFold < 0;
		}
	private:
		FPCGUtilsDynMeshDotComparison Comparison;
		EPCGUtilsDynMeshEdgeFold Fold = EPCGUtilsDynMeshEdgeFold::Any;
		double ThresholdDot = 1.0;
	};
}

UPCGDynMeshFaceAngleSelectionFactoryData::UPCGDynMeshFaceAngleSelectionFactoryData()
	: Comparison(PCGUtilsDynMeshFaceAngles::MakeDefaultComparison()) {}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshFaceAngleSelectionFactoryData::CreateNativeOperationInternal() const
{ return MakeShared<FFaceAngleSelectionOperation>(Comparison, Fold); }

void UPCGDynMeshFaceAngleSelectionFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		Comparison.AddToCrc(Ar);
		uint8 LocalFold = static_cast<uint8>(Fold);
		Ar << LocalFold;
	}
}

UPCGDynMeshFaceAngleSelectionSettings::UPCGDynMeshFaceAngleSelectionSettings()
	: Comparison(PCGUtilsDynMeshFaceAngles::MakeDefaultComparison())
{
	SelectionElementType = EPCGUtilsDynMeshSelectionElementType::Edge;
}

#if WITH_EDITOR
FText UPCGDynMeshFaceAngleSelectionSettings::GetUndecoratedNodeTitle() const
{ return LOCTEXT("Title", "Select | By Face Angle"); }

FText UPCGDynMeshFaceAngleSelectionSettings::GetNodeTooltipText() const
{ return LOCTEXT("Tooltip", "Selects edges by comparing the geometric normals of their two adjacent faces, using the same comparison and preview as Select By Normal. The default keeps unsigned face-normal differences of at least 45 degrees; Fold keeps only ridges (Convex) or only valleys (Concave). Excludes boundary edges and degenerate faces. Supports reusable Selector and materialized Selection modes, with automatic vertex/face conversion."); }
#endif

UPCGUtilsDynMeshFactoryData* UPCGDynMeshFaceAngleSelectionSettings::CreateFactory(FPCGContext* Context, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	auto* Factory = InFactory ? Cast<UPCGDynMeshFaceAngleSelectionFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>(Context);
	if (!Factory) { return nullptr; }
	Factory->Comparison = Comparison;
	Factory->Fold = Fold;
	Factory->Priority = Priority;
	return Super::CreateFactory(Context, Factory);
}

#undef LOCTEXT_NAMESPACE
