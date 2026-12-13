// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshInset.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/DynamicVertexAttribute.h"
#include "DynamicMesh/MeshNormals.h"
#include "UDynamicMesh.h"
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
		// Vertex Scale is resolved by the process base into the inherited VertexScale; evaluated per input in Execute.
		/** Only on the per-invocation copy: this input's values, by vertex ID of the mesh before the inset. */
		TSharedPtr<const PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues> VertexValues;
		/** Only on the per-invocation copy: the evaluated vertex each split-off inner vertex takes its value from, across passes. */
		mutable TMap<int32, int32> CarriedValueVertex;
		/** Only on the per-invocation copy: areas skipped because a zero-weight vertex could not be welded. */
		mutable int32 SkippedAreas = 0;
		FPCGContext* LogContext = nullptr;
		int32 LogInputIndex = 0;

		/** An inset only touches the faces it insets and their ring, so islands can be inset apart. */
		virtual bool SupportsIslandExecute() const override { return TopologyOptionsAllowIslands(); }

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			if (Distance.IsConstant() && !VertexScale.IsEnabled())
			{
				return FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
			}

			// The operation is shared across inputs and must stay immutable, so the per-input distance and vertex
			// values are resolved into a local copy that runs this one invocation.
			FInsetOperation Resolved(*this);
			if (!Distance.IsConstant())
			{
				const UPCGDynamicMeshData* Source = Invocation.SourceMeshData ? Invocation.SourceMeshData : Invocation.MeshData;
				double Value = 0.0;
				FText Error;
				if (!Distance.TryReadDataValue(Source, Value, Error, LOCTEXT("DistanceLabel", "Distance"), Invocation.InputIndex))
				{
					PCGLog::LogErrorOnGraph(Error, Invocation.Context);
					return false;
				}
				Resolved.Distance.Input = EPCGUtilsInputValueType::Constant;
				Resolved.Options.Distance = static_cast<float>(Value);
			}
			if (VertexScale.IsEnabled())
			{
				const UDynamicMesh* Object = Invocation.MeshData ? Invocation.MeshData->GetDynamicMesh() : nullptr;
				const UE::Geometry::FDynamicMesh3* Mesh = Object ? Object->GetMeshPtr() : nullptr;
				if (!Mesh)
				{
					return false;
				}
				// Exactly the vertices of the faces Apply will inset, evaluated before the mesh changes.
				const UE::Geometry::FGeometrySelection* Selection = Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr;
				TArray<int32> Vertices;
				if (!Selection || !Selection->Selection.IsEmpty())
				{
					for (const TArray<int32>& Area : PCGUtilsDynMeshFaceRegion::SplitAreas(*Mesh, Selection, Options.AreaMode))
					{
						for (const int32 TriangleID : Area)
						{
							const UE::Geometry::FIndex3i Triangle = Mesh->GetTriangle(TriangleID);
							Vertices.Append({Triangle.A, Triangle.B, Triangle.C});
						}
					}
				}
				TSharedPtr<PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues> Values =
					MakeShared<PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues>();
				if (!EvaluateVertexScale(Invocation, *Mesh, &Vertices, *Values))
				{
					return false;
				}
				Resolved.VertexValues = Values;
				Resolved.LogContext = Invocation.Context;
				Resolved.LogInputIndex = Invocation.InputIndex;
			}
			const bool bOk = Resolved.FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
			if (Resolved.SkippedAreas > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("SkippedZeroWeightAreas",
					"Inset Faces (input {0}): Vertex Scale gave {1} area(s) a vertex with weight 0 whose zero-width ring could not be welded shut; those areas were left un-inset."),
					FText::AsNumber(Invocation.InputIndex), FText::AsNumber(Resolved.SkippedAreas)), Invocation.Context);
			}
			return bOk;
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
				if (VertexValues && PassDistance != 0.0f)
				{
					if (!ApplyScaledArea(Mesh, MoveTemp(Area), PassDistance, OutResult)) { return false; }
					continue;
				}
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

		/** The evaluated vertex VertexID takes its value from: itself, the one it was split from, or none. */
		int32 ValueVertexOf(int32 VertexID) const
		{
			if (VertexValues->HasValue(VertexID)) { return VertexID; }
			const int32* Carried = CarriedValueVertex.Find(VertexID);
			return Carried ? *Carried : INDEX_NONE;
		}

		void ConfigureInset(UE::Geometry::FInsetMeshRegion& Inset, float PassDistance) const
		{
			Inset.InsetDistance = PassDistance;
			Inset.bReproject = PassDistance >= 0 && Options.bReproject;
			Inset.Softness = Options.Softness;
			Inset.bSolveRegionInteriors = !Options.bBoundaryOnly;
			Inset.AreaCorrection = Options.AreaScale;
			Inset.UVScaleFactor = Options.UVScale;
		}

		/**
		 * One area with Vertex Scale: the uniform inset at PassDistance, then each inner vertex moved back toward the
		 * position its source vertex had before the pass, keeping weight w = Apply(PassDistance, value) / PassDistance of
		 * the move. A temporary vertex attribute carries each vertex's pre-pass ID through the engine's vertex splits (a
		 * split copies it). Vertices with weight 0 end on their source: the stitch edge to it is collapsed so no
		 * zero-area face is left. If a collapse is refused, the area is restored as it was and counted in SkippedAreas.
		 */
		bool ApplyScaledArea(UE::Geometry::FDynamicMesh3& Mesh, TArray<int32>&& AreaTriangles, float PassDistance,
			FPCGUtilsDynMeshTopologyPassResult& OutResult) const
		{
			using namespace UE::Geometry;
			static const FName SourceAttributeName(TEXT("PCGUtilsInsetVertexSource"));
			constexpr double ZeroWeight = 1.0e-6;

			// Pre-pass positions and weights of the area's vertices, by pre-pass vertex ID.
			TMap<int32, FVector3d> PrePositions;
			TMap<int32, double> Weights;
			bool bAnyZero = false;
			for (const int32 TriangleID : AreaTriangles)
			{
				const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 VertexID = Triangle[Corner];
					if (PrePositions.Contains(VertexID)) { continue; }
					PrePositions.Add(VertexID, Mesh.GetVertex(VertexID));
					const int32 ValueVertex = ValueVertexOf(VertexID);
					const double Weight = ValueVertex == INDEX_NONE ? 1.0
						: VertexValues->Apply(ValueVertex, double(PassDistance)) / double(PassDistance);
					Weights.Add(VertexID, Weight);
					bAnyZero |= FMath::Abs(Weight) <= ZeroWeight;
				}
			}
			// Only needed to undo the area when a weld is refused.
			TUniquePtr<FDynamicMesh3> Snapshot = bAnyZero ? MakeUnique<FDynamicMesh3>(Mesh) : nullptr;

			const bool bHadAttributes = Mesh.HasAttributes();
			if (!bHadAttributes) { Mesh.EnableAttributes(); }
			TDynamicMeshVertexAttribute<int32, 1>* SourceAttribute = new TDynamicMeshVertexAttribute<int32, 1>(&Mesh);
			Mesh.Attributes()->AttachAttribute(SourceAttributeName, SourceAttribute);
			for (const TPair<int32, FVector3d>& Pair : PrePositions)
			{
				const int32 Encoded = Pair.Key + 1; // 0 means a vertex the inset added with no source.
				SourceAttribute->SetValue(Pair.Key, &Encoded);
			}

			FInsetMeshRegion Inset(&Mesh);
			Inset.Triangles = MoveTemp(AreaTriangles);
			ConfigureInset(Inset, PassDistance);
			const bool bApplied = Inset.Apply();

			// Each inner vertex's source, read before the attribute goes (a collapse would blend it).
			TMap<int32, int32> InnerSources;
			if (bApplied)
			{
				for (const auto& Region : Inset.InsetRegions)
				{
					for (const int32 TriangleID : Region.InitialTriangles)
					{
						if (!Mesh.IsTriangle(TriangleID)) { continue; }
						const FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
						for (int32 Corner = 0; Corner < 3; ++Corner)
						{
							int32 Encoded = 0;
							SourceAttribute->GetValue(Triangle[Corner], &Encoded);
							if (Encoded > 0 && PrePositions.Contains(Encoded - 1)) { InnerSources.Add(Triangle[Corner], Encoded - 1); }
						}
					}
				}
			}
			Mesh.Attributes()->RemoveAttribute(SourceAttributeName);
			if (!bHadAttributes) { Mesh.DiscardAttributes(); }
			if (!bApplied) { return false; }

			// Blend along the chord, and remember where each split-off vertex takes its value from in later passes.
			TArray<TPair<int32, int32>> ZeroVertices; // inner vertex, source
			for (const TPair<int32, int32>& Pair : InnerSources)
			{
				const double Weight = Weights.FindChecked(Pair.Value);
				const FVector3d Pre = PrePositions.FindChecked(Pair.Value);
				Mesh.SetVertex(Pair.Key, Pre + Weight * (Mesh.GetVertex(Pair.Key) - Pre));
				if (Pair.Key != Pair.Value)
				{
					const int32 ValueVertex = ValueVertexOf(Pair.Value);
					if (ValueVertex != INDEX_NONE) { CarriedValueVertex.Add(Pair.Key, ValueVertex); }
				}
				if (FMath::Abs(Weight) <= ZeroWeight)
				{
					Mesh.SetVertex(Pair.Key, Pre);
					ZeroVertices.Add(Pair);
				}
			}

			// Weld each zero-weight inner vertex into the ring vertex left at its source position.
			const double WeldTolerance = FMath::Max(Mesh.GetBounds(true).DiagonalLength() * 1.0e-9, 1.0e-9);
			for (const TPair<int32, int32>& Pair : ZeroVertices)
			{
				if (!Mesh.IsVertex(Pair.Key)) { continue; }
				const FVector3d Pre = PrePositions.FindChecked(Pair.Value);
				int32 Base = INDEX_NONE;
				for (const int32 Neighbour : Mesh.VtxVerticesItr(Pair.Key))
				{
					if (!InnerSources.Contains(Neighbour) && FVector3d::DistSquared(Mesh.GetVertex(Neighbour), Pre) <= WeldTolerance * WeldTolerance)
					{
						Base = Neighbour;
						break;
					}
				}
				if (Base == INDEX_NONE)
				{
					continue; // An interior vertex: it stays where it was, and no face around it is degenerate.
				}
				FDynamicMesh3::FEdgeCollapseInfo CollapseInfo;
				if (Mesh.CollapseEdge(Base, Pair.Key, CollapseInfo) != EMeshResult::Ok)
				{
					Mesh = MoveTemp(*Snapshot);
					++SkippedAreas;
					return true;
				}
			}

			for (const auto& Region : Inset.InsetRegions)
			{
				TArray<int32> Inner, Stitch;
				for (const int32 TriangleID : Region.InitialTriangles) { if (Mesh.IsTriangle(TriangleID)) { Inner.Add(TriangleID); } }
				TArray<TArray<int32>> StitchLoops;
				for (const TArray<int32>& Loop : Region.StitchTriangles)
				{
					TArray<int32>& Kept = StitchLoops.Emplace_GetRef();
					for (const int32 TriangleID : Loop) { if (Mesh.IsTriangle(TriangleID)) { Kept.Add(TriangleID); Stitch.Add(TriangleID); } }
				}
				if (Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
				{
					// The inset computed normals for the uniform positions; these faces moved since.
					TArray<int32> Moved = Inner;
					Moved.Append(Stitch);
					FMeshNormals::RecomputeOverlayTriNormals(Mesh, Moved, /*bAreaWeighted=*/true, /*bAngleWeighted=*/true);
				}
				PCGUtilsDynMeshFaceRegion::ApplyCapGroups(Mesh, Inner, Options.GroupOptions);
				PCGUtilsDynMeshFaceRegion::AppendResult(Inner, StitchLoops, ResultRegion, OutResult.ResultTriangles);
				OutResult.PrimaryTriangles.Append(Inner);
				PCGUtilsDynMeshFaceRegion::AppendLoops(StitchLoops, OutResult.SecondaryTriangles);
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
	const FText VertexScaleReason = Super::GetBuilderInputRejectionReason();
	if (!VertexScaleReason.IsEmpty())
	{
		return VertexScaleReason;
	}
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
