// Copyright Max Harris

#include "Elements/Conversion/PCGRoutePathOnDynMesh.h"
#include "PCGUtilsSettingsBase.h"

#include "Async/ParallelFor.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Elements/Conversion/PCGUtilsDynMeshSurfacePathCommon.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Geometry/PCGUtilsDynMeshSurfacePathing.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Spatial/FastWinding.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGRoutePathOnDynMesh"

namespace
{
	namespace Pathing = PCGUtilsDynMeshSurfacePathing;
	namespace Common = PCGUtilsDynMeshSurfacePathCommon;

	/** Detailed per-segment warnings past this count are replaced by one aggregate line per guide path. */
	constexpr int32 MaxDetailedSegmentWarnings = 3;

	FText RouteNodeTitle()
	{
		return LOCTEXT("NodeTitleText", "Route Path On DynMesh");
	}

	/** One place the output path goes through: a guide point, or a point where the guide path crosses the surface. */
	struct FRouteNode
	{
		/** Where the guide path itself is here, mesh-local: the guide point, or the crossing. */
		FVector3d LinePosition = FVector3d::Zero();
		/** The guide points either side and how far between them this node sits (a guide point: both the same). */
		int32 StartGuide = INDEX_NONE;
		int32 EndGuide = INDEX_NONE;
		float Alpha = 0.0f;
		/** Index into the mesh-wide anchor list when this node is put on the surface; INDEX_NONE leaves it in space. */
		int32 AnchorIndex = INDEX_NONE;
		bool bGuidePoint = true;
	};

	/** The stretch from one node to the next. Routed stretches are the unit of parallel work. */
	struct FRouteSpan
	{
		int32 NodeA = INDEX_NONE;
		int32 NodeB = INDEX_NONE;
		/** The guide segment this stretch is part of: it runs from guide point Segment to the next one. */
		int32 Segment = INDEX_NONE;
		bool bRoute = false;
		Pathing::ESurfaceRouteStatus Status = Pathing::ESurfaceRouteStatus::Ok;
		TArray<FVector3d> Points;
	};

	/** Everything one guide path needs, gathered before the solve and assembled after it. */
	struct FRoutePathWork
	{
		const FPCGTaggedData* PathInput = nullptr;
		const UPCGBasePointData* GuideData = nullptr;
		int32 NumGuides = 0;
		bool bClosed = false;
		double NormalOffset = 0.0;
		TArray<FRouteNode> Nodes;
		TArray<FRouteSpan> Spans;
	};

	/** Hits closer together than this along a guide segment are one crossing (a ray through an edge hits both faces). */
	constexpr double CrossingMergeDistance = 1.0e-3;

	/** Reads the input path's closed-loop flag, defaulting to open when the attribute is absent. */
	bool ReadIsClosed(const UPCGBasePointData* PointData, FName AttributeName)
	{
		if (!PointData || AttributeName.IsNone())
		{
			return false;
		}

		const UPCGMetadata* Metadata = PointData->ConstMetadata();
		const FPCGMetadataDomain* DataDomain =
			Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttribute<bool>* Attribute =
			DataDomain ? DataDomain->GetConstTypedAttribute<bool>(AttributeName) : nullptr;
		return Attribute ? Attribute->GetValueFromItemKey(PCGInvalidEntryKey) : false;
	}

	/** One segment that could not be solved, kept so warnings can be aggregated per guide path. */
	struct FSegmentFailure
	{
		int32 SegmentIndex = INDEX_NONE;
		int32 StartGuideIndex = INDEX_NONE;
		int32 EndGuideIndex = INDEX_NONE;
		Pathing::ESurfaceRouteStatus Status = Pathing::ESurfaceRouteStatus::Ok;
	};

