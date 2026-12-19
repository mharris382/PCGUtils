// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshHull.h"

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshEditor.h"
#include "DynamicSubmesh3.h"
#include "FrameTypes.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "MinVolumeBox3.h"
#include "Operations/MeshConvexHull.h"
#include "Operations/MeshProjectionHull.h"
#include "OrientedBoxTypes.h"
#include "PCGContext.h"
#include "PCGUtilsSettingsBase.h"
#include "Selections/GeometrySelection.h"
#include "ShapeApproximation/MeshSimpleShapeApproximation.h"
#include "ShapeApproximation/SimpleShapeSet3.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshHull"

namespace PCGDynMeshHullPrivate
{
	static FText HullModeTitle(EPCGUtilsDynMeshHullMode Mode)
	{
		switch (Mode)
		{
		case EPCGUtilsDynMeshHullMode::SweptHull: return LOCTEXT("TitleSwept", "DynMesh | Swept Hull");
		case EPCGUtilsDynMeshHullMode::ConvexDecomposition: return LOCTEXT("TitleDecomposition", "DynMesh | Convex Decomposition");
		case EPCGUtilsDynMeshHullMode::OrientedBox: return LOCTEXT("TitleOrientedBox", "DynMesh | Oriented Box");
		default: return LOCTEXT("TitleConvex", "DynMesh | Convex Hull");
		}
	}

	/** Why a hull could not be made, for the one error Execute logs. */
	enum class EHullFailure : uint8
	{
		None,
		NoVertices,
		NoTriangles,
		ComputeFailed,
	};

	/** Gives the hull a normal overlay with one normal per triangle corner, as Geometry Script's Convex Hull has. */
	static void HullSetPerTriangleNormals(UE::Geometry::FDynamicMesh3& Hull)
	{
		if (!Hull.HasAttributes())
		{
			Hull.EnableAttributes();
		}
		UE::Geometry::FMeshNormals::InitializeOverlayToPerTriangleNormals(Hull.Attributes()->PrimaryNormals());
	}

	/** ComputeMeshConvexHull, on Source. SelectedVertices null means the whole mesh. */
	static EHullFailure ComputeConvexHull(const UE::Geometry::FDynamicMesh3& Source, const TArray<int32>* SelectedVertices,
		const FGeometryScriptConvexHullOptions& Options, UE::Geometry::FDynamicMesh3& OutHull)
	{
		using namespace UE::Geometry;
		FMeshConvexHull Hull(&Source);
		if (SelectedVertices)
		{
			Hull.VertexSet = *SelectedVertices;
		}
		else if (Options.bPrefilterVertices)
		{
			FMeshConvexHull::GridSample(Source, FMath::Max(32, Options.PrefilterGridResolution), Hull.VertexSet);
		}
		Hull.bPostSimplify = Options.SimplifyToFaceCount > 0;
		Hull.SimplifyOptions.MaxTargetFaceCount = Options.SimplifyToFaceCount;
		Hull.SimplifyOptions.GeometricToleranceAfterTarget = Options.GeometricToleranceAfterTarget;
		if (!Hull.Compute(nullptr) || Hull.ConvexHull.TriangleCount() == 0)
		{
			return EHullFailure::ComputeFailed;
		}
		OutHull = MoveTemp(Hull.ConvexHull);
		HullSetPerTriangleNormals(OutHull);
		return EHullFailure::None;
	}

	/** ComputeMeshSweptHull, on Source (the whole mesh, or the selected triangles as their own mesh). */
	static EHullFailure ComputeSweptHull(const UE::Geometry::FDynamicMesh3& Source, const FTransform& ProjectionFrame,
		const FGeometryScriptSweptHullOptions& Options, UE::Geometry::FDynamicMesh3& OutHull)
	{
		using namespace UE::Geometry;
		FMeshProjectionHull Hull(&Source);
		Hull.ProjectionFrame = FFrame3d(ProjectionFrame);
		Hull.MinThickness = FMathd::Max(static_cast<double>(Options.MinThickness), 0.0);
		Hull.bSimplifyPolygon = Options.bSimplify;
		Hull.MinEdgeLength = Options.MinEdgeLength;
		Hull.DeviationTolerance = Options.SimplifyTolerance;
		if (!Hull.Compute() || Hull.ConvexHull3D.TriangleCount() == 0)
		{
			return EHullFailure::ComputeFailed;
		}
		OutHull = MoveTemp(Hull.ConvexHull3D);
		// Geometry Script leaves the swept hull without normals; a mesh that goes on through a graph needs them.
		HullSetPerTriangleNormals(OutHull);
		return EHullFailure::None;
	}

