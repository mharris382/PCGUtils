// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshVoxelWrap.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshEditor.h"
#include "DynamicSubmesh3.h"
#include "HAL/IConsoleManager.h"
#include "Implicit/Morphology.h"
#include "Implicit/Solidify.h"
#include "Operations/ExtrudeMesh.h"
#include "PCGContext.h"
#include "PCGUtilsSettingsBase.h"
#include "Selections/GeometrySelection.h"
#include "Spatial/FastWinding.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshVoxelWrap"

namespace
{
	using namespace UE::Geometry;

	/** Geometry Script's own grid limit; above it the CVar must be on (see MeshVoxelFunctions.cpp). */
	constexpr int32 MaxClampedGridDimension = 256;

	/** GetPreconfiguredInfo index of the DynMesh | Voxel Morphology palette entry. */
	constexpr int32 VoxelWrapMorphologyPreset = 1;

	/** Per-invocation report, written by Apply and logged by Execute. Lives on the stack of one Execute call. */
	struct FVoxelWrapStats
	{
		bool bGridClamped = false;
		int32 RequestedDimension = 0;
		bool bEmptyCustomBounds = false;
		bool bEmptyResult = false;
	};

	bool AllowUnclampedGrid()
	{
		// Read through the console manager rather than GetValueOnGameThread: operations run on worker threads.
		static IConsoleVariable* Variable =
			IConsoleManager::Get().FindConsoleVariable(TEXT("geometry.GeometryScript.AllowUnclampedGridDimensions"));
		return Variable && Variable->GetBool();
	}

	/**
	 * The body of UGeometryScriptLibrary_MeshVoxelFunctions::ApplyMeshSolidify, run on a plain FDynamicMesh3 so the
	 * operation needs no UDynamicMesh (which would be a UObject allocation on a worker thread). Same engine solver
	 * (TImplicitSolidify), same option meanings, same 256-cell clamps. Returns false when the wrap produced nothing.
	 */
	bool Solidify(const FDynamicMesh3& Source, const FGeometryScriptSolidifyOptions& Options, FDynamicMesh3& OutSolid,
		FVoxelWrapStats& Stats)
	{
		const bool bUseCustomBounds = static_cast<bool>(Options.CustomBounds.IsValid);
		const FAxisAlignedBox3d UseBounds = bUseCustomBounds ? FAxisAlignedBox3d(Options.CustomBounds) : Source.GetBounds(true);
		if (bUseCustomBounds && UseBounds.Diagonal().GetMin() <= 0)
		{
			Stats.bEmptyCustomBounds = true;
			return false;
		}

		const FDynamicMesh3* UseSource = &Source;
		FDynamicMesh3 Thickened;
		if (Options.bThickenShells)
		{
			// At least two cells thick, or the surface the shell stands for is lost between samples.
			const double CellSize = Options.GridParameters.SizeMethod == EGeometryScriptGridSizingMethod::GridResolution
				? UseBounds.MaxDim() / FMath::Max(1, Options.GridParameters.GridResolution)
				: Options.GridParameters.GridCellSize;
			Thickened.Copy(Source, false, false, false, false);
			FMeshNormals::QuickComputeVertexNormals(Thickened);
			FExtrudeMesh Extrude(&Thickened);
			Extrude.bSkipClosedComponents = true;
			Extrude.DefaultExtrudeDistance = -FMathd::Max(CellSize * 2.0, Options.ShellThickness);
			Extrude.IsPositiveOffset = false;
			Extrude.Apply();
			UseSource = &Thickened;
		}

		FDynamicMeshAABBTree3 Spatial(UseSource);
		TFastWindingTree<FDynamicMesh3> FastWinding(&Spatial);
		TImplicitSolidify<FDynamicMesh3> Solver(UseSource, &Spatial, &FastWinding);
		Solver.bUseCustomBounds = bUseCustomBounds;
		Solver.CustomBounds = UseBounds;

		const bool bUnclamped = AllowUnclampedGrid();
		if (Options.GridParameters.SizeMethod == EGeometryScriptGridSizingMethod::GridResolution)
		{
			int32 Resolution = FMath::Max(4, Options.GridParameters.GridResolution);
			if (Resolution > MaxClampedGridDimension && !bUnclamped)
			{
				Stats.bGridClamped = true;
				Stats.RequestedDimension = Resolution;
				Resolution = MaxClampedGridDimension;
			}
			Solver.SetCellSizeAndExtendBounds(UseBounds, Options.ExtendBounds, Resolution);
		}
		else
		{
			double CellSize = FMath::Max(0.001, static_cast<double>(Options.GridParameters.GridCellSize));
			const int32 Estimate = static_cast<int32>(UseBounds.MaxDim() / CellSize);
			if (Estimate > MaxClampedGridDimension && !bUnclamped)
			{
				Stats.bGridClamped = true;
				Stats.RequestedDimension = Estimate;
				CellSize = UseBounds.MaxDim() / MaxClampedGridDimension;
			}
			Solver.MeshCellSize = CellSize;
		}
		Solver.WindingThreshold = Options.WindingThreshold;
		Solver.SurfaceSearchSteps = Options.SurfaceSearchSteps;
		Solver.bSolidAtBoundaries = Options.bSolidAtBoundaries;
		Solver.ExtendBounds = bUseCustomBounds ? 0.0 : Options.ExtendBounds;

		OutSolid.Copy(&Solver.Generate());
		if (OutSolid.TriangleCount() == 0)
		{
			Stats.bEmptyResult = true;
			return false;
		}
		OutSolid.EnableAttributes();
		FMeshNormals::InitializeOverlayToPerVertexNormals(OutSolid.Attributes()->PrimaryNormals(), false);
		return true;
	}

