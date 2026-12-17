// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "MeshConstraints.h"
#include "MeshConstraintsUtil.h"
#include "MeshSimplification.h"
#include "MeshSimplificationQuadrics.h"
#include "ProjectionTargets.h"
#include "UDynamicMesh.h"

#include <type_traits>

#define LOCTEXT_NAMESPACE "PCGUtilsDynMeshSimplifyParameters"

bool FPCGDynMeshSimplifyParameters::WantsAutoCompact() const
{
	switch (Mode)
	{
	case EPCGDynMeshSimplifyMode::Planar: return PlanarOptions.bAutoCompact;
	case EPCGDynMeshSimplifyMode::PolygroupTopology: return PolygroupOptions.bAutoCompact;
	case EPCGDynMeshSimplifyMode::TriangleCount:
	case EPCGDynMeshSimplifyMode::VertexCount:
	case EPCGDynMeshSimplifyMode::Tolerance:
	case EPCGDynMeshSimplifyMode::EdgeLength: return SimplifyOptions.bAutoCompact;
	default: return false;
	}
}

namespace PCGUtilsDynMeshSimplifyPrivate
{
	using namespace UE::Geometry;

	/**
	 * The overlay values at the selection border that unselected triangles use. The simplifier rewrites the attributes of
	 * the vertex it keeps, pinned or not; putting these back leaves every unselected triangle exactly as it was.
	 */
	template <typename OverlayType, typename ValueType>
	struct TBorderElements
	{
		struct FEntry { int32 Element; int32 Vertex; ValueType Value; };
		OverlayType* Overlay = nullptr;
		TArray<FEntry> Entries;

		TBorderElements(OverlayType* InOverlay, const FDynamicMesh3& Mesh, const TSet<int32>& Selected, const TSet<int32>& Border)
			: Overlay(InOverlay)
		{
			TSet<int32> Seen;
			for (const int32 Vid : Border)
			{
				Mesh.EnumerateVertexTriangles(Vid, [&](int32 Tid)
				{
					if (Selected.Contains(Tid) || !Overlay->IsSetTriangle(Tid)) { return; }
					const int32 Element = Overlay->GetElementIDAtVertex(Tid, Vid);
					bool bSeen = false;
					Seen.Add(Element, &bSeen);
					if (!bSeen) { Entries.Add({ Element, Vid, Overlay->GetElement(Element) }); }
				});
			}
		}

		void Restore() const
		{
			for (const FEntry& Entry : Entries)
			{
				if (Overlay->IsElement(Entry.Element) && Overlay->GetParentVertex(Entry.Element) == Entry.Vertex)
				{
					Overlay->SetElement(Entry.Element, Entry.Value);
				}
			}
		}
	};

	struct FBorderAttributes
	{
		TArray<TBorderElements<FDynamicMeshNormalOverlay, FVector3f>> Normals;
		TArray<TBorderElements<FDynamicMeshUVOverlay, FVector2f>> UVs;
		TArray<TBorderElements<FDynamicMeshColorOverlay, FVector4f>> Colors;

		FBorderAttributes(FDynamicMesh3& Mesh, const TSet<int32>& Selected, const TSet<int32>& Border)
		{
			FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
			if (!Attributes) { return; }
			for (int32 Layer = 0; Layer < Attributes->NumNormalLayers(); ++Layer)
			{
				Normals.Emplace(Attributes->GetNormalLayer(Layer), Mesh, Selected, Border);
			}
			for (int32 Layer = 0; Layer < Attributes->NumUVLayers(); ++Layer)
			{
				UVs.Emplace(Attributes->GetUVLayer(Layer), Mesh, Selected, Border);
			}
			if (Attributes->HasPrimaryColors())
			{
				Colors.Emplace(Attributes->PrimaryColors(), Mesh, Selected, Border);
			}
		}

		void Restore() const
		{
			for (const auto& Layer : Normals) { Layer.Restore(); }
			for (const auto& Layer : UVs) { Layer.Restore(); }
			for (const auto& Layer : Colors) { Layer.Restore(); }
		}
	};

	/** Which vertices a selection lets change. */
	struct FSelectionVertices
	{
		/** Every vertex of an unselected triangle. An edge with both ends pinned cannot collapse. */
		TSet<int32> Pinned;
		/** Pinned vertices that a selected triangle also uses. */
		TSet<int32> Border;
		int32 NumSelectedTriangles = 0;
		int32 NumSelectedVertices = 0;

