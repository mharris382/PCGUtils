// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshSubdivide.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshEditor.h"
#include "DynamicSubmesh3.h"
#include "GroupTopology.h"
#include "Operations/PNTriangles.h"
#include "Operations/SelectiveTessellate.h"
#include "Operations/UniformTessellate.h"
#include "Selections/GeometrySelection.h"
#include "Selections/GeometrySelectionUtil.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#if WITH_EDITOR
// Catmull-Clark and Loop: OpenSubdiv through Modeling's editor-only FSubdividePoly (ModelingComponentsEditorOnly).
#include "Operations/SubdividePoly.h"
#endif

#define LOCTEXT_NAMESPACE "PCGDynMeshSubdivide"

namespace PCGDynMeshSubdivideInternal
{
	using namespace UE::Geometry;

	FText MethodName(EPCGUtilsDynMeshSubdivideMethod Method)
	{
		return StaticEnum<EPCGUtilsDynMeshSubdivideMethod>()->GetDisplayNameTextByValue(static_cast<int64>(Method));
	}

	/** Names of the extended layers, by index, so they can be put back on a mesh that lost them. */
	struct FSubdivideLayerNames
	{
		TArray<FName> Polygroups;
		TArray<FName> Weights;

		void Capture(const FDynamicMesh3& Mesh)
		{
			if (!Mesh.HasAttributes()) { return; }
			for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				Polygroups.Add(Mesh.Attributes()->GetPolygroupLayer(Index)->GetName());
			}
			for (int32 Index = 0; Index < Mesh.Attributes()->NumWeightLayers(); ++Index)
			{
				Weights.Add(Mesh.Attributes()->GetWeightLayer(Index)->GetName());
			}
		}

		void Restore(FDynamicMesh3& Mesh) const
		{
			if (!Mesh.HasAttributes()) { return; }
			for (int32 Index = 0; Index < FMath::Min(Polygroups.Num(), Mesh.Attributes()->NumPolygroupLayers()); ++Index)
			{
				Mesh.Attributes()->GetPolygroupLayer(Index)->SetName(Polygroups[Index]);
			}
			for (int32 Index = 0; Index < FMath::Min(Weights.Num(), Mesh.Attributes()->NumWeightLayers()); ++Index)
			{
				Mesh.Attributes()->GetWeightLayer(Index)->SetName(Weights[Index]);
			}
		}
	};

	int32 FindSubdividePolygroupLayer(const FDynamicMesh3& Mesh, FName Name)
	{
		if (!Mesh.HasAttributes()) { return INDEX_NONE; }
		for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName() == Name) { return Index; }
		}
		return INDEX_NONE;
	}

	FString ListSubdividePolygroupLayers(const FDynamicMesh3& Mesh)
	{
		TArray<FString> Names;
		if (Mesh.HasAttributes())
		{
			for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
			{
				Names.Add(Mesh.Attributes()->GetPolygroupLayer(Index)->GetName().ToString());
			}
		}
		return Names.IsEmpty() ? FString(TEXT("none")) : FString::Join(Names, TEXT(", "));
	}

	/** Selected edges whose other face is not selected: where a non-Selective method would leave a crack. */
	int32 CountSubdivideCrossingEdges(const FDynamicMesh3& Mesh, const TArray<int32>& Triangles)
	{
		TSet<int32> Selected(Triangles);
		int32 Crossing = 0;
		for (const int32 TriangleID : Triangles)
		{
			const FIndex3i Edges = Mesh.GetTriEdges(TriangleID);
			for (int32 Side = 0; Side < 3; ++Side)
			{
				const FIndex2i EdgeT = Mesh.GetEdgeT(Edges[Side]);
				const int32 Other = EdgeT.A == TriangleID ? EdgeT.B : EdgeT.A;
				Crossing += (Other != FDynamicMesh3::InvalidID && !Selected.Contains(Other)) ? 1 : 0;
			}
		}
		return Crossing;
	}

