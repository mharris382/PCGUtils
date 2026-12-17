// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DataVisualizations/PCGUtilsDataDisplay.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UPCGData;
class UPCGGeometryCollectionData;
class UPCGParamData;

/**
 * What the editor shows when PCGUtilsFracture data is inspected (A) or debugged (D): a GC, a GC Selector or a
 * Fracture operation. Pure data work, no editor UI: FPCGUtilsGeometryCollectionDataVisualization draws it, and the
 * tests check it directly.
 *
 * The geometry is exactly what `GC | To DynMesh` emits with its defaults (Combined, collection space, hidden faces
 * skipped, welded): leaf pieces at rest in the collection's own space, built through the same shared presentation
 * call (PCGUtilsGeometryCollectionMeshPresentation::PresentCollectionPieces) and the data's piece-mesh cache. Only
 * the colour overlay is the display's own: one stable colour per piece, or orange/grey when showing a selection.
 *
 * Nothing here changes the data it is given; the piece-mesh cache it fills is the same derived cache every
 * consumer of that collection state shares.
 */
namespace PCGUtilsGeometryCollectionDisplay
{
	/** Pieces converted for the preview at most; the Summary and status say when more were left out. */
	constexpr int32 MaxPreviewPieces = 4096;
	/** The preview stops adding pieces once it holds this many triangles. */
	constexpr int32 MaxPreviewTriangles = 1000000;
	/** Rows in the Bones table at most. */
	constexpr int32 MaxBoneRows = 2000;

	/** One row of the Bones table. */
	struct FBoneRow
	{
		int32 Bone = INDEX_NONE;
		int32 Parent = INDEX_NONE;
		int32 Level = INDEX_NONE;
		/** "Piece", "Cluster", "Root Cluster", "Embedded" or "Empty". */
		FString Type;
		int32 Vertices = 0;
		int32 Triangles = 0;
		/** Bone-local geometry bounds size; zero for a bone with no geometry. */
		FVector BoundsSize = FVector::ZeroVector;
		bool bSelected = false;
	};

	struct FDisplay : PCGUtilsDataDisplay::FDisplayBase
	{
		TArray<FBoneRow> Bones;
		/** The collection the rows describe: MakeTable adds one column per Bones-domain attribute from it. */
		TWeakObjectPtr<const UPCGGeometryCollectionData> Source;

		/** Pieces drawn, pieces in the collection, triangles drawn. */
		int32 ShownPieces = 0;
		int32 TotalPieces = 0;
		int32 ShownTriangles = 0;
		/** When showing a selection: bones selected, and the pieces drawn orange because of them. */
		int32 SelectedBones = 0;
		int32 HighlightedPieces = 0;
		int32 HighlightedTriangles = 0;
	};

	/** Dispatches on the data's class: GC, GC Selector, Fracture operation. Anything else gets a "nothing to show" status. */
	PCGKITCHENEDITOR_API FDisplay BuildDisplay(const UPCGData* Data);

	/**
	 * The collection with the given bones selected: the pieces under each selected bone orange, the rest grey, and
	 * one Bones row per selected bone. Nothing in the graph produces a collection-bound GC selection today (GC
	 * Selectors are pure rules, resolved inside the consuming node), so this is reached by tests and kept ready for
	 * one; BuildDisplay never calls it.
	 */
	PCGKITCHENEDITOR_API FDisplay BuildSelectionDisplay(const UPCGGeometryCollectionData* Data, TConstArrayView<int32> SelectedBones);

	/** Stable per bone index, distinct for neighbouring indices, never the selection orange. */
	PCGKITCHENEDITOR_API FLinearColor GetPieceColor(int32 BoneIndex);

	/** The Summary row in @Data; one Bones row per element. */
	PCGKITCHENEDITOR_API UPCGParamData* MakeTable(const FDisplay& Display);

	/** "Select Bones", "Planar", "Fracture Result": a GC factory class as the graph would name it. */
	PCGKITCHENEDITOR_API FString DescribeClass(const UClass* Class);
}
