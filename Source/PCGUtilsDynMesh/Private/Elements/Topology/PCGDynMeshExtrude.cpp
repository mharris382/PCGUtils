// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshExtrude.h"

#include "Data/PCGDynamicMeshData.h"
#include "Elements/Topology/PCGDynMeshFaceRegion.h"
#include "Operations/OffsetMeshRegion.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "PCGPin.h"
#include "PCGUtilsDynMesh.h"
#include "Spatial/PointHashGrid3.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshExtrude"

namespace
{
	class FExtrudeOperation final : public FPCGUtilsDynMeshTopologyOperation
	{
	public:
		FPCGUtilsInputShorthandDouble Distance;
		FGeometryScriptMeshLinearExtrudeOptions Options;
		EPCGUtilsDynMeshExtrudeDirection ExtrudeDirection = EPCGUtilsDynMeshExtrudeDirection::FixedDirection;
		double MaxCornerStretch = 4.0;
		EPCGUtilsDynMeshFaceRegionResult ResultRegion = EPCGUtilsDynMeshFaceRegionResult::Faces;
		/** Resolved on the game thread; evaluated per input in Execute. */
		PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleResolved VertexScale;
		/** Only set on the per-invocation copy: this input's values, by vertex ID of the mesh before extrusion. */
		TSharedPtr<const PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues> VertexValues;
		/**
		 * Only on the per-invocation copy, with Vertex Scale and Iterations: the evaluated vertex each new cap vertex took its
		 * value from, so a later pass gives the moved cap the same values (the position match only works before it moves).
		 */
		mutable TMap<int32, int32> CarriedValueVertex;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			if (Distance.IsConstant() && !VertexScale.IsEnabled())
			{
				return FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
			}

			// The operation is shared across inputs and must stay immutable, so the per-input distance and vertex
			// values are resolved into a local copy that runs this one invocation.
			FExtrudeOperation Resolved(*this);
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
				// Exactly the vertices of the faces Apply will extrude, evaluated before the mesh changes.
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
				if (!PCGUtilsDynMeshVertexScale::EvaluateForInput(VertexScale, Invocation.Context, Invocation.MeshData, *Mesh,
					Invocation.InputIndex, Invocation.InputCount, &Vertices, *Values))
				{
					return false;
				}
				Resolved.VertexValues = Values;
			}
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
			using namespace UE::Geometry;
			// The pass amount is computed in double and narrowed once, so one pass at scale 1 is the old float exactly.
			const float PassDistance = Pass.AmountScale == 1.0 ? Options.Distance : static_cast<float>(double(Options.Distance) * Pass.AmountScale);

			// Per-vertex distance. FOffsetMeshRegion keeps interior vertex IDs but gives the region's boundary vertices
			// (and bowtie or solid-shell duplicates) new IDs at the same position, so a vertex without a value takes the
			// value of the evaluated vertex it was split from, found by position.
			const double BaseDistance = PassDistance;
			TArray<FVector3d> EvaluatedPositions;
			TUniquePtr<TPointHashGrid3d<int32>> EvaluatedGrid;
			double MatchRadius = 0.0;
			if (VertexValues)
			{
				const FAxisAlignedBox3d Bounds = Mesh.GetBounds(true);
				MatchRadius = FMath::Max(Bounds.DiagonalLength() * 1.0e-6, 1.0e-4);
				EvaluatedGrid = MakeUnique<TPointHashGrid3d<int32>>(MatchRadius * 4.0, INDEX_NONE);
				EvaluatedPositions.SetNum(Mesh.MaxVertexID());
				for (const int32 VertexID : Mesh.VertexIndicesItr())
				{
					if (VertexValues->HasValue(VertexID))
					{
						EvaluatedPositions[VertexID] = Mesh.GetVertex(VertexID);
						EvaluatedGrid->InsertPointUnsafe(VertexID, EvaluatedPositions[VertexID]);
					}
				}
			}
			const TPointHashGrid3d<int32>* Grid = EvaluatedGrid.Get();
			const auto VertexDistance = [this, BaseDistance, &EvaluatedPositions, Grid, MatchRadius](int32 VertexID, const FVector3d& Position)
			{
				int32 ValueVertex = VertexID;
				if (!VertexValues->HasValue(ValueVertex))
				{
					if (const int32* Carried = CarriedValueVertex.Find(VertexID))
					{
						ValueVertex = *Carried;
					}
					else
					{
						ValueVertex = Grid->FindNearestInRadius(Position, MatchRadius,
							[&EvaluatedPositions, &Position](const int32& Other) { return FVector3d::DistSquared(EvaluatedPositions[Other], Position); }).Key;
						if (ValueVertex != INDEX_NONE) { CarriedValueVertex.Add(VertexID, ValueVertex); }
					}
				}
				return ValueVertex == INDEX_NONE ? BaseDistance : VertexValues->Apply(ValueVertex, BaseDistance);
			};

