// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshInset.h"

#include "Data/PCGDynamicMeshData.h"
#include "Elements/Topology/PCGDynMeshFaceRegion.h"
#include "Operations/InsetMeshRegion.h"
#include "PCGUtilsCustomVersion.h"
#include "PCGUtilsDynMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshInset"

namespace
{
	class FInsetOperation final : public FPCGUtilsDynMeshTopologyOperation
	{
	public:
		FPCGUtilsInputShorthandDouble Distance;
		FGeometryScriptMeshInsetOutsetFacesOptions Options;
		EPCGUtilsDynMeshFaceRegionResult ResultRegion = EPCGUtilsDynMeshFaceRegionResult::Faces;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			if (Distance.IsConstant())
			{
				return FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
			}

			// The operation is shared across inputs and must stay immutable, so the per-input distance is
			// resolved into a local copy that runs this one invocation.
			const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
			double Value = 0.0;
			FText Error;
			if (!Distance.TryReadDataValue(Source, Value, Error, LOCTEXT("DistanceLabel", "Distance"), Invocation.InputIndex))
			{
				PCGLog::LogErrorOnGraph(Error, Invocation.Context);
				return false;
			}
			FInsetOperation Resolved(*this);
			Resolved.Distance.Input = EPCGUtilsInputValueType::Constant;
			Resolved.Options.Distance = static_cast<float>(Value);
			return Resolved.FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
		}

	protected:
		virtual bool Apply(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
			TArray<int32>& OutTriangles) const override
		{
			FPCGUtilsDynMeshTopologyPassResult PassResult;
			const bool bOk = ApplyPass(Mesh, Selection, FPCGUtilsDynMeshTopologyPass(), PassResult);
			OutTriangles = MoveTemp(PassResult.ResultTriangles);
			return bOk;
		}

		virtual bool ApplyPass(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
			const FPCGUtilsDynMeshTopologyPass& Pass, FPCGUtilsDynMeshTopologyPassResult& OutResult) const override
		{
			// The pass amount is computed in double and narrowed once, so one pass at scale 1 is the old float exactly.
			const float PassDistance = Pass.AmountScale == 1.0 ? Options.Distance : static_cast<float>(double(Options.Distance) * Pass.AmountScale);
			for (TArray<int32>& Area : PCGUtilsDynMeshFaceRegion::SplitAreas(Mesh, Selection, Options.AreaMode))
			{
				UE::Geometry::FInsetMeshRegion Inset(&Mesh);
				Inset.Triangles = MoveTemp(Area);
				Inset.InsetDistance = PassDistance;
				Inset.bReproject = PassDistance >= 0 && Options.bReproject;
				Inset.Softness = Options.Softness;
				Inset.bSolveRegionInteriors = !Options.bBoundaryOnly;
				Inset.AreaCorrection = Options.AreaScale;
				Inset.UVScaleFactor = Options.UVScale;
				if (!Inset.Apply()) { return false; }
				for (const auto& Region : Inset.InsetRegions)
				{
					PCGUtilsDynMeshFaceRegion::ApplyCapGroups(Mesh, Region.InitialTriangles, Options.GroupOptions);
					PCGUtilsDynMeshFaceRegion::AppendResult(Region.InitialTriangles, Region.StitchTriangles, ResultRegion, OutResult.ResultTriangles);
					OutResult.PrimaryTriangles.Append(Region.InitialTriangles);
					PCGUtilsDynMeshFaceRegion::AppendLoops(Region.StitchTriangles, OutResult.SecondaryTriangles);
				}
			}
			return true;
		}

		virtual bool CanRunPass(const UE::Geometry::FDynamicMesh3& Mesh, const TArray<int32>& Triangles,
			const FPCGUtilsDynMeshTopologyPass& Pass, FString& OutReason) const override
		{
			const double PassDistance = double(Options.Distance) * Pass.AmountScale;
			if (PassDistance <= 0.0) { return true; } // An outset grows the region; it cannot collapse it.
			UE::Geometry::FGeometrySelection Selection;
			Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
			for (const int32 TriangleID : Triangles) { Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
			for (const TArray<int32>& Area : PCGUtilsDynMeshFaceRegion::SplitAreas(Mesh, &Selection, Options.AreaMode))
			{
				const double Room = PCGUtilsDynMeshFaceRegion::InsetCollapseDistance(Mesh, Area);
				if (PassDistance >= Room)
				{
					OutReason = FString::Printf(TEXT("its inset distance %g would collapse the inner faces, whose border is only %g from their centre"), PassDistance, Room);
					return false;
				}
			}
			return true;
		}
	};
}