		FSelectionVertices(const FDynamicMesh3& Mesh, const TSet<int32>& Selected)
		{
			TSet<int32> Used;
			for (const int32 Tid : Mesh.TriangleIndicesItr())
			{
				const bool bSelected = Selected.Contains(Tid);
				NumSelectedTriangles += bSelected ? 1 : 0;
				const FIndex3i Verts = Mesh.GetTriangle(Tid);
				for (int32 Corner = 0; Corner < 3; ++Corner) { (bSelected ? Used : Pinned).Add(Verts[Corner]); }
			}
			NumSelectedVertices = Used.Num();
			Border = Used.Intersect(Pinned);
		}

		void Pin(FMeshConstraints& Constraints) const
		{
			for (const int32 Vid : Pinned) { Constraints.SetOrUpdateVertexConstraint(Vid, FVertexConstraint::FullyConstrained()); }
		}
	};

	const FDynamicMeshWeightAttribute* FindWeights(const FDynamicMesh3& Mesh, const FGeometryScriptWeightMapDensity& Map)
	{
		const int32 Layer = Map.Handle.WeightMapAttributeLayerIndex;
		return Mesh.HasAttributes() && Layer >= 0 && Layer < Mesh.Attributes()->NumWeightLayers()
			? Mesh.Attributes()->GetWeightLayer(Layer) : nullptr;
	}

	double ClampedWeight(const FDynamicMeshWeightAttribute* Weights, int32 Vid)
	{
		float Value = 0.0f;
		Weights->GetValue(Vid, &Value);
		return FMath::Clamp(Value, 0.0f, 1.0f);
	}

	/** Scales an edge measure by 2^(density * weight), taking the end that gives the larger measure. */
	TFunction<double(const FDynamicMesh3&, int, int)> EdgeScale(const FDynamicMesh3& Mesh, const FGeometryScriptWeightMapDensity& Map)
	{
		const FDynamicMeshWeightAttribute* Weights = FindWeights(Mesh, Map);
		if (!Weights) { return nullptr; }
		return [Weights, Density = static_cast<double>(Map.RelativeDensity)](const FDynamicMesh3&, int A, int B)
		{
			const double WeightA = ClampedWeight(Weights, A), WeightB = ClampedWeight(Weights, B);
			return FMath::Pow(0.5, -Density * (Density < 0.0 ? FMath::Max(WeightA, WeightB) : FMath::Min(WeightA, WeightB)));
		};
	}

