// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "Data/PCGUtilsComponentData.h"
#include "Interfaces/PCGBoundsProvider.h"
#include "Interfaces/PCGPathProvider.h"
#include "Modifiers/PCGUtilsModifierStack.h"

#include "PCGPathProviderComponent.generated.h"

/** What a drawn polyline is; it picks the polyline's editor colour. */
enum class EPCGPathVisualizationRole : uint8
{
	/** A path PCG reads. */
	Path,
	/** A path PCG reads that bounds a hole inside another one. */
	Hole,
	/** A guide that is not a path, such as an Image Path's image rectangle. */
	Frame
};

/** One polyline the editor draws for a path provider component, in component space. */
struct FPCGPathVisualization
{
	TArray<FVector> Points;
	bool bClosed = false;
	EPCGPathVisualizationRole Role = EPCGPathVisualizationRole::Path;
	/** Draw a clickable dot at every point even when Draw Points is off (an Image Path's corners). */
	bool bAlwaysDrawPoints = false;
};

/**
 * Base of the components that generate their own path points for PCG (Shape Path, Image Path). It owns what every
 * such component shares: the Path Data PCG reads, the modifier stack, regeneration on edits and moves, PCG bounds,
 * and how the editor draws and selects it. A subclass supplies its paths through IPCGPathProvider; the editor
 * draws exactly those paths (sampled along their tangents when they are curved), plus any extra polylines the
 * subclass adds in GetPathVisualization.
 *
 * The editor draws the component only while it is visible (the Visible flag in Rendering), so hiding it hides its
 * drawing. Clicking any drawn line or dot selects it.
 */
UCLASS(Abstract, ClassGroup=(PCG), BlueprintType)
class PCGKITCHENCOMPONENTS_API UPCGPathProviderComponent : public USceneComponent, public IPCGPathProvider, public IPCGBoundsProvider,
	public IPCGUtilsModifierStackOwner
{
	GENERATED_BODY()

public:
	UPCGPathProviderComponent();

	/** Standardized path data used by PCG path getter elements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="PCG", meta=(DisplayPriority=1, ShowOnlyInnerProperties))
	FPathComponentData PathData;

	/** Modifiers applied, top first, to what PCG reads from this component. The component itself is never changed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Modifiers", meta=(ShowOnlyInnerProperties))
	FPCGUtilsModifierStack ModifierStack;

#if WITH_EDITORONLY_DATA
	/** Regenerate the owner's PCG when this component is edited or moved. */
	UPROPERTY(EditAnywhere, Category="PCG|Editor", AdvancedDisplay)
	bool bAllowRegeneratePCGOnEdits = true;

	/** Draw a dot at every path point. Dots, like lines, can be clicked to select the component. */
	UPROPERTY(EditAnywhere, Category="Editor")
	bool bDrawPoints = true;

	/**
	 * Draw the paths in Path Color instead of Editor Path Color. Only has an effect while PCG > Path Color is
	 * checked; holes keep Editor Hole Color so they stay distinguishable.
	 */
	UPROPERTY(EditAnywhere, Category="Editor")
	bool bEditorColorMatchesPathColor = true;

	/** The colour paths are drawn in, unless they take Path Color (see Editor Color Matches Path Color). */
	UPROPERTY(EditAnywhere, Category="Editor")
	FLinearColor EditorPathColor = FLinearColor::Green;

	/** The colour of paths that bound a hole (an Image Path's inner contours). */
	UPROPERTY(EditAnywhere, Category="Editor")
	FLinearColor EditorHoleColor = FLinearColor(1.0f, 0.45f, 0.05f);

	/** The colour of guides that are not paths, such as an Image Path's image rectangle. */
	UPROPERTY(EditAnywhere, Category="Editor")
	FLinearColor EditorFrameColor = FLinearColor(0.35f, 0.35f, 0.35f);

	/** The colour of the point dots. */
	UPROPERTY(EditAnywhere, Category="Editor")
	FLinearColor EditorPointColor = FLinearColor::Yellow;
#endif

	/**
	 * The polylines the editor draws for this component, in component space: every path it provides (curved paths
	 * sampled along their tangents), and whatever guides a subclass adds. Also what Get PCG Actor Bounding Box measures.
	 */
	virtual void GetPathVisualization(TArray<FPCGPathVisualization>& OutPolylines) const;

#if WITH_EDITOR
	/** The colour a polyline of this role is drawn in. */
	FLinearColor GetEditorColor(EPCGPathVisualizationRole Role) const;
	bool ShouldDrawPoints() const { return bDrawPoints; }
#endif

	//~ IPCGPathProvider
	virtual FPathComponentData GetPathData_Implementation() const override { return PathData; }

	//~ IPCGBoundsProvider
	virtual bool GetPCGActorBoundingBox_Implementation(AActor* Actor, FBox& OutBounds) const override;

	//~ IPCGUtilsModifierStackOwner
	virtual const FPCGUtilsModifierStack* GetModifierStack() const override { return &ModifierStack; }
	virtual FPCGUtilsModifierStack* GetMutableModifierStack() override { return &ModifierStack; }

protected:
	/** Regenerates the owner's PCG, when Allow Regenerate PCG On Edits is on. */
	void RefreshPCG();

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditComponentMove(bool bFinished) override;
#endif
};