	FText DescribeFailure(const FSegmentFailure& Failure, double MaxProjectionDistance)
	{
		const FText DistanceText = (MaxProjectionDistance > 0.0)
			? FText::AsNumber(MaxProjectionDistance)
			: LOCTEXT("UnlimitedDistance", "unlimited");

		switch (Failure.Status)
		{
		case Pathing::ESurfaceRouteStatus::StartNotOnMesh:
			return FText::Format(
				LOCTEXT("StartNotOnMesh",
					"Route Path On DynMesh could not solve segment {0} between guide points {1} and {2} because guide point {1} has no surface within Max Projection Distance ({3})."),
				FText::AsNumber(Failure.SegmentIndex), FText::AsNumber(Failure.StartGuideIndex),
				FText::AsNumber(Failure.EndGuideIndex), DistanceText);

		case Pathing::ESurfaceRouteStatus::EndNotOnMesh:
			return FText::Format(
				LOCTEXT("EndNotOnMesh",
					"Route Path On DynMesh could not solve segment {0} between guide points {1} and {2} because guide point {2} has no surface within Max Projection Distance ({3})."),
				FText::AsNumber(Failure.SegmentIndex), FText::AsNumber(Failure.StartGuideIndex),
				FText::AsNumber(Failure.EndGuideIndex), DistanceText);

		case Pathing::ESurfaceRouteStatus::Disconnected:
		default:
			return FText::Format(
				LOCTEXT("Disconnected",
					"Route Path On DynMesh could not solve segment {0} between guide points {1} and {2} because their projected points lie on disconnected mesh components."),
				FText::AsNumber(Failure.SegmentIndex), FText::AsNumber(Failure.StartGuideIndex),
				FText::AsNumber(Failure.EndGuideIndex));
		}
	}
}

void UPCGRoutePathOnDynMeshSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bWorldSpace, /*bOldDefault=*/true);
}

void UPCGRoutePathOnDynMeshSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
	if (Index == static_cast<int32>(EPCGUtilsDynMeshRouteMode::OnMesh) || Index == static_cast<int32>(EPCGUtilsDynMeshRouteMode::AroundMesh))
	{
		Mode = static_cast<EPCGUtilsDynMeshRouteMode>(Index);
	}
}

#if WITH_EDITOR
FText UPCGRoutePathOnDynMeshSettings::GetDefaultNodeTitle() const
{
	return Mode == EPCGUtilsDynMeshRouteMode::AroundMesh
		? LOCTEXT("NodeTitleAround", "DynMesh | Route Path Around")
		: LOCTEXT("NodeTitle", "DynMesh | Route Path");
}

FText UPCGRoutePathOnDynMeshSettings::GetNodeTooltipText() const
{
	return Mode == EPCGUtilsDynMeshRouteMode::AroundMesh
		? LOCTEXT("NodeTooltipAround",
			"Keeps the input path as drawn, except where it would pass through a Dynamic Mesh: there it follows the "
			"mesh surface from where the path goes in to where it comes out. A Selection or Selector restricts "
			"the surface to the selected triangle region.")
		: LOCTEXT("NodeTooltip",
			"Projects the input path's guide points onto a Dynamic Mesh and computes a shortest surface path between "
			"each consecutive pair, concatenated into one path that follows the mesh. A Selection or Selector "
			"restricts routing to the selected triangle region.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGRoutePathOnDynMeshSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{static_cast<int32>(EPCGUtilsDynMeshRouteMode::OnMesh), LOCTEXT("NodeTitle", "DynMesh | Route Path"),
			LOCTEXT("OnMeshTip", "Projects a guide path onto a mesh and joins its points by the shortest paths across the surface.")},
		{static_cast<int32>(EPCGUtilsDynMeshRouteMode::AroundMesh), LOCTEXT("NodeTitleAround", "DynMesh | Route Path Around"),
			LOCTEXT("AroundMeshTip", "Leaves a path as drawn except where it would pass through a mesh; there it follows the surface.")},
	});
}

EPCGChangeType UPCGRoutePathOnDynMeshSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGRoutePathOnDynMeshSettings, Mode))
	{
		ChangeType |= EPCGChangeType::Cosmetic; // the node title
	}
	return ChangeType;
}
#endif

TArray<FPCGPinProperties> UPCGRoutePathOnDynMeshSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();

	// Pin order follows the repository rule: the data the output is a mutation of comes first, then the required
	// dependency it is mutated against, then optional pins. The base class contributes Mesh (required) and
	// Selector (optional) in that order, so Path only has to go in front of both.
	Pins.EmplaceAt_GetRef(0, PCGRoutePathOnDynMeshConstants::PathInputPin, EPCGDataType::Point, true, true)
		.SetRequiredPin();
	ApplyBoundSelectorInputPin(Pins, PCGRoutePathOnDynMeshConstants::MeshInputPin);
	return Pins;
}

TArray<FPCGPinProperties> UPCGRoutePathOnDynMeshSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = {FPCGPinProperties(PCGRoutePathOnDynMeshConstants::PathsOutputPin, EPCGDataType::Point, true, true)};
	AppendSelectorOutputPins(Pins);
	return Pins;
}