	template <typename SimplifierType>
	void RunSimplifier(FDynamicMesh3& Mesh, const FPCGDynMeshSimplifyParameters& Parameters, const TSet<int32>* Selected)
	{
		const FGeometryScriptSimplifyMeshOptions& Options = Parameters.SimplifyOptions;
		SimplifierType Simplifier(&Mesh);
		if constexpr (std::is_same_v<SimplifierType, TMeshSimplification<FAttrBasedQuadricErrorV2d>>)
		{
			Simplifier.QuadricOptions.QuadricVariant = Options.QuadricVariant == EGeometryScriptMeshSimplificationQuadricVariant::PlaneQuadric
				? FAttrBasedQuadricErrorV2d::EQuadricVariant::PlaneQuadric : FAttrBasedQuadricErrorV2d::EQuadricVariant::TriangleQuadric;
			Simplifier.QuadricOptions.NormalAttributeWeight = Options.NormalAttributeWeight;
			Simplifier.QuadricOptions.TangentAttributeWeight = Options.TangentAttributeWeight;
			Simplifier.QuadricOptions.ColorAttributeWeight = Options.ColorAttributeWeight;
			Simplifier.QuadricOptions.TexCoordAttributeWeight = Options.TexCoordAttributeWeight;
			Simplifier.QuadricOptions.ScaleCorrection = Options.ScaleCorrection;
		}
		Simplifier.ProjectionMode = SimplifierType::ETargetProjectionMode::NoProjection;
		Simplifier.DEBUG_CHECK_LEVEL = 0;
		Simplifier.bRetainQuadricMemory = Options.bRetainQuadricMemory;
		Simplifier.bAllowSeamCollapse = Options.bAllowSeamCollapse;
		if (Options.bAllowSeamCollapse)
		{
			Simplifier.SetEdgeFlipTolerance(1.e-5);
			if (Mesh.HasAttributes()) { Mesh.Attributes()->SplitAllBowties(); }
		}

		// The engine class declares these three without a value and reads them after every collapse.
		Simplifier.MeshBoundaryConstraint = EEdgeRefineFlags::NoFlip;
		Simplifier.GroupBoundaryConstraint = EEdgeRefineFlags::NoConstraint;
		Simplifier.MaterialBoundaryConstraint = EEdgeRefineFlags::NoConstraint;
		FMeshConstraints Constraints;
		FMeshConstraintsUtil::ConstrainAllBoundariesAndSeams(Constraints, Mesh,
			Simplifier.MeshBoundaryConstraint, Simplifier.GroupBoundaryConstraint, Simplifier.MaterialBoundaryConstraint,
			Options.bAllowSeamSplits, Options.bAllowSeamSmoothing, Options.bAllowSeamCollapse);

		TOptional<FSelectionVertices> Selection;
		TOptional<FBorderAttributes> Border;
		if (Selected)
		{
			Selection.Emplace(Mesh, *Selected);
			Selection->Pin(Constraints);
			Border.Emplace(Mesh, *Selected, Selection->Border);
		}
		Simplifier.SetExternalConstraints(MoveTemp(Constraints));

		if (Options.bPreserveVertexPositions)
		{
			Simplifier.CollapseMode = SimplifierType::ESimplificationCollapseModes::MinimalExistingVertexError;
		}
		if (const FDynamicMeshWeightAttribute* Weights = FindWeights(Mesh, Options.QuadricErrorWeightMap))
		{
			// Squared, because a quadric error is a squared distance.
			Simplifier.CustomQuadricErrorScaleF = [Weights, Density = static_cast<double>(Options.QuadricErrorWeightMap.RelativeDensity)](const FDynamicMesh3&, int Vid)
			{
				return FMath::Pow(0.5, -2.0 * Density * ClampedWeight(Weights, Vid));
			};
		}
		Simplifier.RegularizeWeight = Options.RegularizeWeight;

		const int32 KeptTriangles = Selection ? Mesh.TriangleCount() - Selection->NumSelectedTriangles : 0;
		const int32 KeptVertices = Selection ? Mesh.VertexCount() - Selection->NumSelectedVertices : 0;
		switch (Parameters.Mode)
		{
		case EPCGDynMeshSimplifyMode::TriangleCount:
			Simplifier.SimplifyToTriangleCount(KeptTriangles + FMath::Max(1, Parameters.TargetTriangleCount));
			break;
		case EPCGDynMeshSimplifyMode::VertexCount:
			Simplifier.SimplifyToVertexCount(KeptVertices + FMath::Max(1, Parameters.TargetVertexCount));
			break;
		case EPCGDynMeshSimplifyMode::EdgeLength:
			Simplifier.CustomEdgeLengthScaleF = EdgeScale(Mesh, Options.EdgeLengthWeightMap);
			Simplifier.SimplifyToEdgeLength(FMath::Max(0.0, Parameters.TargetEdgeLength));
			break;
		case EPCGDynMeshSimplifyMode::Tolerance:
		{
			FDynamicMesh3 Original;
			Original.Copy(Mesh, false, false, false, false);
			FDynamicMeshAABBTree3 Spatial(&Original, true);
			FMeshProjectionTarget Target(&Original, &Spatial);
			Simplifier.SetProjectionTarget(&Target);
			Simplifier.CustomGeometricErrorScaleF = EdgeScale(Mesh, Options.GeometricToleranceWeightMap);
			Simplifier.GeometricErrorConstraint = SimplifierType::EGeometricErrorCriteria::PredictedPointToProjectionTarget;
			Simplifier.GeometricErrorTolerance = FMath::Max(0.0f, Parameters.GeometricTolerance);
			Simplifier.SimplifyToTriangleCount(1);
			break;
		}
		default: checkNoEntry();
		}

		if (Border) { Border->Restore(); }
	}

	void RunPlanar(FDynamicMesh3& Mesh, const FGeometryScriptPlanarSimplifyOptions& Options, const TSet<int32>* Selected)
	{
		FQEMSimplification Simplifier(&Mesh);
		Simplifier.CollapseMode = FQEMSimplification::ESimplificationCollapseModes::AverageVertexPosition;
		Simplifier.MeshBoundaryConstraint = Simplifier.GroupBoundaryConstraint = Simplifier.MaterialBoundaryConstraint = EEdgeRefineFlags::NoConstraint;
		if (Selected)
		{
			FMeshConstraints Constraints;
			FSelectionVertices(Mesh, *Selected).Pin(Constraints);
			Simplifier.SetExternalConstraints(MoveTemp(Constraints));
		}
		Simplifier.SimplifyToMinimalPlanar(FMath::Max(0.00001, Options.AngleThreshold));
	}

