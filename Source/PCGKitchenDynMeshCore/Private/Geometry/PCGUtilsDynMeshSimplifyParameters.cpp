// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "ConstrainedDelaunay2.h"
#include "GroupTopology.h"
#include "MeshConstraints.h"
#include "MeshConstraintsUtil.h"
#include "MeshSimplification.h"
#include "MeshSimplificationQuadrics.h"
#include "Operations/PolygroupRemesh.h"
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

namespace PCGUtilsDynMeshSimplifyPrivate
{
	/** The modes that rebuild the whole mesh they are given, renumbering its elements. */
	void RunRebuild(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters, bool bCompact)
	{
		if (Parameters.Mode == EPCGDynMeshSimplifyMode::ClusterEdgeLength)
		{
			UGeometryScriptLibrary_MeshSimplifyFunctions::ApplyClusterSimplifyToEdgeLength(
				Mesh, Parameters.TargetEdgeLength, Parameters.ClusterOptions);
			return;
		}
		FGeometryScriptPolygroupSimplifyOptions Options = Parameters.PolygroupOptions;
		Options.bAutoCompact = bCompact;
		UGeometryScriptLibrary_MeshSimplifyFunctions::ApplySimplifyToPolygroupTopology(Mesh, Options, Parameters.GroupLayer);
	}

	/** Geometry Script's Simplify To Polygroup Topology, keeping the vertices in Kept as if they were group corners. */
	void RunPolygroupKeeping(FDynamicMesh3& Mesh, const FPCGDynMeshSimplifyParameters& Parameters, const TSet<int32>& Kept)
	{
		const FGeometryScriptGroupLayer& Layer = Parameters.GroupLayer;
		TUniquePtr<FGroupTopology> Topology;
		if (Layer.bDefaultLayer)
		{
			if (!Mesh.HasTriangleGroups()) { return; }
			Topology = MakeUnique<FGroupTopology>(&Mesh, true);
		}
		else
		{
			if (!Mesh.HasAttributes() || Layer.ExtendedLayerIndex < 0 || Layer.ExtendedLayerIndex >= Mesh.Attributes()->NumPolygroupLayers()) { return; }
			Topology = MakeUnique<FGroupTopology>(&Mesh, Mesh.Attributes()->GetPolygroupLayer(Layer.ExtendedLayerIndex), true);
		}
		for (const int32 Vid : Kept)
		{
			FGroupTopology::FCorner Corner;
			Corner.VertexID = Vid;
			Topology->Corners.Add(MoveTemp(Corner));
		}
		FPolygroupRemesh Remesh(&Mesh, Topology.Get(), ConstrainedDelaunayTriangulate<double>);
		Remesh.SimplificationAngleTolerance = Parameters.PolygroupOptions.AngleThreshold;
		Remesh.Compute();
	}

