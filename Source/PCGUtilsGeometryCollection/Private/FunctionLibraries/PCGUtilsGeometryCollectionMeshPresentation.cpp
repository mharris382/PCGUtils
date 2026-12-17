// Copyright Max Harris

#include "FunctionLibraries/PCGUtilsGeometryCollectionMeshPresentation.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionSurface.h"
#include "Async/ParallelFor.h"

namespace PCGUtilsGeometryCollectionMeshPresentation
{
	using namespace UE::Geometry;

	void PresentPiece(
		const FPCGUtilsGeometryCollectionPieceMeshView& InView,
		const FTransform& InBoneToTargetSpace,
		const FPresentationOptions& InOptions,
		FDynamicMesh3& OutMesh)
	{
		if (!InView.IsValid())
		{
			OutMesh.Clear();
			return;
		}

		OutMesh = *InView.Mesh;

		if (InOptions.bSkipHiddenFaces)
		{
			// Collected first: removing while iterating the triangle range would invalidate it.
			TArray<int32> HiddenTriangles;
			for (const int32 TriangleID : OutMesh.TriangleIndicesItr())
			{
				if (!PCGUtilsGeometryCollectionSurface::IsVisibleTriangle(OutMesh, TriangleID))
				{
					HiddenTriangles.Add(TriangleID);
				}
			}
			for (const int32 TriangleID : HiddenTriangles)
			{
				OutMesh.RemoveTriangle(TriangleID, /*bRemoveIsolatedVertices=*/false);
			}
		}

		if (!InBoneToTargetSpace.Equals(FTransform::Identity))
		{
			// Bone transforms are identity throughout the module's current round trip, so this is usually
			// skipped outright - which is the point of caching in bone-local space.
			MeshTransforms::ApplyTransform(OutMesh, FTransformSRT3d(InBoneToTargetSpace), /*bReverseOrientationIfNeeded=*/true);
		}

		if (!InOptions.bPreserveIsolatedVertices)
		{
			FDynamicMeshEditor Editor(&OutMesh);
			Editor.RemoveIsolatedVertices();
		}

		if (InOptions.bWeldVertices)
		{
			FMergeCoincidentMeshEdges Welder(&OutMesh);
			Welder.MergeVertexTolerance = FMathd::Epsilon;
			Welder.bWeldAttrsOnMergedEdges = true;
			Welder.Apply();
		}

		// Removing triangles or welding leaves gaps in the index space; compacting closes them so the result
		// behaves like any other freshly-built mesh downstream.
		OutMesh.CompactInPlace();
	}

	void CombinePieces(
		TArrayView<const FDynamicMesh3* const> InMeshes,
		TArrayView<const FCombinedPieceRange> InPieceIdentities,
		FDynamicMesh3& OutMesh,
		TArray<FCombinedPieceRange>& OutRanges)
	{
		OutRanges.Reset();
		OutRanges.Reserve(InMeshes.Num());
		OutMesh.Clear();

		bool bFirst = true;
		for (int32 Index = 0; Index < InMeshes.Num(); ++Index)
		{
			const FDynamicMesh3* Mesh = InMeshes[Index];
			if (!Mesh || Mesh->TriangleCount() == 0)
			{
				continue;
			}

			FCombinedPieceRange Range = InPieceIdentities.IsValidIndex(Index)
				? InPieceIdentities[Index] : FCombinedPieceRange();

			if (bFirst)
			{
				OutMesh = *Mesh;
				Range.TriangleStart = 0;
				Range.TriangleEnd = OutMesh.MaxTriangleID();
				bFirst = false;
			}
			else
			{
				// AppendWithOffsets only carries attributes the destination already has, so the layouts have
				// to be matched first or the PolyGroup layers silently do not survive the append.
				OutMesh.EnableMatchingAttributes(*Mesh, /*bClearExisting=*/false, /*bDiscardExtraAttributes=*/false);

				FDynamicMesh3::FAppendInfo AppendInfo;
				OutMesh.AppendWithOffsets(*Mesh, &AppendInfo);
				Range.TriangleStart = AppendInfo.TriangleOffset;
				Range.TriangleEnd = AppendInfo.TriangleOffset + AppendInfo.NumTriangle;
			}

			OutRanges.Add(Range);
		}
	}

	int32 PresentCollectionPieces(
		const UPCGGeometryCollectionData& InCollectionData,
		TConstArrayView<int32> InPieces,
		const FPresentationOptions& InOptions,
		bool bPieceLocal,
		TArray<FDynamicMesh3>& OutMeshes,
		TArray<FCombinedPieceRange>& OutIdentities)
	{
		OutMeshes.Reset();
		OutIdentities.Reset();
		if (!InCollectionData.HasCollection())
		{
			return 0;
		}
		const FGeometryCollection& Collection = InCollectionData.GetCollection();

		// Bone transforms are parent-relative, so collection space needs the global matrices. They are identity
		// throughout this module's own round trip, which is why presenting is usually free.
		TArray<FTransform> GlobalTransforms;
		PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Collection, GlobalTransforms);

