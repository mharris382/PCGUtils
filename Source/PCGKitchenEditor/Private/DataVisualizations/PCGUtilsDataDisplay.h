// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Metadata/PCGMetadataCommon.h"
#include "Materials/MaterialInterface.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPtr.h"

class UDynamicMeshComponent;
class UPCGDynamicMeshData;
class UPCGParamData;

/**
 * What every PCGUtils data visualisation shows, whatever the data family: a kind, a one-line status for the data
 * viewport toolbar, a one-row Summary table and an optional vertex-coloured display mesh. The family displays
 * (PCGUtilsDynMeshDisplay, PCGUtilsGeometryCollectionDisplay) derive from FDisplayBase and add their own element
 * rows; TPCGUtilsDisplayDataVisualization draws any of them.
 */
namespace PCGUtilsDataDisplay
{
	/**
	 * The attribute list's Summary tab. A domain of the display only, no data has it: the summary must not stand in for
	 * the data's real @Data domain, which has its own tab.
	 */
	inline const FPCGMetadataDomainID SummaryDomain{EPCGMetadataDomainFlag::Custom, 0x5355, TEXT("Summary")};

	struct FDisplayBase
	{
		/** What the data is, in the words of the graph: "DynMesh Selection", "GC", "GC Selector (Rule)", ... */
		FString Kind;
		/** One line for the viewport toolbar: what is shown, or why nothing is. */
		FString StatusLine;
		/** The Summary table: one row, these columns, in this order. */
		TArray<TPair<FString, FString>> Summary;

		/**
		 * The mesh to draw, coloured per triangle through its primary colour overlay. A triangle with material ID
		 * WireframeMaterialID (only when the mesh has a material ID attribute) is drawn as a faint wireframe instead: the
		 * bound Selector display uses that for the unselected mesh.
		 */
		bool bHasMesh = false;
		UE::Geometry::FDynamicMesh3 DisplayMesh;
		/** DisplayMesh is the data's own mesh (a Builder's), drawn with its own Materials and not with display colours. */
		bool bOwnMaterials = false;
		/**
		 * Soft on purpose: a display is cached for as long as the editor runs, and the Material Editor's Apply replaces a
		 * material in place, which the engine refuses (a crash) while anything holds a TStrongObjectPtr to it. A soft
		 * reference finds the replacement.
		 */
		TArray<TSoftObjectPtr<UMaterialInterface>> Materials;

		void AddSummary(const FString& Column, const FString& Value) { Summary.Emplace(Column, Value); }
	};

	/** Long property values are cut to this many characters in the summary. */
	constexpr int32 MaxSummaryValueLength = 200;

	PCGKITCHENEDITOR_API FString Truncate(FString Value, int32 MaxLength = MaxSummaryValueLength);

	/**
	 * Adds one Summary row per reflected property Object declares on OwnerBase or below (OwnerBase's own included),
	 * skipping transient, deprecated and Skipped ones. Object properties and arrays of them go through DescribeObject.
	 */
	void AddReflectedProperties(FDisplayBase& Display, const UObject* Object, const UClass* OwnerBase,
		TConstArrayView<FName> Skipped, TFunctionRef<FString(const UObject*)> DescribeObject);

	/** A Summary column name as a legal attribute name (letters, digits, space, _, - and /). */
	PCGKITCHENEDITOR_API FString ToAttributeName(const FString& Column);

	/** A new attribute set whose @Data domain holds the Summary row as FString columns. Elements are the caller's. */
	PCGKITCHENEDITOR_API UPCGParamData* MakeSummaryTable(const FDisplayBase& Display);

	/** Material slot 0 of every display mesh: the vertex colours. */
	constexpr int32 VertexColorMaterialID = 0;
	/** Material slot 1, used only when the display mesh has a material ID attribute: a faint wireframe. */
	constexpr int32 WireframeMaterialID = 1;

	/** The material that shows a display mesh's vertex colours. */
	PCGKITCHENEDITOR_API UMaterialInterface* GetDisplayMaterial();

	/** The engine wireframe material (/Engine/EngineDebugMaterials/WireframeMaterial), referenced by path. */
	PCGKITCHENEDITOR_API UMaterialInterface* GetWireframeBaseMaterial();

	/** The colour the wireframe slot draws in: a muted grey, so a highlighted selection reads over it. */
	PCGKITCHENEDITOR_API FLinearColor GetWireframeColor();

	/**
	 * Mesh as DynMesh data for the preview scene and the engine's debug display: the vertex-colour material, plus the
	 * wireframe material in slot 1 when the mesh has a material ID attribute.
	 */
	PCGKITCHENEDITOR_API UPCGDynamicMeshData* MakeDisplayData(const UE::Geometry::FDynamicMesh3& Mesh);

	/** What Display shows: its mesh with its own materials when it has them, else as above. */
	PCGKITCHENEDITOR_API UPCGDynamicMeshData* MakeDisplayData(const FDisplayBase& Display);

	/**
	 * The data viewport's component for a display mesh. It draws no wireframe overlay of its own: plain mesh edges are
	 * the viewport's Mesh Edges show flag, so the overlay would only double them (2026-12-09). Lines that carry meaning
	 * (selected edges and vertices, a bound Selector's unselected wireframe) are part of the display mesh itself.
	 */
	PCGKITCHENEDITOR_API UDynamicMeshComponent* MakePreviewComponent(const FDisplayBase& Display);
}
