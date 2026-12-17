#include "Elements/Topology/PCGBevelEdges.h"

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Utils/PCGLogErrors.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Operations/MeshBevel.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Geometry/PCGUtilsDynMeshFaceAngles.h"
#include "Geometry/PCGUtilsDynMeshBevelClamp.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGUtilsCustomVersion.h"

#define LOCTEXT_NAMESPACE "PCGBevelEdges"

namespace
{
	const FName BevelMeshPin = TEXT("Mesh");

	/**
	 * Filter By Edge Length. Splits the selected edges into runs, the spans FMeshBevel makes one strip of: a run continues
	 * through a vertex with exactly two selected edges unless that vertex is a PolyGroup corner (the bevel's own
	 * IsCornerVertex rule), and stops at every other vertex. A run is removed when its length is below Factor times the mean
	 * distance of its two end vertices. A closed run (a loop with no corner) is never removed. Returns the edges removed.
	 */
	int32 RemoveShortRuns(const UE::Geometry::FDynamicMesh3& Mesh, TArray<int32>& Edges, double Factor, double Distance,
		const TMap<int32, double>* VertexDistances)
	{
		if (Factor <= 0.0 || Edges.IsEmpty()) { return 0; }
		TMap<int32, TArray<int32, TInlineAllocator<4>>> Incident;
		TSet<int32> Selected;
		for (const int32 EdgeID : Edges)
		{
			bool bAlready = false;
			Selected.Add(EdgeID, &bAlready);
			if (bAlready) { continue; }
			const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID);
			Incident.FindOrAdd(V.A).Add(EdgeID);
			Incident.FindOrAdd(V.B).Add(EdgeID);
		}
		auto IsRunEnd = [&Mesh, &Incident](int32 VertexID)
		{
			return Incident.FindChecked(VertexID).Num() != 2 || (Mesh.HasTriangleGroups() && Mesh.IsGroupJunctionVertex(VertexID));
		};
		auto EdgeLength = [&Mesh](int32 EdgeID)
		{
			const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID);
			return FVector3d::Distance(Mesh.GetVertex(V.A), Mesh.GetVertex(V.B));
		};
		auto DistanceAt = [Distance, VertexDistances](int32 VertexID)
		{
			const double* Found = VertexDistances ? VertexDistances->Find(VertexID) : nullptr;
			return Found ? *Found : Distance;
		};
		TSet<int32> Visited, Remove;
		TArray<int32> Run;
		for (const int32 StartEdge : Selected)
		{
			if (Visited.Contains(StartEdge)) { continue; }
			Visited.Add(StartEdge);
			Run.Reset();
			Run.Add(StartEdge);
			const UE::Geometry::FIndex2i StartV = Mesh.GetEdgeV(StartEdge);
			double Length = EdgeLength(StartEdge);
			bool bClosed = false;
			// Walk from one end of the start edge until a run end; returns the end vertex.
			auto Walk = [&](int32 VertexID) -> int32
			{
				int32 PreviousEdge = StartEdge;
				while (!IsRunEnd(VertexID))
				{
					const auto& Pair = Incident.FindChecked(VertexID);
					const int32 Next = Pair[0] == PreviousEdge ? Pair[1] : Pair[0];
					if (Next == StartEdge) { bClosed = true; return VertexID; }
					Visited.Add(Next);
					Run.Add(Next);
					Length += EdgeLength(Next);
					VertexID = Mesh.GetEdgeV(Next).OtherElement(VertexID);
					PreviousEdge = Next;
				}
				return VertexID;
			};
			const int32 EndB = Walk(StartV.B);
			if (bClosed) { continue; }
			const int32 EndA = Walk(StartV.A);
			const double Required = Factor * 0.5 * (DistanceAt(EndA) + DistanceAt(EndB));
			if (Length < Required) { Remove.Append(Run); }
		}
		if (Remove.IsEmpty()) { return 0; }
		const int32 Before = Edges.Num();
		Edges.RemoveAll([&Remove](int32 EdgeID) { return Remove.Contains(EdgeID); });
		return Before - Edges.Num();
	}
}