	/** ComputeMeshConvexDecomposition, on Source (the whole mesh, or the selected triangles as their own mesh). */
	static EHullFailure ComputeConvexDecomposition(const UE::Geometry::FDynamicMesh3& Source,
		const FGeometryScriptConvexDecompositionOptions& Options, UE::Geometry::FDynamicMesh3& OutHulls)
	{
		using namespace UE::Geometry;
		TArray<const FDynamicMesh3*> InputMeshes;
		InputMeshes.Add(&Source);
		FMeshSimpleShapeApproximation Approximator;
		// Off, or a mesh that is a box, sphere or capsule comes back as that shape and gives no convex hull at all.
		Approximator.bDetectBoxes = Approximator.bDetectSpheres = Approximator.bDetectCapsules = Approximator.bDetectConvexes = false;
		Approximator.InitializeSourceMeshes(InputMeshes);

		Approximator.bSimplifyHulls = Options.SimplifyToFaceCount > 4;
		Approximator.HullTargetFaceCount = Options.SimplifyToFaceCount;
		Approximator.ConvexDecompositionMaxPieces = Options.NumHulls;
		Approximator.ConvexDecompositionSearchFactor = static_cast<float>(Options.SearchFactor);
		Approximator.ConvexDecompositionErrorTolerance = Options.ErrorTolerance;
		Approximator.ConvexDecompositionMinPartThickness = Options.MinPartThickness;

		FSimpleShapeSet3d Shapes;
		Approximator.Generate_ConvexHullDecompositions(Shapes);

		OutHulls.Clear();
		OutHulls.EnableAttributes();
		FDynamicMeshEditor Editor(&OutHulls);
		for (const FConvexShape3d& Convex : Shapes.Convexes)
		{
			FMeshIndexMappings Mappings;
			Editor.AppendMesh(&Convex.Mesh, Mappings);
		}
		if (OutHulls.TriangleCount() == 0)
		{
			return EHullFailure::ComputeFailed;
		}
		HullSetPerTriangleNormals(OutHulls);
		return EHullFailure::None;
	}

	/**
	 * ComputeMeshOrientedBox, on Vertices of Source, as a box mesh. bOutFellBack: the fit failed and the box is the
	 * axis-aligned bounds of those vertices (Geometry Script falls back the same way, with a warning).
	 */
	static EHullFailure ComputeOrientedBox(const UE::Geometry::FDynamicMesh3& Source, const TArray<int32>& Vertices,
		const FGeometryScriptFitOrientedBoxOptions& Options, UE::Geometry::FDynamicMesh3& OutBox, bool& bOutFellBack)
	{
		using namespace UE::Geometry;
		bOutFellBack = false;
		if (Vertices.IsEmpty())
		{
			return EHullFailure::NoVertices;
		}

		FOrientedBox3d ResultBox;
		const bool bPrecise = Options.FitMethod == FGeometryScriptFitOrientedBoxMethod::Precise;
		FMinVolumeBox3d MinBox;
		const bool bSolved = MinBox.Solve(Vertices.Num(),
			[&Source, &Vertices](int32 Index) { return Source.GetVertex(Vertices[Index]); }, bPrecise, nullptr);
		if (bSolved && MinBox.IsSolutionAvailable())
		{
			MinBox.GetResult(ResultBox);
			const double MinHalfDimension = FMath::Max(0.0, Options.MinBoxDimension) * 0.5;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				ResultBox.Extents[Axis] = FMath::Max(MinHalfDimension, ResultBox.Extents[Axis]);
			}
			ResultBox = ResultBox.ReparameterizedCloserToWorldFrame();
		}
		else
		{
			FAxisAlignedBox3d Bounds = FAxisAlignedBox3d::Empty();
			for (const int32 VertexID : Vertices)
			{
				Bounds.Contain(Source.GetVertex(VertexID));
			}
			ResultBox = FOrientedBox3d(Bounds);
			bOutFellBack = true;
		}