#if WITH_EDITOR
	TUniquePtr<FGroupTopology> MakeSubdivideTopology(const FDynamicMesh3& Mesh, const PCGUtilsDynMeshSubdivide::FOptions& Options)
	{
		constexpr bool bAutoBuild = false;
		const int32 LayerIndex = Options.PolyGroupLayer.IsNone() ? INDEX_NONE : FindSubdividePolygroupLayer(Mesh, Options.PolyGroupLayer);
		TUniquePtr<FGroupTopology> Topology = LayerIndex == INDEX_NONE
			? MakeUnique<FGroupTopology>(&Mesh, bAutoBuild)
			: MakeUnique<FGroupTopology>(&Mesh, Mesh.Attributes()->GetPolygroupLayer(LayerIndex), bAutoBuild);
		// As Geometry Script's Apply PolyGroup Catmull Clark SubD: a boundary vertex is a corner, so an open group is never two-sided.
		Topology->ShouldAddExtraCornerAtVert = [&Mesh](const FGroupTopology&, int32 VertexID, const FIndex2i&)
		{
			return Mesh.IsBoundaryVertex(VertexID);
		};
		Topology->RebuildTopology();
		return Topology;
	}

	FText DescribeSubdivideTopologyFailure(FSubdividePoly::ETopologyCheckResult Result)
	{
		switch (Result)
		{
		case FSubdividePoly::ETopologyCheckResult::NoGroups:
			return LOCTEXT("TopologyNoGroups", "the PolyGroup layer has no groups");
		case FSubdividePoly::ETopologyCheckResult::InsufficientGroups:
			return LOCTEXT("TopologyInsufficientGroups", "the whole part is one PolyGroup, so the cage has no polygons to subdivide (give it one group per polygon, for example with PolyGroups from angle)");
		case FSubdividePoly::ETopologyCheckResult::UnboundedPolygroup:
			return LOCTEXT("TopologyUnbounded", "a PolyGroup has no boundary (a closed part made of one group)");
		case FSubdividePoly::ETopologyCheckResult::MultiBoundaryPolygroup:
			return LOCTEXT("TopologyMultiBoundary", "a PolyGroup has more than one boundary loop (a ring or a face with a hole), so it is not one polygon");
		case FSubdividePoly::ETopologyCheckResult::DegeneratePolygroup:
			return LOCTEXT("TopologyDegenerate", "a PolyGroup has fewer than three corners, so it is not a polygon");
		default:
			return LOCTEXT("TopologyUnknown", "the PolyGroup cage is not valid for subdivision");
		}
	}

	bool RunSubdividePoly(const FDynamicMesh3& In, const PCGUtilsDynMeshSubdivide::FOptions& Options, FDynamicMesh3& Out, FText& OutError)
	{
		const bool bCatmullClark = Options.Method == EPCGUtilsDynMeshSubdivideMethod::CatmullClark;
		FGroupTopology LoopTopology;
		TUniquePtr<FGroupTopology> CageTopology = bCatmullClark ? MakeSubdivideTopology(In, Options) : nullptr;
		FSubdividePoly SubD(bCatmullClark ? *CageTopology : LoopTopology, In, Options.Level);
		if (bCatmullClark)
		{
			const FSubdividePoly::ETopologyCheckResult Check = SubD.ValidateTopology();
			if (Check != FSubdividePoly::ETopologyCheckResult::Ok)
			{
				OutError = DescribeSubdivideTopologyFailure(Check);
				return false;
			}
		}
		SubD.SubdivisionScheme = !bCatmullClark ? ESubdivisionScheme::Loop
			: (Options.bSmooth ? ESubdivisionScheme::CatmullClark : ESubdivisionScheme::Bilinear);
		SubD.BoundaryScheme = Options.Boundary == EPCGUtilsDynMeshSubdivideBoundary::SmoothCorners
			? ESubdivisionBoundaryScheme::SmoothCorners : ESubdivisionBoundaryScheme::SharpCorners;
		SubD.NormalComputationMethod = Options.Normals == EPCGUtilsDynMeshSubdivideNormals::Generated
			? ESubdivisionOutputNormals::Generated : ESubdivisionOutputNormals::Interpolated;
		SubD.UVComputationMethod = ESubdivisionOutputUVs::Interpolated;
		SubD.bNewPolyGroups = Options.bNewPolyGroups;
		if (!SubD.ComputeTopologySubdivision())
		{
			OutError = LOCTEXT("SubDTopologyFailed", "OpenSubdiv could not build the subdivision topology (a non-manifold cage, or a polygon it cannot refine)");
			return false;
		}
		if (!SubD.ComputeSubdividedMesh(Out))
		{
			OutError = LOCTEXT("SubDMeshFailed", "OpenSubdiv could not build the subdivided mesh");
			return false;
		}
		return true;
	}