UPCGBevelEdgesSettings::UPCGBevelEdgesSettings()
	: BevelDistance(1.0, TEXT("BevelDistance")), MinimumBevelDistance(0.001, TEXT("MinimumBevelDistance")),
	FaceAngleComparison(PCGUtilsDynMeshFaceAngles::MakeDefaultComparison()), MinimumEdgeLengthFactor(2.0, TEXT("MinimumEdgeLengthFactor"))
{
	// Preserve the existing bare-mesh "bevel all edges" behavior. Authors can now require a selection explicitly.
	bRequireSelection = false;
}

#if WITH_EDITOR
FText UPCGBevelEdgesSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "DynMesh | Bevel Edges");
}

FText UPCGBevelEdgesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Bevels a DynMesh edge selection, or every edge when a bare mesh is supplied (every creased edge while Filter By Face Angle is on).Clamp Overlap reduces excessive distances at individual endpoints in Per Vertex mode by default, keeping full width elsewhere; Minimum Bevel Distance controls when unusable incident edges are omitted and the remaining selection rebuilt. Selection Island and Whole Mesh offer uniform amounts. Filter By Face Angle (on by default) removes edges that fail an adjacent-face normal comparison, so flat triangulation edges are left alone; the default threshold keeps unsigned face-normal differences of at least 45 degrees. Filter By Edge Length optionally removes runs of edges shorter than a factor of the bevel distance before Clamp Overlap, so they cannot shrink the bevel elsewhere. Distance and angle thresholds can be constants or per-mesh @Data values. Newly created bevel faces become the result selection. Can assign a named result PolyGroup and emit a reusable Selector on Result. Builder inputs require constant distance, enabled minimum distance, length factor and angle thresholds. Point Fillet and Edge Fillet outputs separate the corner patches from the edge strips.");
}

EPCGChangeType UPCGBevelEdgesSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, BevelDistance) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, MinimumBevelDistance) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, bClampOverlap) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, bFilterByFaceAngle) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, bFilterByEdgeLength) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, MinimumEdgeLengthFactor) ||
		PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGBevelEdgesSettings, FaceAngleComparison))
	{
		// Switching Bevel Distance between Constant and @Data decides whether the main pin accepts Builders.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FText UPCGBevelEdgesSettings::GetBuilderInputRejectionReason() const
{
	const FText VertexScaleReason = Super::GetBuilderInputRejectionReason();
	if (!VertexScaleReason.IsEmpty()) { return VertexScaleReason; }
	if (bClampOverlap && !MinimumBevelDistance.IsConstant())
	{ return LOCTEXT("MinimumBuilderRejected", "Bevel Edges reads Minimum Bevel Distance from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or use a constant minimum distance."); }
	if (bFilterByEdgeLength && !MinimumEdgeLengthFactor.IsConstant())
	{ return LOCTEXT("LengthFactorBuilderRejected", "Bevel Edges reads Minimum Length Factor from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or use a constant factor."); }
	if (bFilterByFaceAngle && FaceAngleComparison.ThresholdInput == EPCGUtilsPointInputValueType::Attribute)
	{ return LOCTEXT("AngleBuilderRejected", "Bevel Edges reads the Face Normal Comparison threshold from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or use a constant angle threshold."); }
	return LOCTEXT("BuilderRejected", "Bevel Edges reads Bevel Distance from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Bevel Distance to Constant.");
}

void UPCGBevelEdgesSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Filter By Face Angle became on by default. A node saved before then never wrote the old default (off), so it is put
	// back here, before the saved properties are read; a value the node did save (on) then overrides it. Only for real
	// loads of saved data: duplication and undo carry current values.
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() &&
		!Ar.HasAnyPortFlags(PPF_Duplicate | PPF_DuplicateForPIE) && !HasAnyFlags(RF_ClassDefaultObject) &&
		Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BevelFaceAngleFilterOnByDefault)
	{
		bFilterByFaceAngle = false;
	}
	Super::Serialize(Ar);
}