	/**
	 * The body of UGeometryScriptLibrary_MeshVoxelFunctions::ApplyMeshMorphology on a plain FDynamicMesh3, for the same
	 * reasons as Solidify above (2026-12-18). Same engine solver (TImplicitMorphology), option meanings and clamps.
	 * Distance is validated by Execute before this runs. Returns false when the operation produced nothing.
	 */
	bool VoxelWrapMorphology(const FDynamicMesh3& Source, const FGeometryScriptMorphologyOptions& Options, FDynamicMesh3& OutSolid,
		FVoxelWrapStats& Stats)
	{
		FDynamicMeshAABBTree3 Spatial(&Source);
		TImplicitMorphology<FDynamicMesh3> Morphology;
		Morphology.Source = &Source;
		Morphology.SourceSpatial = &Spatial;

		const bool bUseCustomBounds = static_cast<bool>(Options.CustomBounds.IsValid);
		const FAxisAlignedBox3d UseBounds = bUseCustomBounds ? FAxisAlignedBox3d(Options.CustomBounds) : Spatial.GetBoundingBox();
		if (bUseCustomBounds && UseBounds.Diagonal().GetMin() <= 0)
		{
			Stats.bEmptyCustomBounds = true;
			return false;
		}

		Morphology.MorphologyOp = static_cast<TImplicitMorphology<FDynamicMesh3>::EMorphologyOp>(Options.Operation);
		Morphology.bUseCustomBounds = bUseCustomBounds;
		Morphology.CustomBounds = UseBounds;
		Morphology.Distance = Options.Distance;
		if (Morphology.Distance == 0)
		{
			// As Geometry Script: the solver rejects 0, and 0 should just rebuild the surface from its distance field.
			Morphology.MorphologyOp = TImplicitMorphology<FDynamicMesh3>::EMorphologyOp::Dilate;
			Morphology.Distance = 0.00001;
		}

		const bool bUnclamped = AllowUnclampedGrid();
		auto ClampedResolution = [&Stats, bUnclamped](int32 Requested)
		{
			int32 Resolution = FMath::Max(4, Requested);
			if (Resolution > MaxClampedGridDimension && !bUnclamped)
			{
				Stats.bGridClamped = true;
				Stats.RequestedDimension = FMath::Max(Stats.RequestedDimension, Resolution);
				Resolution = MaxClampedGridDimension;
			}
			return Resolution;
		};
		auto ClampedCellSize = [&Stats, &UseBounds, bUnclamped](double Requested)
		{
			double CellSize = FMath::Max(0.001, Requested);
			const int32 Estimate = static_cast<int32>(UseBounds.MaxDim() / CellSize);
			if (Estimate > MaxClampedGridDimension && !bUnclamped)
			{
				Stats.bGridClamped = true;
				Stats.RequestedDimension = FMath::Max(Stats.RequestedDimension, Estimate);
				CellSize = UseBounds.MaxDim() / MaxClampedGridDimension;
			}
			return CellSize;
		};

		const FGeometryScript3DGridParameters& SDFGrid = Options.SDFGridParameters;
		if (SDFGrid.SizeMethod == EGeometryScriptGridSizingMethod::GridResolution)
		{
			Morphology.SetGridCellSize(UseBounds, Options.Distance, ClampedResolution(SDFGrid.GridResolution));
		}
		else
		{
			Morphology.GridCellSize = ClampedCellSize(SDFGrid.GridCellSize);
		}
		const FGeometryScript3DGridParameters& MeshGrid = Options.bUseSeparateMeshGrid ? Options.MeshGridParameters : SDFGrid;
		if (MeshGrid.SizeMethod == EGeometryScriptGridSizingMethod::GridResolution)
		{
			Morphology.SetMeshCellSize(UseBounds, Options.Distance, ClampedResolution(MeshGrid.GridResolution));
		}
		else
		{
			Morphology.MeshCellSize = ClampedCellSize(MeshGrid.GridCellSize);
		}

		OutSolid.Copy(&Morphology.Generate());
		if (OutSolid.TriangleCount() == 0)
		{
			Stats.bEmptyResult = true;
			return false;
		}
		OutSolid.EnableAttributes();
		FMeshNormals::InitializeOverlayToPerVertexNormals(OutSolid.Attributes()->PrimaryNormals(), false);
		return true;
	}