#endif

	/** Subdivides a whole standalone mesh into Out (Uniform, PN, Catmull-Clark, Loop). */
	bool SubdivideWholeMesh(const FDynamicMesh3& In, const PCGUtilsDynMeshSubdivide::FOptions& Options, FDynamicMesh3& Out, FText& OutError)
	{
		switch (Options.Method)
		{
		case EPCGUtilsDynMeshSubdivideMethod::Uniform:
		{
			FUniformTessellate Tessellator(&In, &Out);
			Tessellator.TessellationNum = Options.Level;
			if (Tessellator.Validate() != EOperationValidationResult::Ok || !Tessellator.Compute())
			{
				OutError = LOCTEXT("UniformFailed", "Uniform tessellation failed");
				return false;
			}
			return true;
		}
		case EPCGUtilsDynMeshSubdivideMethod::PN:
		{
			Out = In;
			FPNTriangles Tessellator(&Out);
			Tessellator.TessellationLevel = Options.Level;
			Tessellator.bRecalculateNormals = Options.bRecomputeNormals;
			if (Tessellator.Validate() != EOperationValidationResult::Ok || !Tessellator.Compute())
			{
				OutError = LOCTEXT("PNFailed", "PN tessellation failed");
				return false;
			}
			return true;
		}
		case EPCGUtilsDynMeshSubdivideMethod::CatmullClark:
		case EPCGUtilsDynMeshSubdivideMethod::Loop:
#if WITH_EDITOR
			return RunSubdividePoly(In, Options, Out, OutError);
#else
			OutError = LOCTEXT("SubDNotInGame", "this method needs the editor");
			return false;
#endif
		default:
			OutError = LOCTEXT("WholeUnsupported", "unsupported method");
			return false;
		}
	}
}

namespace PCGUtilsDynMeshSubdivide
{
	using namespace UE::Geometry;
	using namespace PCGDynMeshSubdivideInternal;

	int32 CountSelectiveFallbackEdges(const FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles, const FOptions& Options)
	{
		const bool bPartial = SelectedTriangles && SelectedTriangles->Num() < Mesh.TriangleCount();
		if (!bPartial || Options.Method == EPCGUtilsDynMeshSubdivideMethod::Selective) { return 0; }
		return CountSubdivideCrossingEdges(Mesh, *SelectedTriangles);
	}

	FText DescribeSelectiveFallback(const FOptions& Options, int32 CrossingEdges)
	{
		return FText::Format(LOCTEXT("SelectionCrossesFallback",
			"Method {0} splits every edge of the faces it subdivides, and {1} edges of the selection are shared with unselected "
			"faces, where that split would leave a crack. The selected faces were subdivided with Selective instead (concentric "
			"rings, neighbouring faces fanned so the surface stays closed){2}. To use {0}, select whole parts (no selected face "
			"sharing an edge with an unselected one); to silence this, set Method to Selective."),
			MethodName(Options.Method), FText::AsNumber(CrossingEdges),
			Options.Method == EPCGUtilsDynMeshSubdivideMethod::Uniform ? FText::GetEmpty()
				: LOCTEXT("FallbackNoSmoothing", ", so they are split but not smoothed"));
	}