		FGridBoxMeshGenerator Generator;
		Generator.Box = ResultBox;
		// Two vertices along each edge: the 8 corners and 12 triangles, with per-face normals and UVs.
		Generator.EdgeVertices = FIndex3i(2, 2, 2);
		OutBox = FDynamicMesh3(&Generator.Generate());
		return OutBox.TriangleCount() > 0 ? EHullFailure::None : EHullFailure::ComputeFailed;
	}
}

#if WITH_EDITOR
FText UPCGDynMeshHullSettings::GetDefaultNodeTitle() const
{
	return PCGDynMeshHullPrivate::HullModeTitle(Mode);
}

FText UPCGDynMeshHullSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Replaces each mesh with a hull of itself, using Geometry Script's containment functions: Convex Hull, Swept Hull "
		"(the 2D convex outline on a plane, swept along the plane's normal), Convex Decomposition (several hulls that "
		"approximate the mesh) or Oriented Box (the fitted bounding box as a box mesh). Append To Input adds the hull to "
		"the input instead. With a DynMesh Selection or Selector, Convex Hull and Oriented Box hold the selected vertices, "
		"and Swept Hull and Convex Decomposition run on the selected triangles alone; a selection that selects nothing "
		"leaves the mesh as it is. Positions and Projection Frame are in the mesh's own coordinate space.");
}

EPCGChangeType UPCGDynMeshHullSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshHullSettings, Mode))
	{
		// Changes the node title.
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshHullSettings::GetPreconfiguredInfo() const
{
	using namespace PCGDynMeshHullPrivate;
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{static_cast<int32>(EPCGUtilsDynMeshHullMode::ConvexHull), HullModeTitle(EPCGUtilsDynMeshHullMode::ConvexHull),
			LOCTEXT("ConvexTip", "Replaces a mesh with its convex hull, or the convex hull of the selected vertices."),
			LOCTEXT("ConvexHints", "DynMesh mesh selection selector hull convex containment collision proxy blockout Compute Mesh Convex Hull")},
		{static_cast<int32>(EPCGUtilsDynMeshHullMode::SweptHull), HullModeTitle(EPCGUtilsDynMeshHullMode::SweptHull),
			LOCTEXT("SweptTip", "Replaces a mesh with its swept hull: the 2D convex outline on a plane, swept along the plane's normal."),
			LOCTEXT("SweptHints", "DynMesh mesh selection selector hull swept projection plane extrude outline containment collision proxy Compute Mesh Swept Hull")},
		{static_cast<int32>(EPCGUtilsDynMeshHullMode::ConvexDecomposition), HullModeTitle(EPCGUtilsDynMeshHullMode::ConvexDecomposition),
			LOCTEXT("DecompositionTip", "Replaces a mesh with several convex hulls that together approximate it."),
			LOCTEXT("DecompositionHints", "DynMesh mesh selection selector hull hulls convex decomposition approximate containment collision proxy Compute Mesh Convex Decomposition")},
		{static_cast<int32>(EPCGUtilsDynMeshHullMode::OrientedBox), HullModeTitle(EPCGUtilsDynMeshHullMode::OrientedBox),
			LOCTEXT("OrientedBoxTip", "Replaces a mesh with its fitted oriented bounding box, or the box of the selected vertices."),
			LOCTEXT("OrientedBoxHints", "DynMesh mesh selection selector hull oriented box bounding bounds fit OBB containment collision proxy blockout Compute Mesh Oriented Box")},
	});
}
#endif

void UPCGDynMeshHullSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	const int32 Index = PreconfiguredInfo.PreconfiguredIndex;
	if (Index >= static_cast<int32>(EPCGUtilsDynMeshHullMode::ConvexHull) && Index <= static_cast<int32>(EPCGUtilsDynMeshHullMode::OrientedBox))
	{
		Mode = static_cast<EPCGUtilsDynMeshHullMode>(Index);
	}
}

