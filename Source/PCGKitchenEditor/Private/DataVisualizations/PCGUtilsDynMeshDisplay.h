// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DataVisualizations/PCGUtilsDataDisplay.h"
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
	 * Builds Builder once for display, as the Builder Preview project setting says (UPCGUtilsDynMeshSettings):
	 * As Authored (default) is the Builder's finished mesh at its own size, exactly as Copy Builders in No Seeds mode,
	 * Actor Local, makes it; Fitted To Preview Seed places it on one unrotated seed at the origin with Builder Preview
	 * Seed Size as its bounds, exactly as Copy Builders does with Convert To Local Space off. Keeps the active selection Copy Builders
	 * drops. Never crashes on a broken Builder: a failure comes back as bBuilt false with the reason in Messages.
	 */
	PCGKITCHENEDITOR_API FBuilderPreview BuildBuilderPreview(const UPCGUtilsDynMeshBuilderFactoryData* Builder);

	/** One row of the Elements table: a selected element. */
	struct FElementRow
	{
		int32 MeshIndex = 0;
		int32 ElementID = INDEX_NONE;
		FVector Position = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
	};

	/** Everything shown for one data: the shared kind/status/Summary/mesh, plus selected-element rows. */
	struct FDisplay : PCGUtilsDataDisplay::FDisplayBase
	{
		/** The Elements table: one row per selected element (edges once, not once per side). */
		TArray<FElementRow> Elements;

		/** How many source triangles were drawn, and how many of them, edges and vertices were highlighted. */
		int32 ShownTriangles = 0;
		int32 HighlightedTriangles = 0;
		int32 HighlightedEdges = 0;
		int32 HighlightedVertices = 0;
		/** How many source triangles were drawn as wireframe (the unselected mesh of a bound Selector). */
		int32 WireframeTriangles = 0;
	};

	/** Dispatches on the data's class. Unknown data gives a display with no mesh and a status line saying so. */
	PCGKITCHENEDITOR_API FDisplay BuildDisplay(const UPCGData* Data);

	/** The selection colours, so tests can count highlighted triangles in DisplayMesh's colour overlay. */
	PCGKITCHENEDITOR_API FLinearColor GetBaseColor();
	PCGKITCHENEDITOR_API FLinearColor GetSelectedFaceColor();
	PCGKITCHENEDITOR_API FLinearColor GetSelectedEdgeVertexColor();

	/**
	 * The tables as one attribute set: the Summary row in its @Data domain, the Elements rows in its element domain.
	 * Columns are FString (summary) and int32 / FVector (elements).
	 */
	PCGKITCHENEDITOR_API UPCGParamData* MakeTable(const FDisplay& Display);

	/** The display mesh as DynMesh data (vertex-colour material, or a Builder's own materials), for the engine's DynMesh debug display. */
	PCGKITCHENEDITOR_API UPCGDynamicMeshData* MakeDisplayData(const FDisplay& Display);

	/** The material that shows the display mesh's vertex colours. */
	PCGKITCHENEDITOR_API UMaterialInterface* GetDisplayMaterial();

	/** "By Normal", "Box", "Extrude": a factory class or a Builder chain as the graph would name it. */
	PCGKITCHENEDITOR_API FString DescribeClass(const UClass* Class);
	PCGKITCHENEDITOR_API FString DescribeBuilderChain(const UPCGUtilsDynMeshBuilderFactoryData* Builder);
}