	class FVoxelWrapOperation final : public FPCGUtilsDynMeshTopologyOperation
	{
	public:
		FGeometryScriptSolidifyOptions Options;
		EPCGDynMeshVoxelWrapMode Mode = EPCGDynMeshVoxelWrapMode::Solidify;
		FGeometryScriptMorphologyOptions MorphologyOptions;

		bool IsMorphology() const { return Mode == EPCGDynMeshVoxelWrapMode::Morphology; }

		/** The closed replacement surface of Source for the current mode. */
		bool BuildSolid(const FDynamicMesh3& Source, FDynamicMesh3& OutSolid, FVoxelWrapStats& UseStats) const
		{
			return IsMorphology()
				? VoxelWrapMorphology(Source, MorphologyOptions, OutSolid, UseStats)
				: Solidify(Source, Options, OutSolid, UseStats);
		}

		/** Set only on the per-invocation copy made in Execute; the shared operation never writes anything. */
		FVoxelWrapStats* Stats = nullptr;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			if (IsMorphology() && !(MorphologyOptions.Distance >= 0.0f && FMath::IsFinite(MorphologyOptions.Distance)))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MorphologyNegativeDistance",
					"Voxel Morphology: input {0}: Morphology Options > Distance is {1}; it must be 0 or more (use the "
					"Contract operation to shrink). The input was not changed or emitted."),
					Invocation.InputIndex, FText::AsNumber(MorphologyOptions.Distance)), Invocation.Context);
				return false;
			}
			const FText NodeName = IsMorphology() ? LOCTEXT("MorphologyName", "Voxel Morphology") : LOCTEXT("WrapName", "Voxel Wrap");

			FVoxelWrapStats LocalStats;
			FVoxelWrapOperation Resolved(*this);
			Resolved.Stats = &LocalStats;
			const bool bSuccess = Resolved.FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);

			if (LocalStats.bGridClamped)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("GridClamped",
					"{3}: input {0}: the grid would be {1} cells along its longest axis; clamped to {2}. Turn on "
					"the console variable geometry.GeometryScript.AllowUnclampedGridDimensions to allow more."),
					Invocation.InputIndex, LocalStats.RequestedDimension, MaxClampedGridDimension, NodeName), Invocation.Context);
			}
			if (LocalStats.bEmptyCustomBounds)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("EmptyCustomBounds",
					"{1}: input {0}: Custom Bounds is valid but has zero size on at least one axis; the mesh was "
					"left unchanged."), Invocation.InputIndex, NodeName), Invocation.Context);
			}
			if (LocalStats.bEmptyResult && IsMorphology())
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("MorphologyEmptyResult",
					"Voxel Morphology: input {0}: the operation produced no triangles (Distance {1} removed the whole shape, "
					"or nothing lies inside the bounds); the mesh was left unchanged."),
					Invocation.InputIndex, FText::AsNumber(MorphologyOptions.Distance)), Invocation.Context);
			}
			else if (LocalStats.bEmptyResult)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("EmptyResult",
					"Voxel Wrap: input {0}: the wrap produced no triangles (no space above Winding Threshold {1} inside "
					"the bounds; an open surface usually needs Thicken Shells); the mesh was left unchanged."),
					Invocation.InputIndex, FText::AsNumber(Options.WindingThreshold)), Invocation.Context);
			}
			return bSuccess;
		}

	protected:
		virtual bool Apply(FDynamicMesh3& Mesh, const FGeometrySelection* Selection, TArray<int32>& OutResultTriangles) const override
		{
			FVoxelWrapStats Fallback;
			FVoxelWrapStats& UseStats = Stats ? *Stats : Fallback;

			TArray<int32> Wrapped;
			if (Selection)
			{
				for (const uint64 EncodedID : Selection->Selection)
				{
					const int32 TriangleID = static_cast<int32>(FGeoSelectionID(EncodedID).GeometryID);
					if (Mesh.IsTriangle(TriangleID)) { Wrapped.AddUnique(TriangleID); }
				}
				if (Wrapped.IsEmpty()) { return true; }
			}
			else
			{
				for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Wrapped.Add(TriangleID); }
			}

			FDynamicMesh3 Solid;
			if (Selection)
			{
				// Geometry only: the wrap is new surface, so nothing of the selected faces' overlays survives anyway.
				FDynamicSubmesh3 Region(&Mesh, Wrapped, static_cast<int>(EMeshComponents::None), false);
				if (!BuildSolid(Region.GetSubmesh(), Solid, UseStats)) { return true; }
			}
			else if (!BuildSolid(Mesh, Solid, UseStats))
			{
				return true;
			}

			// Replace rather than Copy, so the mesh keeps its attribute layout (UV layer count, material IDs, PolyGroup and
			// weight layers) for the nodes downstream; the wrap's faces read the layers' defaults.
			if (!Selection && !Mesh.HasAttributes())
			{
				// Geometry Script's output always has a normal overlay; AppendMesh only carries it into a mesh that has one.
				Mesh.EnableAttributes();
			}
			FDynamicMeshEditor Editor(&Mesh);
			Editor.RemoveTriangles(Wrapped, /*bRemoveIsolatedVerts=*/true);
			FMeshIndexMappings Mappings;
			Editor.AppendMesh(&Solid, Mappings);

			if (!Selection)
			{
				// Nothing of the old mesh is left to keep IDs for; compact so the result is as dense as Geometry Script's.
				Mesh.CompactInPlace();
				for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { OutResultTriangles.Add(TriangleID); }
				return true;
			}

			OutResultTriangles.Reserve(Solid.TriangleCount());
			for (const int32 SolidTriangleID : Solid.TriangleIndicesItr())
			{
				const int32 NewID = Mappings.GetNewTriangle(SolidTriangleID);
				if (Mesh.IsTriangle(NewID)) { OutResultTriangles.Add(NewID); }
			}
			return true;
		}
	};
}