	void Run(FDynamicMesh3& Mesh, const FPCGDynMeshSimplifyParameters& Parameters, const TSet<int32>* Selected)
	{
		if (Parameters.Mode == EPCGDynMeshSimplifyMode::Planar)
		{
			RunPlanar(Mesh, Parameters.PlanarOptions, Selected);
			return;
		}
		switch (Parameters.SimplifyOptions.Method)
		{
		case EGeometryScriptRemoveMeshSimplificationType::AttributeAware:
			RunSimplifier<FAttrMeshSimplification>(Mesh, Parameters, Selected); break;
		case EGeometryScriptRemoveMeshSimplificationType::VolumePreserving:
			RunSimplifier<FVolPresMeshSimplification>(Mesh, Parameters, Selected); break;
		case EGeometryScriptRemoveMeshSimplificationType::AttributeAwareV2:
			RunSimplifier<TMeshSimplification<FAttrBasedQuadricErrorV2d>>(Mesh, Parameters, Selected); break;
		default:
			RunSimplifier<FQEMSimplification>(Mesh, Parameters, Selected); break;
		}
	}
}

bool PCGUtilsDynMeshSimplify::SupportsSelectedTriangles(EPCGDynMeshSimplifyMode Mode)
{
	return Mode != EPCGDynMeshSimplifyMode::PolygroupTopology && Mode != EPCGDynMeshSimplifyMode::ClusterEdgeLength;
}

void PCGUtilsDynMeshSimplify::ApplySimplify(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters,
	bool bSuppressAutoCompact, const TSet<int32>* SelectedTriangles)
{
	if (!Mesh)
	{
		return;
	}

	if (SupportsSelectedTriangles(Parameters.Mode))
	{
		const bool bCompact = !bSuppressAutoCompact && Parameters.WantsAutoCompact();
		Mesh->EditMesh([&](UE::Geometry::FDynamicMesh3& EditMesh)
		{
			PCGUtilsDynMeshSimplifyPrivate::Run(EditMesh, Parameters, SelectedTriangles);
			if (bCompact) { EditMesh.CompactInPlace(); }
		}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
		return;
	}
	checkf(!SelectedTriangles, TEXT("This simplify mode runs on a whole mesh only; extract the selection first."));

	FGeometryScriptPolygroupSimplifyOptions Polygroups = Parameters.PolygroupOptions;
	if (bSuppressAutoCompact)
	{
		Polygroups.bAutoCompact = false;
	}

	switch (Parameters.Mode)
	{
	case EPCGDynMeshSimplifyMode::PolygroupTopology:
		UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToPolygroupTopology(
			Mesh, Polygroups, Parameters.GroupLayer); break;
	case EPCGDynMeshSimplifyMode::ClusterEdgeLength:
		UGeometryScriptLibrary_MeshSimplifyFunctions::ApplyClusterSimplifyToEdgeLength(
			Mesh, Parameters.TargetEdgeLength, Parameters.ClusterOptions); break;
	}
}

FText PCGUtilsDynMeshSimplify::ModeText(EPCGDynMeshSimplifyMode Mode)
{
	switch (Mode)
	{
	case EPCGDynMeshSimplifyMode::Planar: return LOCTEXT("Planar", "Planar");
	case EPCGDynMeshSimplifyMode::PolygroupTopology: return LOCTEXT("Polygroups", "Polygroup Topology");
	case EPCGDynMeshSimplifyMode::TriangleCount: return LOCTEXT("Triangles", "Triangle Count");
	case EPCGDynMeshSimplifyMode::VertexCount: return LOCTEXT("Vertices", "Vertex Count");
	case EPCGDynMeshSimplifyMode::Tolerance: return LOCTEXT("Tolerance", "Tolerance");
	case EPCGDynMeshSimplifyMode::EdgeLength: return LOCTEXT("EdgeLength", "Edge Length");
	case EPCGDynMeshSimplifyMode::ClusterEdgeLength: return LOCTEXT("Cluster", "Cluster Edge Length");
	default: return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