bool UPCGDynMeshHullSettings::GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const
{
	const bool bReadsVertices = Mode == EPCGUtilsDynMeshHullMode::ConvexHull || Mode == EPCGUtilsDynMeshHullMode::OrientedBox;
	OutElementType = bReadsVertices ? UE::Geometry::EGeometryElementType::Vertex : UE::Geometry::EGeometryElementType::Face;
	return true;
}

TSharedPtr<const FPCGUtilsDynMeshProcessOperation> UPCGDynMeshHullSettings::CreateProcessOperation(FPCGContext* InContext) const
{
	TSharedPtr<FPCGUtilsDynMeshHullOperation> Operation = MakeShared<FPCGUtilsDynMeshHullOperation>();
	Operation->Mode = Mode;
	Operation->ConvexHullOptions = ConvexHullOptions;
	Operation->ProjectionFrame = ProjectionFrame;
	Operation->SweptHullOptions = SweptHullOptions;
	Operation->ConvexDecompositionOptions = ConvexDecompositionOptions;
	Operation->OrientedBoxOptions = OrientedBoxOptions;
	Operation->bAppendToInput = bAppendToInput;
	return Operation;
}

FPCGElementPtr UPCGDynMeshHullSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshHullElement>();
}

bool FPCGUtilsDynMeshHullOperation::Execute(
	const FPCGUtilsDynMeshProcessInvocation& Invocation,
	FPCGUtilsDynMeshProcessOutcome& OutOutcome) const
{
	using namespace UE::Geometry;
	using namespace PCGDynMeshHullPrivate;

	UDynamicMesh* TargetMesh = Invocation.MeshData ? Invocation.MeshData->GetMutableDynamicMesh() : nullptr;
	if (!TargetMesh)
	{
		return false;
	}

	if (Mode == EPCGUtilsDynMeshHullMode::ConvexDecomposition && ConvexDecompositionOptions.NumHulls < 1)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NumHullsTooSmall",
			"Convex Decomposition: input {0}: Num Hulls ({1}) must be 1 or more."),
			Invocation.InputIndex, ConvexDecompositionOptions.NumHulls), Invocation.Context);
		return false;
	}

	const bool bHasSelection = Invocation.SelectionData != nullptr;
	const bool bReadsVertices = Mode == EPCGUtilsDynMeshHullMode::ConvexHull || Mode == EPCGUtilsDynMeshHullMode::OrientedBox;
	FGeometryScriptMeshSelection Selection;
	if (bHasSelection)
	{
		Selection.SetSelection(Invocation.SelectionData->GetSelection());
	}

	EHullFailure Failure = EHullFailure::None;
	bool bEmptySelection = false;
	bool bBoxFellBack = false;
	int32 UsedElementCount = 0;

	TargetMesh->EditMesh([&](FDynamicMesh3& EditMesh)
	{
		// The elements the hull is made from: vertices for Convex Hull and Oriented Box, triangles for the other two.
		TArray<int32> Elements;
		if (bHasSelection)
		{
			if (bReadsVertices)
			{
				Selection.ProcessByVertexID(EditMesh, [&Elements](int32 VertexID) { Elements.Add(VertexID); });
			}
			else
			{
				Selection.ProcessByTriangleID(EditMesh, [&Elements](int32 TriangleID) { Elements.Add(TriangleID); });
			}
			if (Elements.IsEmpty())
			{
				// An empty selection means no work, never the whole mesh.
				bEmptySelection = true;
				return;
			}
		}
		UsedElementCount = bHasSelection ? Elements.Num() : (bReadsVertices ? EditMesh.VertexCount() : EditMesh.TriangleCount());

		FDynamicMesh3 HullMesh;
		switch (Mode)
		{
		case EPCGUtilsDynMeshHullMode::ConvexHull:
			if (UsedElementCount == 0)
			{
				Failure = EHullFailure::NoVertices;
			}
			else
			{
				Failure = ComputeConvexHull(EditMesh, bHasSelection ? &Elements : nullptr, ConvexHullOptions, HullMesh);
			}
			break;

		case EPCGUtilsDynMeshHullMode::OrientedBox:
			if (!bHasSelection)
			{
				Elements.Reserve(EditMesh.VertexCount());
				for (const int32 VertexID : EditMesh.VertexIndicesItr())
				{
					Elements.Add(VertexID);
				}
			}
			Failure = ComputeOrientedBox(EditMesh, Elements, OrientedBoxOptions, HullMesh, bBoxFellBack);
			break;

		case EPCGUtilsDynMeshHullMode::SweptHull:
		case EPCGUtilsDynMeshHullMode::ConvexDecomposition:
		{
			if (UsedElementCount == 0)
			{
				Failure = EHullFailure::NoTriangles;
				break;
			}
			// Geometry only: a hull is new surface, so nothing of the source's overlays is read.
			FDynamicSubmesh3 Region;
			const FDynamicMesh3* Source = &EditMesh;
			if (bHasSelection)
			{
				Region = FDynamicSubmesh3(&EditMesh, Elements, static_cast<int>(EMeshComponents::None), false);
				Source = &Region.GetSubmesh();
			}
			Failure = Mode == EPCGUtilsDynMeshHullMode::SweptHull
				? ComputeSweptHull(*Source, ProjectionFrame, SweptHullOptions, HullMesh)
				: ComputeConvexDecomposition(*Source, ConvexDecompositionOptions, HullMesh);
			break;
		}
		}

		if (Failure != EHullFailure::None)
		{
			return;
		}

		if (bAppendToInput)
		{
			FDynamicMeshEditor Editor(&EditMesh);
			FMeshIndexMappings Mappings;
			Editor.AppendMesh(&HullMesh, Mappings);
		}
		else
		{
			EditMesh = MoveTemp(HullMesh);
		}
	}, EDynamicMeshChangeType::GeneralEdit, EDynamicMeshAttributeChangeFlags::Unknown, /*bDeferChangeNotifications=*/true);

	const FText ModeName = StaticEnum<EPCGUtilsDynMeshHullMode>()->GetDisplayNameTextByValue(static_cast<int64>(Mode));
	switch (Failure)
	{
	case EHullFailure::NoVertices:
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoVertices",
			"{0}: input {1}: the mesh has no vertices, so there is nothing to make a hull from. That input was skipped."),
			ModeName, Invocation.InputIndex), Invocation.Context);
		return false;
	case EHullFailure::NoTriangles:
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoTriangles",
			"{0}: input {1}: the mesh has no triangles, so there is nothing to make a hull from. That input was skipped."),
			ModeName, Invocation.InputIndex), Invocation.Context);
		return false;
	case EHullFailure::ComputeFailed:
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ComputeFailed",
			"{0}: input {1}: the engine could not make a hull from the {2} {3} it was given (a hull needs points that are "
			"not all on one line or in one plane). That input was skipped."),
			ModeName, Invocation.InputIndex, UsedElementCount,
			bReadsVertices ? LOCTEXT("VerticesWord", "vertices") : LOCTEXT("TrianglesWord", "triangles")), Invocation.Context);
		return false;
	default:
		break;
	}

	if (bEmptySelection)
	{
		// Nothing changed: the selection that came in is still valid.
		OutOutcome.SelectionOutcome = EPCGUtilsDynMeshProcessSelectionOutcome::Preserve;
		return true;
	}

	if (bBoxFellBack)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("BoxFellBack",
			"Oriented Box: input {0}: the oriented box could not be fitted to {1} vertices; the axis-aligned bounds of those "
			"vertices were used instead."), Invocation.InputIndex, UsedElementCount), Invocation.Context);
	}

	// Append keeps the input's triangle and vertex IDs, so a selection that came in still names the same elements.
	OutOutcome.SelectionOutcome = bAppendToInput
		? EPCGUtilsDynMeshProcessSelectionOutcome::Preserve
		: EPCGUtilsDynMeshProcessSelectionOutcome::Clear;
	return true;
}

#undef LOCTEXT_NAMESPACE