	bool Validate(const FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles, const FOptions& Options, FText& OutError)
	{
		const bool bPartial = SelectedTriangles && SelectedTriangles->Num() < Mesh.TriangleCount();
		// A selection that cuts through a surface is run with Selective (see Apply): nothing below applies to it.
		if (CountSelectiveFallbackEdges(Mesh, SelectedTriangles, Options) > 0) { return true; }
		if (Options.Method == EPCGUtilsDynMeshSubdivideMethod::CatmullClark)
		{
			if (Options.PolyGroupLayer.IsNone())
			{
				if (!Mesh.HasTriangleGroups())
				{
					OutError = LOCTEXT("NoDefaultGroups",
						"Catmull-Clark subdivides the PolyGroup cage, and PolyGroup Layer is None (the default PolyGroups), but the mesh has no default PolyGroups. Add PolyGroups, or set PolyGroup Layer to a named layer.");
					return false;
				}
			}
			else if (FindSubdividePolygroupLayer(Mesh, Options.PolyGroupLayer) == INDEX_NONE)
			{
				OutError = FText::Format(LOCTEXT("MissingLayer",
					"PolyGroup Layer '{0}' is not on the mesh (its PolyGroup layers: {1})."),
					FText::FromName(Options.PolyGroupLayer), FText::FromString(ListSubdividePolygroupLayers(Mesh)));
				return false;
			}
#if WITH_EDITOR
			// The cage of what will actually be subdivided: the selected islands, or the whole mesh.
			FDynamicMesh3 Part;
			const FDynamicMesh3* Cage = &Mesh;
			if (bPartial)
			{
				FDynamicSubmesh3 Submesh(&Mesh, *SelectedTriangles);
				Part = MoveTemp(Submesh.GetSubmesh());
				Cage = &Part;
			}
			TUniquePtr<FGroupTopology> Topology = MakeSubdivideTopology(*Cage, Options);
			FGroupTopology& TopologyRef = *Topology;
			FSubdividePoly SubD(TopologyRef, *Cage, Options.Level);
			const FSubdividePoly::ETopologyCheckResult Check = SubD.ValidateTopology();
			if (Check != FSubdividePoly::ETopologyCheckResult::Ok)
			{
				OutError = FText::Format(LOCTEXT("BadCage", "Catmull-Clark cannot subdivide the PolyGroup cage{0}: {1}."),
					Options.PolyGroupLayer.IsNone() ? FText::GetEmpty() : FText::Format(LOCTEXT("BadCageLayer", " of layer '{0}'"), FText::FromName(Options.PolyGroupLayer)),
					DescribeSubdivideTopologyFailure(Check));
				return false;
			}
#endif
		}
		return true;
	}

	bool Apply(FDynamicMesh3& Mesh, const TArray<int32>* SelectedTriangles, const FOptions& InOptions,
		TArray<int32>& OutResultTriangles, FText& OutError)
	{
		// A partial selection that a non-Selective method would crack is subdivided with Selective (the caller warns).
		FOptions Options = InOptions;
		if (CountSelectiveFallbackEdges(Mesh, SelectedTriangles, Options) > 0)
		{
			Options.Method = EPCGUtilsDynMeshSubdivideMethod::Selective;
		}
		OutResultTriangles.Reset();
		FSubdivideLayerNames Names;
		Names.Capture(Mesh);
		const bool bPartial = SelectedTriangles && SelectedTriangles->Num() < Mesh.TriangleCount();

		if (Options.Method == EPCGUtilsDynMeshSubdivideMethod::Selective)
		{
			FDynamicMesh3 Out;
			FSelectiveTessellate Tessellator(&Mesh, &Out);
			TUniquePtr<FTessellationPattern> Pattern = bPartial
				? FSelectiveTessellate::CreateConcentricRingsTessellationPattern(&Mesh, Options.Level, *SelectedTriangles)
				: FSelectiveTessellate::CreateConcentricRingsTessellationPattern(&Mesh, Options.Level);
			TMap<int32, TArray<int32>> NewTriangles;
			Tessellator.SetPattern(Pattern.Get());
			Tessellator.TessInfo.TriangleIDToNewTriangleIDs = &NewTriangles;
			if (Tessellator.Validate() != EOperationValidationResult::Ok || !Tessellator.Compute())
			{
				OutError = LOCTEXT("SelectiveFailed", "Selective tessellation failed");
				return false;
			}
			Mesh = MoveTemp(Out);
			Names.Restore(Mesh);
			if (bPartial)
			{
				for (const int32 TriangleID : *SelectedTriangles)
				{
					if (const TArray<int32>* Made = NewTriangles.Find(TriangleID)) { OutResultTriangles.Append(*Made); }
				}
			}
			else
			{
				for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { OutResultTriangles.Add(TriangleID); }
			}
			return true;
		}

		if (!bPartial)
		{
			FDynamicMesh3 Out;
			if (!SubdivideWholeMesh(Mesh, Options, Out, OutError)) { return false; }
			Mesh = MoveTemp(Out);
			Names.Restore(Mesh);
			for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { OutResultTriangles.Add(TriangleID); }
			return true;
		}

		// Selected islands (Validate proved no selected face shares an edge with an unselected one): subdivide a copy of
		// them, take them out, and append the result. Nothing is welded, because nothing is shared.
		FDynamicSubmesh3 Submesh(&Mesh, *SelectedTriangles);
		const FDynamicMesh3& Part = Submesh.GetSubmesh();
		FDynamicMesh3 Subdivided;
		if (!SubdivideWholeMesh(Part, Options, Subdivided, OutError)) { return false; }
		FSubdivideLayerNames PartNames;
		PartNames.Capture(Part);
		PartNames.Restore(Subdivided);
		// AppendMesh copies attributes by index (the submesh has the same layers as Mesh), and only those both meshes have.
		FDynamicMeshEditor Editor(&Mesh);
		if (!Editor.RemoveTriangles(*SelectedTriangles, /*bRemoveIsolatedVerts*/ true))
		{
			OutError = LOCTEXT("RemoveFailed", "the selected faces could not be removed to make room for the subdivided ones");
			return false;
		}
		FMeshIndexMappings Mappings;
		Editor.AppendMesh(&Subdivided, Mappings);
		for (const int32 TriangleID : Subdivided.TriangleIndicesItr())
		{
			const int32 NewID = Mappings.GetNewTriangle(TriangleID);
			if (Mesh.IsTriangle(NewID)) { OutResultTriangles.Add(NewID); }
		}
		return true;
	}
}

