// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DataVisualizations/PCGUtilsDisplayDataVisualization.h"
#include "DataVisualizations/PCGUtilsGeometryCollectionDisplay.h"

/**
 * Inspect (A) and Debug (D) for PCGUtilsFracture data: GC, GC Selectors and Fracture operations. What is shown is
 * computed by PCGUtilsGeometryCollectionDisplay; how it is drawn is TPCGUtilsDisplayDataVisualization:
 *
 *  - Data viewport (inspect): a GC's leaf pieces at rest, one stable colour per piece, with wireframe.
 *  - Attribute list (inspect): Summary (counts, hierarchy, bounds, materials, attribute groups), Data (the GC's @Data
 *    attributes) and Bones (one row per bone, capped at PCGUtilsGeometryCollectionDisplay::MaxBoneRows).
 *  - Level viewport (debug): the same coloured pieces at the target actor, through the engine's DynMesh debug display.
 *
 * GC Selectors and Fracture operations are rules with no collection of their own: they show their settings only.
 */
class FPCGUtilsGeometryCollectionDataVisualization : public TPCGUtilsDisplayDataVisualization<PCGUtilsGeometryCollectionDisplay::FDisplay>
{
public:
	/** The data classes this visualization is registered for (subclasses inherit it through the registry). */
	PCGKITCHENEDITOR_API static TArray<UClass*> GetVisualizedClasses();

	static void Register();
	static void Unregister();

protected:
	virtual PCGUtilsGeometryCollectionDisplay::FDisplay BuildDisplayFor(const UPCGData* Data) const override { return PCGUtilsGeometryCollectionDisplay::BuildDisplay(Data); }
	virtual UPCGParamData* MakeTableFor(const PCGUtilsGeometryCollectionDisplay::FDisplay& Display) const override { return PCGUtilsGeometryCollectionDisplay::MakeTable(Display); }
	virtual FString GetElementsDomainName() const override { return TEXT("Bones"); }
};