	int32 CountOpenEdges(const FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 Eid : Mesh.BoundaryEdgeIndicesItr()) { (void)Eid; ++Count; }
		return Count;
	}

	/** Makes triangles around Vid share an overlay element where theirs hold exactly the same value. */
	template <typename OverlayType>
	void ShareEqualElements(OverlayType* Overlay, int32 Vid)
	{
		TArray<int> Elements;
		Overlay->GetVertexElements(Vid, Elements);
		for (int32 First = 0; First < Elements.Num(); ++First)
		{
			for (int32 Second = Elements.Num() - 1; Second > First; --Second)
			{
				if (Overlay->GetElement(Elements[First]) == Overlay->GetElement(Elements[Second]))
				{
					Overlay->MergeElement(Elements[Second], Elements[First]);
					Elements.RemoveAt(Second);
				}
			}
		}
	}

	/**
	 * Cuts the selection out, rebuilds it and joins it back by position: the rebuild renumbers every element, so IDs
	 * cannot be used. False, with Mesh unchanged, if any border edge found no partner or the rebuild tore the selection.
	 */
	bool RebuildSelection(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters, const TSet<int32>& Selected, bool bCompact)
	{
		const FDynamicMesh3 Original(Mesh->GetMeshRef());
		const FSelectionVertices Vertices(Original, Selected);

		FDynamicMesh3 Cut(Original), Rest(Original);
		for (const int32 Tid : Original.TriangleIndicesItr())
		{
			(Selected.Contains(Tid) ? Rest : Cut).RemoveTriangle(Tid, /*bRemoveIsolatedVertices=*/true, /*bPreserveManifold=*/false);
		}
		TSet<int32> BorderEdges;
		for (const int32 Eid : Original.EdgeIndicesItr())
		{
			const FIndex2i Triangles = Original.GetEdgeT(Eid);
			if (Triangles.B != FDynamicMesh3::InvalidID && Selected.Contains(Triangles.A) != Selected.Contains(Triangles.B)) { BorderEdges.Add(Eid); }
		}
		const int32 OwnOpenEdges = CountOpenEdges(Cut) - BorderEdges.Num();

		// The mesh object is lent to the rebuild, so no temporary object is needed (this can run off the game thread).
		auto SetMesh = [Mesh](FDynamicMesh3&& Value)
		{
			Mesh->EditMesh([&Value](FDynamicMesh3& EditMesh) { EditMesh = MoveTemp(Value); },
				EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
		};
		if (Parameters.Mode == EPCGDynMeshSimplifyMode::PolygroupTopology)
		{
			RunPolygroupKeeping(Cut, Parameters, Vertices.Border);
		}
		else
		{
			FPCGDynMeshSimplifyParameters FixedBorder = Parameters;
			FixedBorder.ClusterOptions.EdgeConstraints.MeshBoundary = EGeometryScriptClusterSimplifyConstraintLevel::Fixed;
			SetMesh(MoveTemp(Cut));
			RunRebuild(Mesh, FixedBorder, /*bCompact=*/false);
			Mesh->EditMesh([&Cut](FDynamicMesh3& EditMesh) { Cut = MoveTemp(EditMesh); },
				EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
		}

		bool bFits = CountOpenEdges(Cut) - BorderEdges.Num() <= OwnOpenEdges;
		if (bFits)
		{
			FMeshIndexMappings Maps;
			FDynamicMeshEditor(&Rest).AppendMesh(&Cut, Maps);
			if (Cut.HasTriangleGroups() && Rest.HasTriangleGroups())
			{
				// AppendMesh gives the copy new group IDs.
				for (const TPair<int32, int32>& Pair : Maps.GetTriangleMap().GetForwardMap())
				{
					Rest.SetTriangleGroup(Pair.Value, Cut.GetTriangleGroup(Pair.Key));
				}
			}

			FMergeCoincidentMeshEdges Merge(&Rest);
			Merge.EdgesToMerge = &BorderEdges;
			Merge.Apply();
			for (const int32 Eid : BorderEdges) { bFits &= !Rest.IsEdge(Eid) || !Rest.IsBoundaryEdge(Eid); }
		}
		if (!bFits)
		{
			SetMesh(FDynamicMesh3(Original));
			return false;
		}

		if (FDynamicMeshAttributeSet* Attributes = Rest.Attributes())
		{
			// Either copy of a border vertex may have survived the merge, so go by the edges around both.
			TSet<FVector3d> BorderPositions;
			for (const int32 Vid : Vertices.Border) { BorderPositions.Add(Original.GetVertex(Vid)); }
			for (const int32 Vid : Rest.VertexIndicesItr())
			{
				if (!BorderPositions.Contains(Rest.GetVertex(Vid))) { continue; }
				for (int32 Layer = 0; Layer < Attributes->NumNormalLayers(); ++Layer) { ShareEqualElements(Attributes->GetNormalLayer(Layer), Vid); }
				for (int32 Layer = 0; Layer < Attributes->NumUVLayers(); ++Layer) { ShareEqualElements(Attributes->GetUVLayer(Layer), Vid); }
				if (Attributes->HasPrimaryColors()) { ShareEqualElements(Attributes->PrimaryColors(), Vid); }
			}
		}
		if (bCompact) { Rest.CompactInPlace(); }
		SetMesh(MoveTemp(Rest));
		return true;
	}
}

bool PCGUtilsDynMeshSimplify::ApplySimplify(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters,
	bool bSuppressAutoCompact, const TSet<int32>* SelectedTriangles)
{
	if (!Mesh || Parameters.Mode == EPCGDynMeshSimplifyMode::Ratio || Parameters.Mode == EPCGDynMeshSimplifyMode::UnSubdivide
		|| Parameters.Mode == EPCGDynMeshSimplifyMode::PlanarAngle)
	{
		return false;
	}

	const bool bCompact = !bSuppressAutoCompact && Parameters.WantsAutoCompact();
	if (Parameters.Mode == EPCGDynMeshSimplifyMode::PolygroupTopology || Parameters.Mode == EPCGDynMeshSimplifyMode::ClusterEdgeLength)
	{
		if (SelectedTriangles && SelectedTriangles->Num() < Mesh->GetTriangleCount())
		{
			return PCGUtilsDynMeshSimplifyPrivate::RebuildSelection(Mesh, Parameters, *SelectedTriangles, bCompact);
		}
		PCGUtilsDynMeshSimplifyPrivate::RunRebuild(Mesh, Parameters, bCompact);
		return true;
	}

	Mesh->EditMesh([&](UE::Geometry::FDynamicMesh3& EditMesh)
	{
		PCGUtilsDynMeshSimplifyPrivate::Run(EditMesh, Parameters, SelectedTriangles);
		if (bCompact) { EditMesh.CompactInPlace(); }
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, false);
	return true;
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
	case EPCGDynMeshSimplifyMode::Ratio: return LOCTEXT("Ratio", "Ratio");
	case EPCGDynMeshSimplifyMode::UnSubdivide: return LOCTEXT("UnSubdivide", "Un-Subdivide");
	case EPCGDynMeshSimplifyMode::PlanarAngle: return LOCTEXT("PlanarAngle", "Planar (Angle Limit)");
	default: return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