bool UPCGBevelEdgesSettings::CreateInlineSelectors(FPCGContext* InContext,
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& OutSelectors) const
{
	if (!bFilterByFaceAngle) { return true; }
	// The same predicate as a Select | By Face Angle node with this comparison and its other settings at their defaults:
	// Fold Any, no Invert, Selection Domain Auto (edges natively, which is Bevel's required domain, so no conversion).
	UPCGDynMeshFaceAngleSelectionFactoryData* FaceAngle = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>(InContext);
	FaceAngle->Comparison = FaceAngleComparison;
	FaceAngle->Fold = EPCGUtilsDynMeshEdgeFold::Any;
	// Usually removes most of a mesh's edges (every flat triangulation edge), so it goes before inline Selectors that
	// keep more.
	FaceAngle->Priority = 1;
	if (!FaceAngle->Prepare(InContext)) { return false; }
	OutSelectors.Add(FaceAngle);
	return true;
}

FName UPCGBevelEdgesSettings::GetMainInputPinLabel() const
{
	return BevelMeshPin;
}

FPCGElementPtr UPCGBevelEdgesSettings::CreateElement() const
{
	return MakeShared<FPCGBevelEdgesElement>();
}

void UPCGBevelEdgesSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	// Region values: 1 = edge strips (with the faces closing a strip at a terminator), 2 = corner patches.
	AddSelectorOutput(OutOutputs, TEXT("BevelFaces"), TEXT("Bevel Faces"), LOCTEXT("BevelFacesOut", "Bound Selector: the new faces the bevel made (its chamfer or round strips and corner patches). Faces natively."),
		BevelFacesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 1, 2 }));
	// The two rails of a bevel strip cannot be told apart from a face layer (both border the same value-0 faces), so they
	// are one output.
	AddSelectorOutput(OutOutputs, TEXT("BevelBorder"), TEXT("Bevel Border"), LOCTEXT("BevelBorderOut", "Bound Selector: the border of the bevel, the edges between the new faces and the rest of the mesh, plus their open edges. Both rails of each strip together (Houdini PolyBevel's offset group). Edges natively."),
		BevelBorderOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 1, 2 }, {}).AddOpenEdges({ 1, 2 }));
	AddSelectorOutput(OutOutputs, TEXT("PointFillet"), TEXT("Point Fillet"), LOCTEXT("PointFilletOut", "Bound Selector: the corner patches, the new faces filling each vertex where three or more beveled edges meet (a box corner's triangle). Houdini PolyBevel's point fillet group. Faces natively."),
		PointFilletOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 2 }));
	AddSelectorOutput(OutOutputs, TEXT("EdgeFillet"), TEXT("Edge Fillet"), LOCTEXT("EdgeFilletOut", "Bound Selector: the strips along the beveled edges, with the faces that close a strip where it ends without meeting another beveled edge. Houdini PolyBevel's edge fillet group. Faces natively."),
		EdgeFilletOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 1 }));
}

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGBevelEdgesSettings::CreateTopologyOperation(
	FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshBevelEdgesOperation> Operation = MakeShared<FPCGUtilsDynMeshBevelEdgesOperation>();
	Operation->BevelDistanceInput = BevelDistance;
	Operation->MinimumBevelDistanceInput = MinimumBevelDistance;
	Operation->MinimumBevelDistance = MinimumBevelDistance.Constant;
	Operation->bClampOverlap = bClampOverlap;
	Operation->ClampMode = ClampMode;
	Operation->bFilterByEdgeLength = bFilterByEdgeLength;
	Operation->MinimumEdgeLengthFactorInput = MinimumEdgeLengthFactor;
	Operation->MinimumEdgeLengthFactor = MinimumEdgeLengthFactor.Constant;
	Operation->BevelDistance = BevelDistance.Constant;
	Operation->Subdivisions = Subdivisions;
	Operation->RoundWeight = RoundWeight;
	Operation->bInferMaterialID = bInferMaterialID;
	Operation->SetMaterialID = SetMaterialID;
	return Operation;
}

