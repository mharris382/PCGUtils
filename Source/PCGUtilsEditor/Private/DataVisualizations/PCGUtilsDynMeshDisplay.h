// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Selections/GeometrySelection.h"
#include "UObject/StrongObjectPtr.h"

class UMaterialInterface;
class UPCGData;
class UPCGDynamicMeshData;
class UPCGDynamicMeshSelectionData;
class UPCGParamData;
class UPCGUtilsDynMeshBuilderFactoryData;
class UPCGUtilsDynMeshSelectionFactoryData;

/**
 * What the editor shows when DynMesh Selection data, a DynMesh Selector or a DynMesh Builder is inspected (A) or
 * debugged (D). Pure data work, no editor UI: the visualisation (PCGUtilsDynMeshDataVisualizations) turns it into a
 * table, a preview-scene component or a debug component, and the tests check it directly.
 *
 * Nothing here changes the data it is given: a Builder is built into a private mesh that only the display uses.
 */
namespace PCGUtilsDynMeshDisplay
{
	/** The seed a Builder is built on for display: at the DynMesh-local origin, unrotated, local bounds +/-50 (a 1 m cube). */
	FBox GetPreviewSeedBounds();

	/** The result of building a Builder once for display. */
	struct FBuilderPreview
	{
		bool bBuilt = false;
		TStrongObjectPtr<UPCGDynamicMeshData> MeshData;
		/** The Builder's active selection after building (Realize Selection, Output Selection Data), if any. */
		TStrongObjectPtr<const UPCGDynamicMeshSelectionData> SelectionData;
		/** Why it failed: our own line first, then every warning or error the build logged. Empty when built. */
		TArray<FString> Messages;
	};

	/**
	 * Builds Builder once on the preview seed (GetPreviewSeedBounds), as Realize Builders would for that one seed with
	 * Convert Seeds To Local Space off, and keeps the active selection Realize Builders drops. Never crashes on a broken
	 * Builder: a failure comes back as bBuilt false with the reason in Messages.
	 */
	FBuilderPreview BuildBuilderPreview(const UPCGUtilsDynMeshBuilderFactoryData* Builder);

	/** One row of the Elements table: a selected element. */
	struct FElementRow
	{
		int32 MeshIndex = 0;
		int32 ElementID = INDEX_NONE;
		FVector Position = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
	};

	/** Everything shown for one data. */
	struct FDisplay
	{
		/** What the data is, in the words of the graph: "DynMesh Selection", "DynMesh Selector (Bound)", ... */
		FString Kind;
		/** One line for the viewport toolbar: what is shown, or why nothing is. */
		FString StatusLine;
		/** The Summary table: one row, these columns, in this order. */
		TArray<TPair<FString, FString>> Summary;
		/** The Elements table: one row per selected element (edges once, not once per side). */
		TArray<FElementRow> Elements;

		/** The mesh to draw, with selected triangles tinted and selected edges and vertices drawn as small markers. */
		bool bHasMesh = false;
		UE::Geometry::FDynamicMesh3 DisplayMesh;

		/** How many source triangles were drawn, and how many of them, edges and vertices were highlighted. */
		int32 ShownTriangles = 0;
		int32 HighlightedTriangles = 0;
		int32 HighlightedEdges = 0;
		int32 HighlightedVertices = 0;

		void AddSummary(const FString& Column, const FString& Value) { Summary.Emplace(Column, Value); }
	};

	/** Dispatches on the data's class. Unknown data gives a display with no mesh and a status line saying so. */
	FDisplay BuildDisplay(const UPCGData* Data);

	/** The selection colours, so tests can count highlighted triangles in DisplayMesh's colour overlay. */
	FLinearColor GetBaseColor();
	FLinearColor GetSelectedFaceColor();
	FLinearColor GetSelectedEdgeVertexColor();

	/**
	 * The tables as one attribute set: the Summary row in its @Data domain, the Elements rows in its element domain.
	 * Columns are FString (summary) and int32 / FVector (elements).
	 */
	UPCGParamData* MakeTable(const FDisplay& Display);

	/** The display mesh as DynMesh data with the vertex-colour material, for the engine's DynMesh debug display. */
	UPCGDynamicMeshData* MakeDisplayData(const FDisplay& Display);

	/** The material that shows the display mesh's vertex colours. */
	UMaterialInterface* GetDisplayMaterial();

	/** "By Normal", "Box", "Extrude": a factory class or a Builder chain as the graph would name it. */
	FString DescribeClass(const UClass* Class);
	FString DescribeBuilderChain(const UPCGUtilsDynMeshBuilderFactoryData* Builder);
}