		// Pieces are independent: each slot reads the immutable collection and writes only its own mesh. The piece
		// cache is thread-safe (GetOrBuild builds outside its lock; a lost race discards an identical copy), so the
		// result does not depend on scheduling. Slots are compacted afterwards in input order.
		TArray<FDynamicMesh3> Slots;
		Slots.SetNum(InPieces.Num());
		TArray<int32> SlotGeometry;
		SlotGeometry.Init(INDEX_NONE, InPieces.Num());
		ParallelFor(InPieces.Num(), [&](int32 Slot)
		{
			const int32 BoneIndex = InPieces[Slot];
			if (!Collection.TransformToGeometryIndex.IsValidIndex(BoneIndex))
			{
				return;
			}
			const int32 GeometryIndex = Collection.TransformToGeometryIndex[BoneIndex];

			// The shared, lazily-built canonical view: every consumer of this collection state converts each piece
			// at most once between them.
			const TSharedPtr<const FPCGUtilsGeometryCollectionPieceMeshView> View =
				InCollectionData.GetPieceMeshCache().GetOrBuild(Collection, GeometryIndex);
			if (!View.IsValid())
			{
				return;
			}

			const FTransform BoneToTarget = bPieceLocal
				? FTransform::Identity
				: (GlobalTransforms.IsValidIndex(BoneIndex) ? GlobalTransforms[BoneIndex] : FTransform::Identity);
			PresentPiece(*View, BoneToTarget, InOptions, Slots[Slot]);
			SlotGeometry[Slot] = GeometryIndex;
		}, EParallelForFlags::Unbalanced);

		OutMeshes.Reserve(InPieces.Num());
		OutIdentities.Reserve(InPieces.Num());
		for (int32 Slot = 0; Slot < InPieces.Num(); ++Slot)
		{
			if (SlotGeometry[Slot] == INDEX_NONE)
			{
				continue;
			}
			OutMeshes.Emplace(MoveTemp(Slots[Slot]));
			FCombinedPieceRange& Identity = OutIdentities.Emplace_GetRef();
			Identity.TransformIndex = InPieces[Slot];
			Identity.GeometryIndex = SlotGeometry[Slot];
		}
		return OutIdentities.Num();
	}

	bool WriteBonePolygroupLayer(
		FDynamicMesh3& InOutMesh, FName InLayerName, TArrayView<const FCombinedPieceRange> InRanges)
	{
		if (InLayerName.IsNone())
		{
			return false;
		}

		if (!InOutMesh.HasAttributes())
		{
			InOutMesh.EnableAttributes();
		}
		FDynamicMeshAttributeSet* Attributes = InOutMesh.Attributes();

		FDynamicMeshPolygroupAttribute* Layer = nullptr;
		for (int32 Index = 0; Index < Attributes->NumPolygroupLayers(); ++Index)
		{
			if (Attributes->GetPolygroupLayer(Index)->GetName() == InLayerName)
			{
				Layer = Attributes->GetPolygroupLayer(Index);
				break;
			}
		}

		if (!Layer)
		{
			const int32 NewIndex = Attributes->NumPolygroupLayers();
			Attributes->SetNumPolygroupLayers(NewIndex + 1);
			Layer = Attributes->GetPolygroupLayer(NewIndex);
			if (!Layer)
			{
				return false;
			}
			Layer->SetName(InLayerName);
		}

		for (const FCombinedPieceRange& Range : InRanges)
		{
			for (int32 TriangleID = Range.TriangleStart; TriangleID < Range.TriangleEnd; ++TriangleID)
			{
				if (InOutMesh.IsTriangle(TriangleID))
				{
					Layer->SetValue(TriangleID, Range.TransformIndex);
				}
			}
		}

		return true;
	}

	void RemovePolygroupLayer(UE::Geometry::FDynamicMesh3& InOutMesh, FName InLayerName)
	{
		if (!InOutMesh.HasAttributes())
		{
			return;
		}

		UE::Geometry::FDynamicMeshAttributeSet* Attributes = InOutMesh.Attributes();
		for (int32 Index = Attributes->NumPolygroupLayers() - 1; Index >= 0; --Index)
		{
			if (Attributes->GetPolygroupLayer(Index)->GetName() == InLayerName)
			{
				// SetNumPolygroupLayers only truncates, so a layer that is not last is swapped to the end
				// first. Order carries no meaning - every consumer resolves layers by name.
				const int32 LastIndex = Attributes->NumPolygroupLayers() - 1;
				if (Index != LastIndex)
				{
					UE::Geometry::FDynamicMeshPolygroupAttribute* Layer = Attributes->GetPolygroupLayer(Index);
					const UE::Geometry::FDynamicMeshPolygroupAttribute* LastLayer = Attributes->GetPolygroupLayer(LastIndex);
					const FName LastName = LastLayer->GetName();
					for (const int32 TriangleID : InOutMesh.TriangleIndicesItr())
					{
						Layer->SetValue(TriangleID, LastLayer->GetValue(TriangleID));
					}
					Layer->SetName(LastName);
				}
				Attributes->SetNumPolygroupLayers(LastIndex);
				return;
			}
		}
	}
}
