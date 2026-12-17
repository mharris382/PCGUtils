// Copyright Max Harris

#include "ComponentsEditor/PCGUtilsComponentsEditor.h"

#include "ComponentsEditor/PCGChildSplineComponentVisualizer.h"
#include "ComponentsEditor/PCGMarkerComponentVisualizer.h"
#include "ComponentsEditor/PCGVolumeComponentVisualizer.h"
#include "ComponentsEditor/PCGPathVisualizerLibrary.h"
#include "Components/PCGChildSplineComponent.h"
#include "Components/PCGMarkerComponent.h"
#include "Components/PCGPathProviderComponent.h"
#include "Components/PCGSplineComponent.h"
#include "Components/PCGVolumeComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"

namespace PCGUtilsComponentsEditor
{
	template <typename VisualizerType>
	void RegisterVisualizer(const UClass* ComponentClass)
	{
		const TSharedPtr<VisualizerType> Visualizer = MakeShared<VisualizerType>();
		GUnrealEd->RegisterComponentVisualizer(ComponentClass->GetFName(), Visualizer);
		Visualizer->OnRegister();
	}
}

void FPCGUtilsComponentsEditor::Register()
{
	if (!GUnrealEd)
	{
		return;
	}

	using namespace PCGUtilsComponentsEditor;
	RegisterVisualizer<FPCGChildSplineComponentVisualizer>(UPCGChildSplineComponent::StaticClass());
	// The plain PCG spline uses the engine's spline visualizer; FPCGSplineComponentVisualizer is not registered.
	RegisterVisualizer<FPCGMarkerComponentVisualizer>(UPCGMarkerComponent::StaticClass());
	RegisterVisualizer<FPCGVolumeComponentVisualizer>(UPCGVolumeComponent::StaticClass());
	// Shape Path and Image Path: the editor finds a visualizer by walking up from the component's class.
	RegisterVisualizer<FPCGPathProviderComponentVisualizer>(UPCGPathProviderComponent::StaticClass());
}

void FPCGUtilsComponentsEditor::Unregister()
{
	if (!GUnrealEd)
	{
		return;
	}

	GUnrealEd->UnregisterComponentVisualizer(UPCGMarkerComponent::StaticClass()->GetFName());
	GUnrealEd->UnregisterComponentVisualizer(UPCGVolumeComponent::StaticClass()->GetFName());
	GUnrealEd->UnregisterComponentVisualizer(UPCGSplineComponent::StaticClass()->GetFName());
	GUnrealEd->UnregisterComponentVisualizer(UPCGChildSplineComponent::StaticClass()->GetFName());
	GUnrealEd->UnregisterComponentVisualizer(UPCGPathProviderComponent::StaticClass()->GetFName());
}