FPCGElementPtr UPCGRoutePathOnDynMeshSettings::CreateElement() const
{
	return MakeShared<FPCGRoutePathOnDynMeshElement>();
}

bool FPCGRoutePathOnDynMeshElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGRoutePathOnDynMeshElement::ExecuteInternal);

	check(Context);
	const UPCGRoutePathOnDynMeshSettings* Settings = Context->GetInputSettings<UPCGRoutePathOnDynMeshSettings>();
	check(Settings);

	const bool bAround = Settings->Mode == EPCGUtilsDynMeshRouteMode::AroundMesh;
	const bool bWriteIsInside = bAround && Settings->bOutputIsInside && !Settings->IsInsideAttributeName.IsNone();
	if (bAround && Settings->bOutputIsInside && Settings->IsInsideAttributeName.IsNone())
	{
		PCGLog::LogWarningOnGraph(
			LOCTEXT("EmptyIsInsideName",
				"Route Path On DynMesh has Output Is Inside enabled but Is Inside Attribute Name is None; no inside flag is written."),
			Context);
	}

	const TArray<FPCGTaggedData> PathInputs =
		Context->InputData.GetInputsByPin(PCGRoutePathOnDynMeshConstants::PathInputPin);

	const TArray<FPCGUtilsDynMeshReadInput> MeshInputs = FPCGUtilsDynMeshProcessFunctions::GatherReadInputs(
		Context, Settings, PCGRoutePathOnDynMeshConstants::MeshInputPin, RouteNodeTitle());

	for (const FPCGUtilsDynMeshReadInput& MeshInput : MeshInputs)
	{
		// One resolve and one AABB tree per mesh input, reused by every guide path routed across it.
		Common::FResolvedSurface Surface = Common::ResolveSurface(MeshInput, Settings, Context, RouteNodeTitle());
		if (!Surface.IsValid())
		{
			continue;
		}

		const FTransform MeshToOutput = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
			Context, Surface.MeshData, Settings->bConvertWorldToLocal);

		// Around Mesh asks "is this point inside" many times; the winding tree answers from the shared AABB tree.
		TUniquePtr<UE::Geometry::TFastWindingTree<UE::Geometry::FDynamicMesh3>> Winding;
		if (bAround)
		{
			Winding = MakeUnique<UE::Geometry::TFastWindingTree<UE::Geometry::FDynamicMesh3>>(Surface.Tree.Get(), /*bAutoBuild=*/true);
		}

		PCGUtilsDynMeshSurfaceCorrespondence::FProjectionOptions ProjectionOptions;
		ProjectionOptions.MaxDistance = (Settings->MaxProjectionDistance > 0.0)
			? Settings->MaxProjectionDistance
			: TNumericLimits<double>::Max();

		// Stage 1, serial: lay every guide path out as nodes and stretches, and collect every surface point any of
		// them needs. All of them go into one working mesh, so the mesh is copied once however many paths there are.
		TArray<FRoutePathWork> Works;
		Works.Reserve(PathInputs.Num());
		TArray<Pathing::FSurfaceProjection> AllProjections;

		for (int32 PathIndex = 0; PathIndex < PathInputs.Num(); ++PathIndex)
		{
			const FPCGTaggedData& PathInput = PathInputs[PathIndex];
			const UPCGBasePointData* GuideData = Cast<const UPCGBasePointData>(PathInput.Data);
			if (!GuideData || GuideData->GetNumPoints() < 2)
			{
				PCGLog::LogWarningOnGraph(
					LOCTEXT("TooFewGuidePoints",
						"Route Path On DynMesh skipped an input path with fewer than two guide points; at least two are needed to define one segment."),
					Context);
				continue;
			}

			double NormalOffset = 0.0;
			FText OffsetError;
			if (!Settings->NormalOffset.TryReadDataValue(GuideData, NormalOffset, OffsetError, LOCTEXT("NormalOffsetLabel", "Normal Offset"), PathIndex))
			{
				PCGLog::LogErrorOnGraph(OffsetError, Context);
				continue;
			}

			const int32 NumGuides = GuideData->GetNumPoints();
			TArray<FVector3d> MeshLocalGuides;
			MeshLocalGuides.Reserve(NumGuides);
			{
				const TConstPCGValueRange<FTransform> GuideTransforms = GuideData->GetConstTransformValueRange();
				for (int32 Index = 0; Index < NumGuides; ++Index)
				{
					MeshLocalGuides.Add(FVector3d(
						MeshToOutput.InverseTransformPosition(GuideTransforms[Index].GetLocation())));
				}
			}

			// Every guide point is projected exactly once, in one batched pass against the shared tree - the
			// anchor a segment ends on is the same anchor the next segment starts from.
			const PCGUtilsDynMeshSurfaceCorrespondence::FMeshSurfaceProjectionResult Projection =
				PCGUtilsDynMeshSurfaceCorrespondence::ProjectPoints(*Surface.Tree, MeshLocalGuides, ProjectionOptions);

			FRoutePathWork& Work = Works.Emplace_GetRef();
			Work.PathInput = &PathInput;
			Work.GuideData = GuideData;
			Work.NumGuides = NumGuides;
			Work.NormalOffset = NormalOffset;
			Work.bClosed = Settings->bRouteClosedPaths && ReadIsClosed(GuideData, Settings->IsClosedAttributeName);
			const int32 NumSegments = Work.bClosed ? NumGuides : NumGuides - 1;

			auto AddAnchor = [&AllProjections](const Pathing::FSurfaceProjection& AnchorProjection)
			{
				return AllProjections.Add(AnchorProjection);
			};

			TArray<int32> SegmentOfNode;
			TArray<MeshIntersection::FHitIntersectionResult> Hits;
			for (int32 GuideIndex = 0; GuideIndex < NumGuides; ++GuideIndex)
			{
				FRouteNode& GuideNode = Work.Nodes.AddDefaulted_GetRef();
				GuideNode.LinePosition = MeshLocalGuides[GuideIndex];
				GuideNode.StartGuide = GuideNode.EndGuide = GuideIndex;
				// On Mesh: every guide point goes onto the surface. Around Mesh: only one that is inside the mesh.
				if (!bAround || (Projection.Projections[GuideIndex].bProjected && Winding->IsInside(MeshLocalGuides[GuideIndex])))
				{
					GuideNode.AnchorIndex = AddAnchor(Projection.Projections[GuideIndex]);
				}
				SegmentOfNode.Add(GuideIndex);

				if (!bAround || GuideIndex >= NumSegments)
				{
					continue;
				}

				// Where the straight line to the next guide point goes through the surface, nearest first.
				const int32 NextGuide = (GuideIndex + 1) % NumGuides;
				const FVector3d Delta = MeshLocalGuides[NextGuide] - MeshLocalGuides[GuideIndex];
				const double Length = Delta.Length();
				if (Length <= CrossingMergeDistance)
				{
					continue;
				}
				Hits.Reset();
				UE::Geometry::IMeshSpatial::FQueryOptions QueryOptions;
				QueryOptions.MaxDistance = Length;
				Surface.Tree->FindAllHitTriangles(FRay3d(MeshLocalGuides[GuideIndex], Delta / Length), Hits, QueryOptions);
				Hits.Sort([](const MeshIntersection::FHitIntersectionResult& A, const MeshIntersection::FHitIntersectionResult& B)
				{
					return A.Distance < B.Distance;
				});
				double LastDistance = -TNumericLimits<double>::Max();
				for (const MeshIntersection::FHitIntersectionResult& Hit : Hits)
				{
					if (Hit.Distance - LastDistance <= CrossingMergeDistance || Hit.Distance > Length)
					{
						continue;
					}
					LastDistance = Hit.Distance;

					Pathing::FSurfaceProjection CrossingProjection;
					CrossingProjection.SourceTriangleID = Hit.TriangleId;
					CrossingProjection.BarycentricCoordinates = Hit.BaryCoords;
					CrossingProjection.DistanceSquared = 0.0;
					CrossingProjection.bProjected = true;

					FRouteNode& Crossing = Work.Nodes.AddDefaulted_GetRef();
					Crossing.LinePosition = MeshLocalGuides[GuideIndex] + Delta * (Hit.Distance / Length);
					Crossing.StartGuide = GuideIndex;
					Crossing.EndGuide = NextGuide;
					Crossing.Alpha = static_cast<float>(FMath::Clamp(Hit.Distance / Length, 0.0, 1.0));
					Crossing.bGuidePoint = false;
					Crossing.AnchorIndex = AddAnchor(CrossingProjection);
					SegmentOfNode.Add(GuideIndex);
				}
			}

			const int32 NumNodes = Work.Nodes.Num();
			const int32 NumSpans = Work.bClosed ? NumNodes : NumNodes - 1;
			Work.Spans.SetNum(NumSpans);
			for (int32 SpanIndex = 0; SpanIndex < NumSpans; ++SpanIndex)
			{
				FRouteSpan& Span = Work.Spans[SpanIndex];
				Span.NodeA = SpanIndex;
				Span.NodeB = (SpanIndex + 1) % NumNodes;
				Span.Segment = SegmentOfNode[SpanIndex];
				const FRouteNode& A = Work.Nodes[Span.NodeA];
				const FRouteNode& B = Work.Nodes[Span.NodeB];
				// On Mesh routes every stretch. Around Mesh routes a stretch only when the straight line between its
				// ends runs inside the mesh; the middle of the line is asked, so a miscounted crossing cannot flip it.
				Span.bRoute = !bAround || (A.AnchorIndex != INDEX_NONE && B.AnchorIndex != INDEX_NONE
					&& Winding->IsInside((A.LinePosition + B.LinePosition) * 0.5));
			}
		}

		if (Works.IsEmpty())
		{
			continue;
		}

		// Stage 2: one working mesh copy for the whole mesh input, with every anchor poked in as a real vertex.
		Pathing::FSurfaceRouter Router(*Surface.Mesh);
		const TArray<Pathing::FSurfaceAnchor> Anchors = Router.InsertAnchors(AllProjections);

		// Stage 3, parallel: every routed stretch of every path. RouteSegment only reads the working mesh and writes
		// its own stretch, so stretches are independent. This is where the node's time goes.
		TArray<FRouteSpan*> RoutedSpans;
		for (FRoutePathWork& Work : Works)
		{
			for (FRouteSpan& Span : Work.Spans)
			{
				if (Span.bRoute) { RoutedSpans.Add(&Span); }
			}
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGRoutePathOnDynMeshElement::SolveSegments);
			TArray<const FRoutePathWork*> WorkOfSpan;
			WorkOfSpan.Reserve(RoutedSpans.Num());
			for (const FRoutePathWork& Work : Works)
			{
				for (const FRouteSpan& Span : Work.Spans)
				{
					if (Span.bRoute) { WorkOfSpan.Add(&Work); }
				}
			}
			const bool bParallel = RoutedSpans.Num() > 1 && (Settings->AllowsParallelInputs() && PCGUtilsParallelInputs::IsEnabledGlobally());
			ParallelFor(RoutedSpans.Num(), [&RoutedSpans, &WorkOfSpan, &Anchors, &Router](int32 Index)
			{
				FRouteSpan& Span = *RoutedSpans[Index];
				const FRoutePathWork& Work = *WorkOfSpan[Index];
				Span.Status = Router.RouteSegment(
					Anchors[Work.Nodes[Span.NodeA].AnchorIndex], Anchors[Work.Nodes[Span.NodeB].AnchorIndex], Span.Points);
			}, bParallel ? EParallelForFlags::Unbalanced : EParallelForFlags::ForceSingleThread);
		}

		// Stage 4, serial: join each path's stretches into one path and build its PCG data.
		for (FRoutePathWork& Work : Works)
		{
			const int32 NumNodes = Work.Nodes.Num();
			const int32 NumSpans = Work.Spans.Num();

			TArray<FVector3d> RoutedPositions;
			// Index-aligned with RoutedPositions: which guide points each routed point came from. Routing
			// inserts a point at every triangle crossing, so this correspondence is the only thing that lets the
			// routed path stay a mutation of the guide path rather than an unrelated new one.
			TArray<Common::FPathSourceRef> RoutedSources;
			TArray<bool> OnSurface;
			TArray<FSegmentFailure> Failures;
			TArray<double> SpanDistances;
			int32 NumLeftStraight = 0;

			auto AddPoint = [&RoutedPositions, &RoutedSources, &OnSurface](
				const FVector3d& Position, const Common::FPathSourceRef& Source, bool bOnSurface)
			{
				// Stretches meet at a shared node, and two guide points can land on one surface point.
				if (!RoutedPositions.IsEmpty() && bOnSurface && OnSurface.Last()
					&& FVector3d::DistSquared(RoutedPositions.Last(), Position) <= Pathing::PathJoinTolerance * Pathing::PathJoinTolerance)
				{
					return;
				}
				RoutedPositions.Add(Position);
				RoutedSources.Add(Source);
				OnSurface.Add(bOnSurface);
			};

			auto SpanSolved = [&Work](int32 SpanIndex)
			{
				if (!Work.Spans.IsValidIndex(SpanIndex)) { return false; }
				const FRouteSpan& Span = Work.Spans[SpanIndex];
				return Span.bRoute && (Span.Status == Pathing::ESurfaceRouteStatus::Ok || Span.Status == Pathing::ESurfaceRouteStatus::Coincident);
			};

			for (int32 NodeIndex = 0; NodeIndex < NumNodes; ++NodeIndex)
			{
				const FRouteNode& Node = Work.Nodes[NodeIndex];
				const Common::FPathSourceRef NodeSource{Node.StartGuide, Node.EndGuide, Node.Alpha};
				const bool bAnchored = Node.AnchorIndex != INDEX_NONE && Anchors[Node.AnchorIndex].bValid;

				// The stretch that arrives at this node, and the one that leaves it.
				const int32 PreviousSpan = (NodeIndex > 0) ? NodeIndex - 1 : (Work.bClosed ? NumSpans - 1 : INDEX_NONE);
				const int32 NextSpan = (NodeIndex < NumSpans) ? NodeIndex : INDEX_NONE;

				if (bAround)
				{
					// A node whose stretches both stayed straight is left where the guide path has it.
					const bool bOnSurface = bAnchored && (SpanSolved(PreviousSpan) || SpanSolved(NextSpan) || !Node.bGuidePoint);
					AddPoint(bOnSurface ? Anchors[Node.AnchorIndex].Position : Node.LinePosition, NodeSource, bOnSurface);
				}
				else if (bAnchored && (SpanSolved(PreviousSpan) || SpanSolved(NextSpan)))
				{
					AddPoint(Anchors[Node.AnchorIndex].Position, NodeSource, true);
				}

				if (NextSpan == INDEX_NONE)
				{
					continue;
				}
				const FRouteSpan& Span = Work.Spans[NextSpan];
				if (!Span.bRoute || Span.Status == Pathing::ESurfaceRouteStatus::Coincident)
				{
					continue;
				}
				if (Span.Status != Pathing::ESurfaceRouteStatus::Ok)
				{
					if (bAround)
					{
						++NumLeftStraight;
					}
					else
					{
						Failures.Add(FSegmentFailure{Span.Segment, Span.Segment, (Span.Segment + 1) % Work.NumGuides, Span.Status});
					}
					continue;
				}

				// The points strictly between the two nodes; the nodes themselves are added as nodes. Each records
				// where along its guide segment it sits, by arc length along the solved surface path, not by index,
				// because the solver spaces points by triangle crossings and index spacing would skew the blend.
				const FRouteNode& EndNode = Work.Nodes[Span.NodeB];
				const int32 StartGuide = Span.Segment;
				const int32 EndGuide = (Span.Segment + 1) % Work.NumGuides;
				const float StartAlpha = Node.bGuidePoint ? 0.0f : Node.Alpha;
				const float EndAlpha = EndNode.bGuidePoint ? 1.0f : EndNode.Alpha;

				SpanDistances.SetNumUninitialized(Span.Points.Num(), EAllowShrinking::No);
				SpanDistances[0] = 0.0;
				for (int32 Index = 1; Index < Span.Points.Num(); ++Index)
				{
					SpanDistances[Index] = SpanDistances[Index - 1] + FVector3d::Distance(Span.Points[Index - 1], Span.Points[Index]);
				}
				const double TotalLength = SpanDistances.Last();
				for (int32 Index = 1; Index + 1 < Span.Points.Num(); ++Index)
				{
					// A zero-length stretch has no meaningful parameter; its points all sit on the start node.
					const float Along = (TotalLength > UE_DOUBLE_SMALL_NUMBER)
						? static_cast<float>(SpanDistances[Index] / TotalLength) : 0.0f;
					AddPoint(Span.Points[Index], Common::FPathSourceRef{
						StartGuide, EndGuide, FMath::Clamp(FMath::Lerp(StartAlpha, EndAlpha, Along), 0.0f, 1.0f)}, true);
				}
			}

			for (int32 FailureIndex = 0; FailureIndex < Failures.Num(); ++FailureIndex)
			{
				if (FailureIndex >= MaxDetailedSegmentWarnings)
				{
					PCGLog::LogWarningOnGraph(FText::Format(
						LOCTEXT("MoreSegmentFailures",
							"Route Path On DynMesh could not solve {0} further segments of this path for the same reasons; only the first {1} are reported individually."),
						FText::AsNumber(Failures.Num() - MaxDetailedSegmentWarnings),
						FText::AsNumber(MaxDetailedSegmentWarnings)), Context);
					break;
				}
				PCGLog::LogWarningOnGraph(
					DescribeFailure(Failures[FailureIndex], Settings->MaxProjectionDistance), Context);
			}
			if (NumLeftStraight > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(
					LOCTEXT("AroundLeftStraight",
						"Route Path On DynMesh (Around Mesh) left {0} stretch(es) of an input path straight through the mesh: the points where the path goes in and comes out lie on mesh pieces that do not touch, so no surface path joins them."),
					FText::AsNumber(NumLeftStraight)), Context);
			}

			// A closed route ends back on its first point; drop that repeat so the output follows the same
			// closed-path convention as DynMesh Selection To Paths (first point never repeated at the end).
			const bool bFullyRouted = Failures.IsEmpty();
			if (Work.bClosed && bFullyRouted && RoutedPositions.Num() > 2
				&& FVector3d::DistSquared(RoutedPositions[0], RoutedPositions.Last())
					<= Pathing::PathJoinTolerance * Pathing::PathJoinTolerance)
			{
				RoutedPositions.Pop();
				RoutedSources.Pop();
				OnSurface.Pop();
			}

			if (RoutedPositions.Num() < 2)
			{
				PCGLog::LogWarningOnGraph(bFullyRouted
					? LOCTEXT("DegenerateRoutedPath",
						"Route Path On DynMesh produced no path for an input path: every one of its guide points projected onto the same surface location, leaving no geometry to route.")
					: LOCTEXT("NoRoutedPath",
						"Route Path On DynMesh produced no path for an input path: none of its segments could be solved."),
					Context);
				continue;
			}

			Common::FPathOutputOptions OutputOptions;
			OutputOptions.MeshToOutput = MeshToOutput;
			// A path whose closing segment failed is no longer a loop, and must not claim to be one.
			OutputOptions.bClosed = Work.bClosed && bFullyRouted;
			OutputOptions.IsClosedAttributeName = Settings->IsClosedAttributeName;
			OutputOptions.PointSteepness = Settings->PointSteepness;
			OutputOptions.NormalOffset = Work.NormalOffset;
			OutputOptions.OnSurface = OnSurface;

			// The routed path is this guide path, mutated onto the surface: it is initialized from the guide path so
			// its attributes survive, and RoutedSources says which guide points every routed point inherits from.
			if (Settings->MetadataInheritance != EPCGUtilsAttributeInheritance::None)
			{
				OutputOptions.Inheritance.SourceData = Work.GuideData;
				OutputOptions.Inheritance.PointSources = RoutedSources;
				OutputOptions.Inheritance.bInterpolate =
					(Settings->MetadataInheritance == EPCGUtilsAttributeInheritance::Interpolate);
			}

			UPCGPointArrayData* OutputData =
				Common::BuildPathData(Context, RoutedPositions, *Surface.Tree, OutputOptions);
			if (!OutputData)
			{
				continue;
			}

			if (bWriteIsInside)
			{
				UPCGMetadata* Metadata = OutputData->MutableMetadata();
				FPCGMetadataDomain* Elements = Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
				FPCGMetadataAttribute<bool>* IsInside = Elements ? Elements->FindOrCreateAttribute<bool>(
					Settings->IsInsideAttributeName, false, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true,
					/*bOverwriteIfTypeMismatch=*/true) : nullptr;
				if (IsInside)
				{
					auto Entries = OutputData->GetMetadataEntryValueRange();
					for (int32 Index = 0; Index < Entries.Num(); ++Index)
					{
						if (OnSurface[Index])
						{
							Elements->InitializeOnSet(Entries[Index]);
							IsInside->SetValue(Entries[Index], true);
						}
					}
				}
			}

			// Carry both sources' tags, so a routed path keeps its guide path's identity as well as the mesh's.
			FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(*Work.PathInput);
			Output.Data = OutputData;
			Output.Pin = PCGRoutePathOnDynMeshConstants::PathsOutputPin;
			Output.Tags.Append(MeshInput.Tagged.Tags);
		}
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
