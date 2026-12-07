// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGDataVisualization.h"
#include "UObject/StrongObjectPtr.h"
#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"

class UPCGParamData;

/**
 * Inspect (A) and Debug (D) for DynMesh Selection data, DynMesh Selectors and DynMesh Builders, through the engine's
 * data visualization registry (PCGDataVisualizationRegistry.h). What is shown is computed by PCGUtilsDynMeshDisplay:
 *
 *  - Data viewport (inspect): the mesh with selected triangles tinted orange and selected edges and vertices drawn as
 *    small yellow boxes, plus a one-line summary in the viewport toolbar.
 *  - Attribute list (inspect): two domains, Summary (one row: kind, element type, counts, rule settings, status) and
 *    Elements (one row per selected element: mesh, element ID, position, normal).
 *  - Level viewport (debug): the same display mesh, through the engine's DynMesh debug display.
 *
 * A Builder is built once on a fixed preview seed for display only; downstream data never sees that mesh.
 */
class FPCGUtilsDynMeshDataVisualization : public IPCGDataVisualization
{
public:
	virtual void ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data, AActor* TargetActor) const override;
	virtual FPCGTableVisualizerInfo GetTableVisualizerInfoWithDomain(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const override;
	virtual FPCGMetadataDomainID GetDefaultDomainForInspection(const UPCGData* Data) const override;
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedDomainsForInspection(const UPCGData* Data) const override;
	virtual FString GetDomainDisplayNameForInspection(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const override;
	virtual FPCGSetupSceneFunc GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const override;

	/** The data classes this visualization is registered for. */
	static TArray<UClass*> GetVisualizedClasses();

	/** Registers for every visualized class; Unregister removes exactly those. */
	static void Register();
	static void Unregister();

private:
	/**
	 * The display and table for Data, built once per data and reused while that data is inspected (switching domains,
	 * redrawing the viewport). A Builder is therefore built once per inspection, not once per query.
	 */
	TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> GetOrBuildDisplay(const UPCGData* Data) const;
	UPCGParamData* GetOrBuildTable(const UPCGData* Data) const;

	mutable TWeakObjectPtr<const UPCGData> CachedData;
	mutable TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> CachedDisplay;
	mutable TStrongObjectPtr<UPCGParamData> CachedTable;
};
