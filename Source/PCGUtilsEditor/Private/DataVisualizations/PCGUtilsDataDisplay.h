// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Templates/Function.h"

class UMaterialInterface;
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
	struct FDisplayBase
	{
		/** What the data is, in the words of the graph: "DynMesh Selection", "GC", "GC Selector (Rule)", ... */
		FString Kind;
		/** One line for the viewport toolbar: what is shown, or why nothing is. */
		FString StatusLine;
		/** The Summary table: one row, these columns, in this order. */
		TArray<TPair<FString, FString>> Summary;

		/** The mesh to draw, coloured per triangle through its primary colour overlay. */
		bool bHasMesh = false;
		UE::Geometry::FDynamicMesh3 DisplayMesh;

		void AddSummary(const FString& Column, const FString& Value) { Summary.Emplace(Column, Value); }
	};

	/** Long property values are cut to this many characters in the summary. */
	constexpr int32 MaxSummaryValueLength = 200;

	FString Truncate(FString Value, int32 MaxLength = MaxSummaryValueLength);

	/**
	 * Adds one Summary row per reflected property Object declares on OwnerBase or below (OwnerBase's own included),
	 * skipping transient, deprecated and Skipped ones. Object properties and arrays of them go through DescribeObject.
	 */
	void AddReflectedProperties(FDisplayBase& Display, const UObject* Object, const UClass* OwnerBase,
		TConstArrayView<FName> Skipped, TFunctionRef<FString(const UObject*)> DescribeObject);

	/** A Summary column name as a legal attribute name (letters, digits, space, _, - and /). */
	FString ToAttributeName(const FString& Column);

	/** A new attribute set whose @Data domain holds the Summary row as FString columns. Elements are the caller's. */
	UPCGParamData* MakeSummaryTable(const FDisplayBase& Display);

	/** The material that shows a display mesh's vertex colours. */
	UMaterialInterface* GetDisplayMaterial();

	/** Mesh as DynMesh data with the vertex-colour material, for the preview scene and the engine's debug display. */
	UPCGDynamicMeshData* MakeDisplayData(const UE::Geometry::FDynamicMesh3& Mesh);
}