bool FPCGUtilsDynMeshBevelEdgesOperation::Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	// The operation is shared across inputs and must stay immutable, so the per-input distance is resolved
	// into a local copy that runs this one invocation.
	const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
	FPCGUtilsDynMeshBevelEdgesOperation Resolved(*this);
	if (!BevelDistanceInput.IsConstant())
	{
		double Value = 0.0;
		FText Error;
		if (!BevelDistanceInput.TryReadDataValue(Source, Value, Error, LOCTEXT("BevelDistanceLabel", "Bevel Distance"), Invocation.InputIndex))
		{
			PCGLog::LogErrorOnGraph(Error, Invocation.Context);
			return false;
		}
		Resolved.BevelDistanceInput.Input = EPCGUtilsInputValueType::Constant;
		Resolved.BevelDistance = Value;
	}
	if (!FMath::IsFinite(Resolved.BevelDistance))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DistanceNotFinite", "Bevel Edges input {0}: Bevel Distance ({1}) must be finite."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.BevelDistance)), Invocation.Context);
		return false;
	}
	if (Resolved.BevelDistance < 0.0)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DistanceNegative", "Bevel Edges input {0}: Bevel Distance ({1}) must be zero or greater."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.BevelDistance)), Invocation.Context);
		return false;
	}
	if (bClampOverlap)
	{
		if (!MinimumBevelDistanceInput.IsConstant())
		{
			FText Error;
			if (!MinimumBevelDistanceInput.TryReadDataValue(Source, Resolved.MinimumBevelDistance, Error, LOCTEXT("MinimumDistanceLabel", "Minimum Bevel Distance"), Invocation.InputIndex))
			{ PCGLog::LogErrorOnGraph(Error, Invocation.Context); return false; }
		}
		if (!FMath::IsFinite(Resolved.MinimumBevelDistance))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MinimumNotFinite", "Bevel Edges input {0}: Minimum Bevel Distance ({1}) must be finite."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.MinimumBevelDistance)), Invocation.Context); return false;
		}
		if (Resolved.MinimumBevelDistance < 0.0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MinimumNegative", "Bevel Edges input {0}: Minimum Bevel Distance ({1}) must be zero or greater."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.MinimumBevelDistance)), Invocation.Context); return false;
		}
	}
	if (bFilterByEdgeLength)
	{
		if (!MinimumEdgeLengthFactorInput.IsConstant())
		{
			FText Error;
			if (!MinimumEdgeLengthFactorInput.TryReadDataValue(Source, Resolved.MinimumEdgeLengthFactor, Error, LOCTEXT("LengthFactorLabel", "Minimum Length Factor"), Invocation.InputIndex))
			{ PCGLog::LogErrorOnGraph(Error, Invocation.Context); return false; }
		}
		if (!FMath::IsFinite(Resolved.MinimumEdgeLengthFactor))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LengthFactorNotFinite", "Bevel Edges input {0}: Minimum Length Factor ({1}) must be finite."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.MinimumEdgeLengthFactor)), Invocation.Context); return false;
		}
		if (Resolved.MinimumEdgeLengthFactor < 0.0)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LengthFactorNegative", "Bevel Edges input {0}: Minimum Length Factor ({1}) must be zero or greater."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.MinimumEdgeLengthFactor)), Invocation.Context); return false;
		}
	}
	int32 ShortEdges = 0, LengthTestedEdges = 0;
	Resolved.InvocationShortEdges = &ShortEdges;
	Resolved.InvocationLengthTestedEdges = &LengthTestedEdges;
	PCGUtilsDynMeshAmountClamp::FResult ClampResult;
	Resolved.InvocationClampResult = &ClampResult;
	int32 ZeroWeightEdges = 0;
	if (IsVertexScaleEnabled())
	{
		Resolved.VertexScaleInvocation = &Invocation;
		Resolved.InvocationZeroWeightEdges = &ZeroWeightEdges;
	}
	const bool bSuccess = Resolved.FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
	const TSharedRef<FPCGUtilsDynMeshBevelReport> Report = MakeShared<FPCGUtilsDynMeshBevelReport>();
	Report->Runs = 1;
	Report->ZeroWeightEdges = ZeroWeightEdges;
	Report->ShortEdges = ShortEdges;
	Report->LengthTestedEdges = LengthTestedEdges;
	Report->UnresolvedRuns = ClampResult.bCouldNotFindSafeAmount ? 1 : 0;
	Report->FailureReason = ClampResult.FailureReason;
	Report->SkippedEdges = ClampResult.bCouldNotFindSafeAmount ? 0 : ClampResult.SkippedEdges;
	Report->MinimumEdgeLengthFactor = Resolved.MinimumEdgeLengthFactor;
	Report->BevelDistance = Resolved.BevelDistance;
	Report->MinimumBevelDistance = Resolved.MinimumBevelDistance;
	if (Invocation.bIsIsland)
	{
		// One of several runs for this input: ExecuteOnIslands adds the reports up and logs them once.
		OutOutcome.IslandReport = Report;
	}
	else
	{
		LogIslandReport(Invocation, *Report);
	}
	return bSuccess;
}