UPCGDynMeshInsetSettings::UPCGDynMeshInsetSettings()
	: Distance(1.0, TEXT("InsetDistance"))
{
}

#if WITH_EDITOR
FText UPCGDynMeshInsetSettings::GetDefaultNodeTitle() const { return LOCTEXT("Title", "DynMesh | Inset Faces"); }
FText UPCGDynMeshInsetSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Insets selected faces (negative distance outsets). Distance is a constant or is read per input from an @Data attribute. The inner faces are the result selection by default; border faces or both are optional. Can assign a named result PolyGroup and emit a reusable Selector on the Result pin. Supports DynMesh, Selection and Builder inputs (Builders only with a constant Distance).");
}

EPCGChangeType UPCGDynMeshInsetSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshInsetSettings, Distance))
	{
		// Switching Distance between Constant and @Data decides whether the main pin accepts Builders.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FText UPCGDynMeshInsetSettings::GetBuilderInputRejectionReason() const
{
	return LOCTEXT("BuilderRejected", "Inset Faces reads Distance from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Distance to Constant.");
}

void UPCGDynMeshInsetSettings::PostLoad()
{
	Super::PostLoad();

	if (GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::InputShorthands)
	{
		Distance.Input = EPCGUtilsInputValueType::Constant;
		Distance.Constant = Options_DEPRECATED.Distance;
		bReproject = Options_DEPRECATED.bReproject;
		bBoundaryOnly = Options_DEPRECATED.bBoundaryOnly;
		Softness = Options_DEPRECATED.Softness;
		AreaScale = Options_DEPRECATED.AreaScale;
		AreaMode = Options_DEPRECATED.AreaMode;
		GroupOptions = Options_DEPRECATED.GroupOptions;
		UVScale = Options_DEPRECATED.UVScale;
		UE_LOG(LogPCGUtilsDynMesh, Log, TEXT("Inset Faces '%s': migrated Options to flattened settings (Distance %g as Constant)."),
			*GetPathName(), Distance.Constant);
	}
}

void UPCGDynMeshInsetSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	AddSelectorOutput(OutOutputs, TEXT("Inner"), TEXT("Inner"), LOCTEXT("InnerOut", "Bound Selector: the inner faces, the selected faces after their border moved in. Faces natively. With Iterations, the last pass's."),
		InnerOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 1 }));
	AddSelectorOutput(OutOutputs, TEXT("Ring"), TEXT("Ring"), LOCTEXT("RingOut", "Bound Selector: the ring of new faces between the old border and the inset one. Faces natively. With Iterations, the last pass's ring (every pass's with Outputs Cover All Passes)."),
		RingOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 2 }));
	AddSelectorOutput(OutOutputs, TEXT("InnerLoop"), TEXT("Inner Loop"), LOCTEXT("InnerLoopOut", "Bound Selector: the inset border, the edges between the inner faces and the ring. Edges natively; vertices are their ends; faces those either side."),
		InnerLoopOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 1 }, { 2 }));
	AddSelectorOutput(OutOutputs, TEXT("OuterLoop"), TEXT("Outer Loop"), LOCTEXT("OuterLoopOut", "Bound Selector: the original border, the edges between the ring and the faces round it, plus the ring's open edges. Edges natively."),
		OuterLoopOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 2 }, { 0 }).AddOpenEdges({ 2 }));
}

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGDynMeshInsetSettings::CreateTopologyOperation(FPCGContext*) const
{
	auto Operation = MakeShared<FInsetOperation>();
	Operation->Distance = Distance;
	Operation->Options.Distance = static_cast<float>(Distance.Constant);
	Operation->Options.bReproject = bReproject;
	Operation->Options.bBoundaryOnly = bBoundaryOnly;
	Operation->Options.Softness = Softness;
	Operation->Options.AreaScale = AreaScale;
	Operation->Options.AreaMode = AreaMode;
	Operation->Options.GroupOptions = GroupOptions;
	Operation->Options.UVScale = UVScale;
	Operation->ResultRegion = ResultRegion;
	return Operation;
}

#undef LOCTEXT_NAMESPACE
