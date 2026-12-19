// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPtr.h"
#include "PCGUtilsDynMeshSettings.generated.h"

class UMaterialInterface;

/** What the editor's Builder preview (Inspect / Debug on Builder data) builds. */
UENUM()
enum class EPCGUtilsDynMeshBuilderPreviewMode : uint8
{
	/**
	 * One seed at the origin, unrotated, with Builder Preview Seed Size as its bounds: what DynMesh | Copy Builders
	 * builds for that seed. Scale To Fit, Justification and Padding all apply, so shapes combined from several Builders
	 * sit as they will on a real seed of that size.
	 */
	PreviewSeed UMETA(DisplayName="Fitted To Preview Seed"),

	/**
	 * No seed: what DynMesh | Copy Builders builds in No Seeds mode. Every Builder keeps its authored size at the
	 * origin and its Scale To Fit, Justification and Padding are ignored, so a shape combined from Builders that fit
	 * differently does not look like its seeded result.
	 */
	AsAuthored UMETA(DisplayName="As Authored (No Seed)")
};

UCLASS(Config=Editor, DefaultConfig, meta=(DisplayName="PCG Utils DynMesh"))
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPCGUtilsDynMeshSettings();

	virtual FName GetCategoryName() const override;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
#endif
	UPROPERTY(Config, EditAnywhere, Category="Brushes", meta=(DisplayName = "Default Mesh Brush Override Material", AllowedClasses="/Script/Engine.MaterialInterface"))
	TSoftObjectPtr<UMaterialInterface> StaticMeshBrushMaterial;

	/**
	 * Show a DynMesh node's main output pin as the type it will actually emit (purple Dynamic Mesh, or DynMesh
	 * Selection when Output Selection Data is on) instead of the grey union of every type the node can handle.
	 * A Builder input still turns the pin into a Builder pin. Open graphs refresh their pins when a node changes
	 * or the graph is reopened.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Graph Editor", meta=(DisplayName="Show Concrete DynMesh Output Pin Types"))
	bool bShowConcreteOutputPinTypes = true;

	/**
	 * What the Builder preview builds when Builder data is inspected or debugged in the graph editor. As Authored (the
	 * default) shows every Builder at its own size; fitting only happens when a Builder is placed on something.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Graph Editor", meta=(DisplayName="Builder Preview"))
	EPCGUtilsDynMeshBuilderPreviewMode BuilderPreviewMode = EPCGUtilsDynMeshBuilderPreviewMode::AsAuthored;

	/**
	 * Size of the preview seed's bounds in cm, centred on the origin. Set it to the size of the seeds the graph is
	 * realised on to see the same proportions. Each axis must be greater than 0.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Graph Editor",
		meta=(DisplayName="Builder Preview Seed Size", ClampMin="0.01",
			EditCondition="BuilderPreviewMode == EPCGUtilsDynMeshBuilderPreviewMode::PreviewSeed"))
	FVector BuilderPreviewSeedSize = FVector(100.0);

	/**
	 * Size of the markers drawn for selected vertices and edges when DynMesh data or a Selector is inspected or debugged.
	 * Markers are sized from the mesh's median edge length, so they stay smaller than the triangles they mark on any
	 * mesh; this multiplies that size. 1 is the default; lower it for dense meshes, raise it to find a few elements.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Graph Editor", meta=(DisplayName="Selection Marker Scale", ClampMin="0.01", UIMax="4.0"))
	float SelectionMarkerScale = 1.0f;
};