void FPCGUtilsDynMeshBevelReport::Merge(const FPCGUtilsDynMeshIslandReport& Other)
{
	const FPCGUtilsDynMeshBevelReport& Bevel = static_cast<const FPCGUtilsDynMeshBevelReport&>(Other);
	Runs += Bevel.Runs;
	ZeroWeightEdges += Bevel.ZeroWeightEdges;
	ShortEdges += Bevel.ShortEdges;
	LengthTestedEdges += Bevel.LengthTestedEdges;
	UnresolvedRuns += Bevel.UnresolvedRuns;
	SkippedEdges += Bevel.SkippedEdges;
	if (FailureReason.IsEmpty()) { FailureReason = Bevel.FailureReason; }
}

void FPCGUtilsDynMeshBevelEdgesOperation::LogIslandReport(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& InReport) const
{
	const FPCGUtilsDynMeshBevelReport& Report = static_cast<const FPCGUtilsDynMeshBevelReport&>(InReport);
	if (Report.ZeroWeightEdges > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("ZeroWeightEdges", "Bevel Edges input {0}: Vertex Scale gave {1} selected edges an endpoint with a distance of 0 or less; those edges were not beveled."),
			FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Report.ZeroWeightEdges)), Invocation.Context);
	}
	// Removing some short runs is what the filter is for and needs no message; removing every one leaves the mesh
	// unbeveled, which is worth saying.
	if (Report.ShortEdges > 0 && Report.ShortEdges == Report.LengthTestedEdges)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("AllEdgesTooShort", "Bevel Edges input {0}: Filter By Edge Length removed all {1} selected edges, so nothing was beveled. Every run of selected edges is shorter than Minimum Length Factor ({2}) times the bevel distance at its ends ({3} where both ends use Bevel Distance). Lower the factor or the distance to bevel them."),
			FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Report.ShortEdges), FText::AsNumber(Report.MinimumEdgeLengthFactor), FText::AsNumber(Report.MinimumEdgeLengthFactor * Report.BevelDistance)), Invocation.Context);
	}
	if (Report.UnresolvedRuns > 0 && Report.Runs > 1)
	{
		// Islands processed separately: say how many were left alone, with the first reason.
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("IslandsUnresolved", "Bevel Edges input {0}: {1} left {2} of the {3} islands processed unchanged. First reason: {4}"),
			FText::AsNumber(Invocation.InputIndex), bClampOverlap ? LOCTEXT("ClampOverlapName", "Clamp Overlap") : LOCTEXT("VertexScaleName", "Vertex Scale"),
			FText::AsNumber(Report.UnresolvedRuns), FText::AsNumber(Report.Runs), FText::FromString(Report.FailureReason)), Invocation.Context);
	}
	else if (Report.UnresolvedRuns > 0 && !bClampOverlap)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("VertexScaleUnresolved", "Bevel Edges input {0}: Vertex Scale could not compose per-endpoint distances, so this mesh was left unchanged. {1}"),
			FText::AsNumber(Invocation.InputIndex), FText::FromString(Report.FailureReason)), Invocation.Context);
	}
	else if (Report.UnresolvedRuns > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("ClampUnresolved", "Bevel Edges input {0}: Clamp Overlap left this mesh unchanged. {1}"),
			FText::AsNumber(Invocation.InputIndex), FText::FromString(Report.FailureReason)), Invocation.Context);
	}
	if (Report.SkippedEdges > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("ClampPartial", "Bevel Edges input {0}: omitted {1} selected edges incident to endpoints without a usable offset. Remaining edges were beveled; Minimum Bevel Distance is {2}."), FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Report.SkippedEdges), FText::AsNumber(Report.MinimumBevelDistance)), Invocation.Context);
	}
}