UPCGDynMeshVoxelWrapSettings::UPCGDynMeshVoxelWrapSettings()
{
	bRequireSelection = false;
}

#if WITH_EDITOR
FText UPCGDynMeshVoxelWrapSettings::GetDefaultNodeTitle() const { return LOCTEXT("Title", "DynMesh | Voxel Wrap"); }

FText UPCGDynMeshVoxelWrapSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip", "Replaces the mesh with a closed, watertight voxel approximation: Geometry Script's Apply Mesh "
		"Solidify (Voxel Wrap), as Modeling Mode's Voxel Wrap tool. Overlaps, small holes and self-intersections melt into "
		"one solid. With a Selection or Selector only the selected faces are wrapped, replaced by the closed wrap of "
		"themselves; the rest of the mesh is kept as it was. The wrap faces are the result selection. Custom Bounds is "
		"mesh-local. Supports DynMesh, Selection and Builder inputs.\n\nMode Voxel Offset (Morphology) runs Geometry "
		"Script's Apply Mesh Morphology instead: Dilate, Contract, Close or Open the shape by Distance.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshVoxelWrapSettings::GetPreconfiguredInfo() const
{
	// The default entry (DynMesh | Voxel Wrap) is still exposed; this adds the Morphology mode as its own entry.
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{ VoxelWrapMorphologyPreset, LOCTEXT("MorphologyPreset", "DynMesh | Voxel Morphology"),
			LOCTEXT("MorphologyPresetTooltip", "Dilates, contracts, closes or opens a mesh by a distance through a voxel distance "
				"field: Geometry Script's Apply Mesh Morphology (Voxel Offset)."),
			LOCTEXT("MorphologyPresetHints", "DynMesh Apply Mesh Morphology Voxel Offset Vox dilate contract erode close open "
				"grow shrink thicken sdf") },
	});
}
#endif

void UPCGDynMeshVoxelWrapSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	if (PreconfiguredInfo.PreconfiguredIndex == VoxelWrapMorphologyPreset)
	{
		Mode = EPCGDynMeshVoxelWrapMode::Morphology;
	}
}

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGDynMeshVoxelWrapSettings::CreateTopologyOperation(FPCGContext*) const
{
	auto Operation = MakeShared<FVoxelWrapOperation>();
	Operation->Options = Options;
	Operation->Mode = Mode;
	Operation->MorphologyOptions = MorphologyOptions;
	return Operation;
}

#undef LOCTEXT_NAMESPACE