			for (TArray<int32>& Area : PCGUtilsDynMeshFaceRegion::SplitAreas(Mesh, Selection, Options.AreaMode))
			{
				FOffsetMeshRegion Extrude(&Mesh);
				Extrude.Triangles = MoveTemp(Area);
				if (ExtrudeDirection == EPCGUtilsDynMeshExtrudeDirection::FaceNormals)
				{
					// The engine's shell offset: each vertex along the angle-weighted average of its selected faces'
					// normals, lengthened so those faces stay parallel, Distance away. The default position function
					// applies DefaultOffsetDistance along that vector.
					Extrude.ExtrusionVectorType = FOffsetMeshRegion::EVertexExtrusionVectorType::SelectionTriNormalsAngleWeightedAdjusted;
					Extrude.MaxScaleForAdjustingTriNormalsOffset = FMath::Max(1.0, MaxCornerStretch);
					Extrude.DefaultOffsetDistance = PassDistance;
				}
				FVector3d Direction = Options.Direction;
				if (ExtrudeDirection == EPCGUtilsDynMeshExtrudeDirection::AverageFaceNormal)
				{
					Direction = FVector3d::Zero();
					for (int32 ID : Extrude.Triangles)
					{
						FVector3d Normal, Centroid;
						double TriangleArea;
						Mesh.GetTriInfo(ID, Normal, TriangleArea, Centroid);
						Direction += TriangleArea * Normal;
					}
					if (Normalize(Direction) <= 0) { Direction = Options.Direction; }
				}
				if (VertexValues)
				{
					if (ExtrudeDirection == EPCGUtilsDynMeshExtrudeDirection::FaceNormals)
					{
						// The engine default, Position + DefaultOffsetDistance * VertexVector, with the distance per vertex.
						Extrude.OffsetPositionFunc = [VertexDistance](const FVector3d& Position, const FVector3d& VertexVector, int32 VertexID)
						{ return Position + VertexDistance(VertexID, Position) * VertexVector; };
					}
					else
					{
						Extrude.OffsetPositionFunc = [Direction, VertexDistance](const FVector3d& Position, const FVector3d&, int32 VertexID)
						{ return Position + Direction * VertexDistance(VertexID, Position); };
					}
				}
				Direction *= PassDistance;
				if (!VertexValues && ExtrudeDirection != EPCGUtilsDynMeshExtrudeDirection::FaceNormals)
				{
					Extrude.OffsetPositionFunc = [Direction](const FVector3d& Position, const FVector3d&, int32) { return Position + Direction; };
				}
				Extrude.bIsPositiveOffset = PassDistance > 0;
				Extrude.UVScaleFactor = Options.UVScale;
				Extrude.bOffsetFullComponentsAsSolids = Options.bSolidsToShells;
				if (!Extrude.Apply()) { return false; }
				for (const auto& Region : Extrude.OffsetRegions)
				{
					PCGUtilsDynMeshFaceRegion::ApplyCapGroups(Mesh, Region.OffsetTids, Options.GroupOptions);
					PCGUtilsDynMeshFaceRegion::AppendResult(Region.OffsetTids, Region.StitchTriangles, ResultRegion, OutResult.ResultTriangles);
					OutResult.PrimaryTriangles.Append(Region.OffsetTids);
					PCGUtilsDynMeshFaceRegion::AppendLoops(Region.StitchTriangles, OutResult.SecondaryTriangles);
				}
			}
			return true;
		}
	};
}

UPCGDynMeshExtrudeSettings::UPCGDynMeshExtrudeSettings()
	: Distance(1.0, TEXT("ExtrudeDistance"))
{
}

