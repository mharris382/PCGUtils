// Copyright Max Harris

#include "Elements/Topology/PCGDynMeshVoxelWrap.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "DynamicMesh/MeshNormals.h"
#include "DynamicMeshEditor.h"
#include "DynamicSubmesh3.h"
#include "HAL/IConsoleManager.h"
#include "Implicit/Solidify.h"
#include "Operations/ExtrudeMesh.h"
#include "Selections/GeometrySelection.h"
#include "Spatial/FastWinding.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshVoxelWrap"

namespace
{
	using namespace UE::Geometry;

	/** Geometry Script's own grid limit; above it the CVar must be on (see MeshVoxelFunctions.cpp). */
	constexpr int32 MaxClampedGridDimension = 256;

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

	class FVoxelWrapOperation final : public FPCGUtilsDynMeshTopologyOperation
	{
	public:
		FGeometryScriptSolidifyOptions Options;

		/** Set only on the per-invocation copy made in Execute; the shared operation never writes anything. */
		FVoxelWrapStats* Stats = nullptr;

		virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
			FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override
		{
			FVoxelWrapStats LocalStats;
			FVoxelWrapOperation Resolved(*this);
			Resolved.Stats = &LocalStats;
			const bool bSuccess = Resolved.FPCGUtilsDynMeshTopologyOperation::Execute(Invocation, OutOutcome);

			if (LocalStats.bGridClamped)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("GridClamped",
					"Voxel Wrap: input {0}: the grid would be {1} cells along its longest axis; clamped to {2}. Turn on "
					"the console variable geometry.GeometryScript.AllowUnclampedGridDimensions to allow more."),
					Invocation.InputIndex, LocalStats.RequestedDimension, MaxClampedGridDimension), Invocation.Context);
			}
			if (LocalStats.bEmptyCustomBounds)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("EmptyCustomBounds",
					"Voxel Wrap: input {0}: Custom Bounds is valid but has zero size on at least one axis; the mesh was "
					"left unchanged."), Invocation.InputIndex), Invocation.Context);
			}
			if (LocalStats.bEmptyResult)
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
				if (!Solidify(Region.GetSubmesh(), Options, Solid, UseStats)) { return true; }
			}
			else if (!Solidify(Mesh, Options, Solid, UseStats))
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
		"mesh-local. Supports DynMesh, Selection and Builder inputs.");
}
#endif

TSharedPtr<FPCGUtilsDynMeshTopologyOperation> UPCGDynMeshVoxelWrapSettings::CreateTopologyOperation(FPCGContext*) const
{
	auto Operation = MakeShared<FVoxelWrapOperation>();
	Operation->Options = Options;
	return Operation;
}

#undef LOCTEXT_NAMESPACE
