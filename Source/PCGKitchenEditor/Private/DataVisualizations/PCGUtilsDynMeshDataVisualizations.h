// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DataVisualizations/PCGUtilsDisplayDataVisualization.h"
#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"

/**
 * Inspect (A) and Debug (D) for DynMesh Selection data, DynMesh Selectors and DynMesh Builders. What is shown is
 * computed by PCGUtilsDynMeshDisplay; how it is drawn is TPCGUtilsDisplayDataVisualization:
 *
 *  - Data viewport (inspect): the mesh with selected triangles tinted orange and selected edges and vertices drawn as
 *    small yellow boxes, plus a one-line summary in the viewport toolbar.
 *  - Attribute list (inspect): Summary (one row: kind, element type, counts, rule settings, status), Data (the data's
 *    own @Data attributes) and Elements (one row per selected element: mesh, element ID, position, normal).
 *  - Level viewport (debug): the same display mesh, through the engine's DynMesh debug display.
 *
 * A Builder is built once on a fixed preview seed for display only; downstream data never sees that mesh.
 */
class FPCGUtilsDynMeshDataVisualization : public TPCGUtilsDisplayDataVisualization<PCGUtilsDynMeshDisplay::FDisplay>
{
public:
	/** The data classes this visualization is registered for. */
	PCGKITCHENEDITOR_API static TArray<UClass*> GetVisualizedClasses();

	/** Registers for every visualized class; Unregister removes exactly those. */
	static void Register();
	static void Unregister();

protected:
	virtual PCGUtilsDynMeshDisplay::FDisplay BuildDisplayFor(const UPCGData* Data) const override { return PCGUtilsDynMeshDisplay::BuildDisplay(Data); }
	virtual UPCGParamData* MakeTableFor(const PCGUtilsDynMeshDisplay::FDisplay& Display) const override { return PCGUtilsDynMeshDisplay::MakeTable(Display); }
};