namespace PCGDynMeshSubdivideInternal
{
	/** Selected-region edges that fell back, summed over the islands of an input. */
	struct FSubdivideIslandReport final : public FPCGUtilsDynMeshIslandReport
	{
		int32 Crossing = 0;
		virtual void Merge(const FPCGUtilsDynMeshIslandReport& Other) override { Crossing += static_cast<const FSubdivideIslandReport&>(Other).Crossing; }
	};

	class FSubdivideOperation final : public FPCGUtilsDynMeshTopologyOperation
	{
	public:
		PCGUtilsDynMeshSubdivide::FOptions Options;

		/** Subdivision is local to connected faces, so islands can be subdivided apart. */
		virtual bool SupportsIslandExecute() const override { return TopologyOptionsAllowIslands(); }

		virtual void LogIslandReport(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& Report) const override
		{
			const int32 Crossing = static_cast<const FSubdivideIslandReport&>(Report).Crossing;
			if (Crossing > 0)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InputFallback", "DynMesh | Subdivide (input {0}): {1}"),
					FText::AsNumber(Invocation.InputIndex), PCGUtilsDynMeshSubdivide::DescribeSelectiveFallback(Options, Crossing)),
					Invocation.Context);
			}
		}

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation, FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			// Validated here, where the input index and context are known, so every refusal gets its own exact message.
			if (Invocation.MeshData && Invocation.MeshData->GetDynamicMesh())
			{
				const FDynamicMesh3& Mesh = *Invocation.MeshData->GetDynamicMesh()->GetMeshPtr();
				TArray<int32> Selected;
				const bool bHasSelection = GatherSelected(Mesh, Invocation.SelectionData ? &Invocation.SelectionData->GetSelection() : nullptr, Selected);
				FText Error;
				if (!(bHasSelection && Selected.IsEmpty()) && !PCGUtilsDynMeshSubdivide::Validate(Mesh, bHasSelection ? &Selected : nullptr, Options, Error))
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("InputError", "DynMesh | Subdivide (input {0}): {1}"),
						FText::AsNumber(Invocation.InputIndex), Error), Invocation.Context);
					return false;
				}
				const int32 Crossing = bHasSelection ? PCGUtilsDynMeshSubdivide::CountSelectiveFallbackEdges(Mesh, &Selected, Options) : 0;
				if (Crossing > 0)
				{
					// One message per input: an island run hands its count to the base, which adds them up.
					const TSharedRef<FSubdivideIslandReport> Report = MakeShared<FSubdivideIslandReport>();
					Report->Crossing = Crossing;
					if (Invocation.bIsIsland) { OutOutcome.IslandReport = Report; }
					else { LogIslandReport(Invocation, *Report); }
				}
			}
			TSharedPtr<FPCGUtilsDynMeshIslandReport> Report = OutOutcome.IslandReport;
			const bool bResult = FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);
			OutOutcome.IslandReport = Report;
			return bResult;
		}

	protected:
		virtual bool Apply(FDynamicMesh3& Mesh, const FGeometrySelection* Selection, TArray<int32>& OutResultTriangles) const override
		{
			TArray<int32> Selected;
			const bool bHasSelection = GatherSelected(Mesh, Selection, Selected);
			FText Error;
			if (!PCGUtilsDynMeshSubdivide::Apply(Mesh, bHasSelection ? &Selected : nullptr, Options, OutResultTriangles, Error))
			{
				UE_LOG(LogTemp, Warning, TEXT("DynMesh | Subdivide: %s"), *Error.ToString());
				return false;
			}
			return true;
		}

	private:
		static bool GatherSelected(const FDynamicMesh3& Mesh, const FGeometrySelection* Selection, TArray<int32>& OutTriangles)
		{
			if (!Selection) { return false; }
			TSet<int32> Unique;
			UE::Geometry::EnumerateSelectionTriangles(*Selection, Mesh, [&Mesh, &Unique](int32 TriangleID)
			{
				if (Mesh.IsTriangle(TriangleID)) { Unique.Add(TriangleID); }
			});
			OutTriangles = Unique.Array();
			OutTriangles.Sort();
			return true;
		}
	};
}

