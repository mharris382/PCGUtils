// Copyright Max Harris

#pragma once

#include "ComponentVisualizer.h"

class FPrimitiveDrawInterface;
class UPCGPathProviderComponent;
class USceneComponent;

/**
 * Drawing and selection shared by the path components' editor visualizers, so every path component draws and
 * behaves the same way: hidden while the component is hidden, lines and dots clickable, the same colours.
 */
namespace PCGPathVisualizerLibrary
{
	/** False while the component (its Visible flag) or its actor is hidden in the editor. */
	bool ShouldDraw(const USceneComponent* Component);

	/** A component-space polyline, drawn in world space. */
	void DrawPolyline(FPrimitiveDrawInterface* PDI, const FTransform& ToWorld, TConstArrayView<FVector> Points, bool bClosed,
		const FLinearColor& Color, float Thickness, uint8 DepthPriority);

	/** A dot at each component-space point. */
	void DrawPoints(FPrimitiveDrawInterface* PDI, const FTransform& ToWorld, TConstArrayView<FVector> Points, const FLinearColor& Color, float Size,
		uint8 DepthPriority);

	/**
	 * Selects Component (and its actor) the way a click in the viewport does: Ctrl or Shift adds to the selection,
	 * Ctrl on a selected component toggles it off.
	 */
	void SelectComponentFromClick(UActorComponent* Component, const FViewportClick& Click);
}

/** The hit proxy every line and dot of a path component carries. */
struct HPCGPathProviderProxy : public HComponentVisProxy
{
	DECLARE_HIT_PROXY()
	explicit HPCGPathProviderProxy(const UActorComponent* InComponent)
		: HComponentVisProxy(InComponent, HPP_Wireframe) {}
};

/**
 * Visualizer for every UPCGPathProviderComponent (Shape Path, Image Path). Registered on the base class; the
 * editor finds it for subclasses by walking up the class hierarchy.
 */
class FPCGPathProviderComponentVisualizer : public FComponentVisualizer
{
public:
	virtual void DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
	virtual bool VisProxyHandleClick(FEditorViewportClient* InViewportClient, HComponentVisProxy* VisProxy, const FViewportClick& Click) override;
	virtual void EndEditing() override;
	virtual UActorComponent* GetEditedComponent() const override;

private:
	TWeakObjectPtr<UPCGPathProviderComponent> EditedComponent;
};