bool FPCGUtilsDynMeshBevelEdgesOperation::Apply(UE::Geometry::FDynamicMesh3& Mesh,
	const UE::Geometry::FGeometrySelection* Selection, TArray<int32>& OutResultTriangles) const
{
	TArray<int32> Corners;
	return ApplyBevel(Mesh, Selection, OutResultTriangles, Corners);
}

bool FPCGUtilsDynMeshBevelEdgesOperation::ApplyPass(UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection* Selection,
	const FPCGUtilsDynMeshTopologyPass& Pass, FPCGUtilsDynMeshTopologyPassResult& OutResult) const
{
	TArray<int32> Corners;
	const bool bOk = ApplyBevel(Mesh, Selection, OutResult.ResultTriangles, Corners);
	const TSet<int32> CornerSet(Corners);
	OutResult.PrimaryTriangles.Reset(OutResult.ResultTriangles.Num());
	for (const int32 TriangleID : OutResult.ResultTriangles)
	{
		if (!CornerSet.Contains(TriangleID)) { OutResult.PrimaryTriangles.Add(TriangleID); }
	}
	OutResult.SecondaryTriangles = MoveTemp(Corners);
	return bOk;
}

bool FPCGUtilsDynMeshBevelEdgesOperation::ApplyBevel(UE::Geometry::FDynamicMesh3& Mesh,
	const UE::Geometry::FGeometrySelection* Selection, TArray<int32>& OutResultTriangles, TArray<int32>& OutCornerTriangles) const
{
	OutCornerTriangles.Reset();
	TArray<int32> Edges;
	if (Selection)
	{
		FGeometryScriptMeshSelection ScriptSelection;
		ScriptSelection.SetSelection(*Selection);
		ScriptSelection.ConvertToMeshIndexArray(Mesh, Edges, EGeometryScriptIndexType::Edge);
	}
	else
	{
		for (int32 ID : Mesh.EdgeIndicesItr()) { Edges.Add(ID); }
	}
	// Filter By Face Angle already ran: it is the node's inline Selector, so Selection holds only passing edges.
	if (Edges.IsEmpty() || BevelDistance == 0.0f) { return true; }
	// Vertex Scale: one distance per endpoint, evaluated on the mesh before it changes.
	TMap<int32, double> VertexDistances;
	double MaxDistance = BevelDistance;
	if (VertexScaleInvocation)
	{
		TArray<int32> Endpoints;
		for (const int32 EdgeID : Edges)
		{
			const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID);
			Endpoints.Append({V.A, V.B});
		}
		PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues Values;
		if (!EvaluateVertexScale(*VertexScaleInvocation, Mesh, &Endpoints, Values)) { return false; }
		// An endpoint at weight 0 has no bevel width: omit its edges rather than leave coincident vertices.
		const double ZeroDistance = BevelDistance * 1.0e-6;
		TSet<int32> Unusable;
		MaxDistance = 0.0;
		for (const int32 VertexID : Endpoints)
		{
			if (VertexDistances.Contains(VertexID) || Unusable.Contains(VertexID)) { continue; }
			const double Distance = Values.Apply(VertexID, BevelDistance);
			if (!FMath::IsFinite(Distance) || Distance <= ZeroDistance) { Unusable.Add(VertexID); continue; }
			VertexDistances.Add(VertexID, Distance);
		}
		const int32 Omitted = Edges.RemoveAll([&Mesh, &Unusable](int32 EdgeID)
		{ const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID); return Unusable.Contains(V.A) || Unusable.Contains(V.B); });
		if (InvocationZeroWeightEdges) { *InvocationZeroWeightEdges += Omitted; }
		for (const int32 EdgeID : Edges)
		{
			const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID);
			MaxDistance = FMath::Max3(MaxDistance, VertexDistances.FindChecked(V.A), VertexDistances.FindChecked(V.B));
		}
		if (Edges.IsEmpty()) { return true; }
	}
	if (bFilterByEdgeLength)
	{
		if (InvocationLengthTestedEdges) { *InvocationLengthTestedEdges += Edges.Num(); }
		const int32 Removed = RemoveShortRuns(Mesh, Edges, MinimumEdgeLengthFactor, BevelDistance, VertexScaleInvocation ? &VertexDistances : nullptr);
		if (InvocationShortEdges) { *InvocationShortEdges += Removed; }
		if (Edges.IsEmpty()) { return true; }
		if (VertexScaleInvocation)
		{
			// The largest distance among the remaining endpoints, as the clamp expects.
			MaxDistance = 0.0;
			for (const int32 EdgeID : Edges)
			{
				const UE::Geometry::FIndex2i V = Mesh.GetEdgeV(EdgeID);
				MaxDistance = FMath::Max3(MaxDistance, VertexDistances.FindChecked(V.A), VertexDistances.FindChecked(V.B));
			}
		}
	}
	if (bClampOverlap || VertexScaleInvocation)
	{
		PCGUtilsDynMeshBevelClamp::FOptions Options;
		Options.Distance = MaxDistance;
		Options.VertexDistances = VertexScaleInvocation ? &VertexDistances : nullptr;
		Options.bValidate = bClampOverlap;
		Options.MinimumDistance = MinimumBevelDistance;
		Options.Mode = ClampMode;
		Options.Subdivisions = FMath::Clamp(Subdivisions, 0, 9999);
		Options.RoundWeight = FMath::Clamp(RoundWeight, -10.0f, 10.0f);
		Options.bInferMaterialID = bInferMaterialID;
		Options.MaterialID = SetMaterialID;
		return PCGUtilsDynMeshBevelClamp::Apply(Mesh, Edges, Options, OutResultTriangles, InvocationClampResult, &OutCornerTriangles);
	}
	PCGUtilsDynMeshBevelClamp::FBevel Bevel;
	Bevel.InsetDistance = BevelDistance;
	Bevel.MaterialIDMode = bInferMaterialID ? UE::Geometry::FMeshBevel::EMaterialIDMode::InferMaterialID
		: UE::Geometry::FMeshBevel::EMaterialIDMode::ConstantMaterialID;
	Bevel.SetConstantMaterialID = SetMaterialID;
	Bevel.NumSubdivisions = FMath::Clamp(Subdivisions, 0, 9999);
	Bevel.RoundWeight = FMath::Clamp(RoundWeight, -10.0f, 10.0f);
	Bevel.InitializeFromTriangleEdges(Mesh, Edges, [&Mesh](int32 VertexID)
	{
		return Mesh.HasTriangleGroups() && Mesh.IsGroupJunctionVertex(VertexID);
	});
	if (!Bevel.Apply(Mesh, nullptr)) { return false; }
	Bevel.GetCornerTriangles(Mesh, OutCornerTriangles);
	OutResultTriangles = MoveTemp(Bevel.NewTriangles);
	return true;
}

#undef LOCTEXT_NAMESPACE