UPCGDynMeshSubdivideSettings::UPCGDynMeshSubdivideSettings()
{
	// A bare mesh is meaningful: it subdivides all of it.
	bRequireSelection = false;
	// The subdivided faces are the faces it was given, so Result adds nothing a Selector does not already say (2026-12-10).
	bOutputResultSelector = false;
}

#if WITH_EDITOR
FText UPCGDynMeshSubdivideSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "DynMesh | Subdivide");
}

FText UPCGDynMeshSubdivideSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Subdivides a DynMesh. Uniform splits every triangle flat into (Level + 1)^2; PN Triangles splits and curves them "
		"through the old vertices; Selective splits only the selected triangles (concentric rings) and fans their neighbours so nothing cracks; "
		"Catmull-Clark smooths the PolyGroup cage (one group per polygon); Loop smooths the triangles. Catmull-Clark and Loop "
		"use OpenSubdiv and run in the editor only. Uniform, PN, Catmull-Clark and Loop apply to a selection made of whole "
		"parts (no selected face sharing an edge with an unselected one); a selection that cuts through a surface is "
		"subdivided with Selective instead, with a warning, so it never cracks. UVs, normals, colours, material IDs and PolyGroup and weight layers are carried over. The subdivided faces "
		"are the result.");
}
#endif

FString UPCGDynMeshSubdivideSettings::GetAdditionalTitleInformation() const
{
	return FString::Printf(TEXT("%s %d"), *PCGDynMeshSubdivideInternal::MethodName(Method).ToString(), Level);
}

bool UPCGDynMeshSubdivideSettings::UsesOpenSubdiv() const
{
	return Method == EPCGUtilsDynMeshSubdivideMethod::CatmullClark || Method == EPCGUtilsDynMeshSubdivideMethod::Loop;
}

bool UPCGDynMeshSubdivideSettings::IsMethodAvailable(EPCGUtilsDynMeshSubdivideMethod InMethod)
{
#if WITH_EDITOR
	return true;
#else
	return InMethod != EPCGUtilsDynMeshSubdivideMethod::CatmullClark && InMethod != EPCGUtilsDynMeshSubdivideMethod::Loop;
#endif
}

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGDynMeshSubdivideSettings::CreateTopologyOperation(FPCGContext* Context) const
{
	using namespace PCGDynMeshSubdivideInternal;
	if (!IsMethodAvailable(Method))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("EditorOnlyMethod",
			"Method is {0}, which needs the editor: it uses OpenSubdiv through Modeling's editor-only module. In a cooked game use Uniform, PN Triangles or Selective."),
			MethodName(Method)), Context);
		return nullptr;
	}
	if (Level < 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LevelTooLow", "Level is {0}; it must be 1 or more."), FText::AsNumber(Level)), Context);
		return nullptr;
	}
	if (UsesOpenSubdiv() && Level > 6)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("LevelTooHigh",
			"Level is {0}; {1} allows at most 6 passes (each one makes four times the faces). Chain two Subdivide nodes for more."),
			FText::AsNumber(Level), MethodName(Method)), Context);
		return nullptr;
	}
	TSharedPtr<FSubdivideOperation> Operation = MakeShared<FSubdivideOperation>();
	Operation->Options.Method = Method;
	Operation->Options.Level = Level;
	Operation->Options.bRecomputeNormals = bRecomputeNormals;
	Operation->Options.PolyGroupLayer = PolyGroupLayer;
	Operation->Options.bSmooth = bSmooth;
	Operation->Options.Boundary = Boundary;
	Operation->Options.Normals = Normals;
	Operation->Options.bNewPolyGroups = bNewPolyGroups;
	return Operation;
}

#undef LOCTEXT_NAMESPACE