#if WITH_EDITOR
FText UPCGDynMeshExtrudeSettings::GetDefaultNodeTitle() const { return LOCTEXT("Title", "DynMesh | Extrude Faces"); }
FText UPCGDynMeshExtrudeSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Extrudes selected faces along a fixed direction, the area's average normal, or each face's own normal (Per Face Normal, which keeps the area connected and every face parallel). Distance is a constant or is read per input from an @Data attribute (such as a path's PathHeight). The cap is the result selection by default; sides or both are optional. Can assign a named result PolyGroup and emit a reusable Selector on the Result pin. Supports DynMesh, Selection and Builder inputs (Builders only with a constant Distance).");
}

EPCGChangeType UPCGDynMeshExtrudeSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeSettings, Distance))
	{
		// Switching Distance between Constant and @Data decides whether the main pin accepts Builders.
		ChangeType |= EPCGChangeType::Structural;
	}
	if (PCGUtilsDynMeshVertexScale::IsPinChange(PropertyChangedEvent, GET_MEMBER_NAME_CHECKED(UPCGDynMeshExtrudeSettings, VertexScale)))
	{
		// Adds or removes the Painter pin.
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

FText UPCGDynMeshExtrudeSettings::GetBuilderInputRejectionReason() const
{
	if (PCGUtilsDynMeshVertexScale::UsesPainter(VertexScale))
	{
		return PCGUtilsDynMeshVertexScale::GetBuilderRejectionReason();
	}
	return LOCTEXT("BuilderRejected", "Extrude Faces reads Distance from @Data, and a Builder has no @Data until it is realized. Realize the Builder first, or set Distance to Constant.");
}

TArray<FPCGPinProperties> UPCGDynMeshExtrudeSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::InputPinProperties();
	// Optional, so after the Selector.
	PCGUtilsDynMeshVertexScale::AddPainterPin(Pins, VertexScale);
	return Pins;
}

void UPCGDynMeshExtrudeSettings::GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const
{
	AddSelectorOutput(OutOutputs, TEXT("Cap"), TEXT("Cap"), LOCTEXT("CapOut", "Bound Selector: the cap, the selected faces moved to their new place. Faces natively. With Iterations, the last pass's."),
		CapOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 1 }));
	AddSelectorOutput(OutOutputs, TEXT("Sides"), TEXT("Sides"), LOCTEXT("SidesOut", "Bound Selector: the side faces joining the cap to where it was. Faces natively. With Iterations, the last pass's sides (every pass's with Outputs Cover All Passes)."),
		SidesOutput, FPCGUtilsDynMeshLayerRule().AddFaces({ 2 }));
	AddSelectorOutput(OutOutputs, TEXT("CapRim"), TEXT("Cap Rim"), LOCTEXT("CapRimOut", "Bound Selector: the edges between the cap and the sides. Edges natively; vertices are their ends; faces those either side."),
		CapRimOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 1 }, { 2 }));
	AddSelectorOutput(OutOutputs, TEXT("BaseRim"), TEXT("Base Rim"), LOCTEXT("BaseRimOut", "Bound Selector: the edges where the sides meet the rest of the mesh, plus the sides' open edges (where the cap left an open border). Edges natively."),
		BaseRimOutput, FPCGUtilsDynMeshLayerRule().AddInterface({ 2 }, { 0 }).AddOpenEdges({ 2 }));
}

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGDynMeshExtrudeSettings::CreateTopologyOperation(FPCGContext* Context) const
{
	auto Operation = MakeShared<FExtrudeOperation>();
	// Painter pin read and external curve loaded here, on the game thread; Execute only evaluates.
	if (!PCGUtilsDynMeshVertexScale::Resolve(Context, VertexScale, Operation->VertexScale))
	{
		return nullptr;
	}
	Operation->Distance = Distance;
	Operation->Options.Distance = static_cast<float>(Distance.Constant);
	Operation->ExtrudeDirection = ExtrudeDirection;
	Operation->MaxCornerStretch = MaxCornerStretch;
	Operation->Options.Direction = Direction;
	Operation->Options.AreaMode = AreaMode;
	Operation->Options.GroupOptions = GroupOptions;
	Operation->Options.UVScale = UVScale;
	Operation->Options.bSolidsToShells = bSolidsToShells;
	Operation->ResultRegion = ResultRegion;
	return Operation;
}

#undef LOCTEXT_NAMESPACE
