#include "PCGUtilsEditor.h"
#include "PCGUtilsEditorStyle.h"
#include "PCGModule.h"
#include "PCGPin.h"
#include "Customizations/PluginCustomizations.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Elements/PCGVoxelPattern.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Selectors/PCGVoxelSelector.h"
#include "Visualizers/PCGMarkerComponentVisualizer.h"
#include "Visualizers/PCGVolumeComponentVisualizer.h"
#include "Visualizers/PCGSplineComponentVisualizer.h"
#include "Visualizers/PCGChildSplineComponentVisualizer.h"
#include "Visualizers/ShapePathComponentVisualizer.h"
#include "Visualizers/ImagePathComponentVisualizer.h"
#include "Components/ImagePathComponent.h"
#include "Components/PCGMarkerComponent.h"
#include "Components/PCGVolumeComponent.h"
#include "Components/PCGSplineComponent.h"
#include "Components/PCGChildSplineComponent.h"
#include "ShapePath/ShapePathComponent.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "FPCGUtilsEditorModule"

void FPCGUtilsEditor::StartupModule()
{
	FPCGUtilsEditorStyle::Initialize();
	RegisterPinIcons();
	PluginCustomizations::RegisterCustomizations();

	if (GUnrealEd)
	{
		TSharedPtr<FPCGChildSplineComponentVisualizer> ChildSplineVis = MakeShared<FPCGChildSplineComponentVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(UPCGChildSplineComponent::StaticClass()->GetFName(), ChildSplineVis);
		ChildSplineVis->OnRegister();

		//GUnrealEd->RegisterComponentVisualizer(
		//	UPCGSplineComponent::StaticClass()->GetFName(),
		//	MakeShareable(new FPCGSplineComponentVisualizer));

		TSharedPtr<FPCGMarkerComponentVisualizer> MarkerVis = MakeShared<FPCGMarkerComponentVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(UPCGMarkerComponent::StaticClass()->GetFName(), MarkerVis);
		MarkerVis->OnRegister();

		TSharedPtr<FPCGVolumeComponentVisualizer> VolumeVis = MakeShared<FPCGVolumeComponentVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(UPCGVolumeComponent::StaticClass()->GetFName(), VolumeVis);
		VolumeVis->OnRegister();

		TSharedPtr<FShapePathComponentVisualizer> ShapeVis = MakeShared<FShapePathComponentVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(UShapePathComponent::StaticClass()->GetFName(), ShapeVis);
		ShapeVis->OnRegister();

		TSharedPtr<FImagePathComponentVisualizer> ImagePathVis = MakeShared<FImagePathComponentVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(UImagePathComponent::StaticClass()->GetFName(), ImagePathVis);
		ImagePathVis->OnRegister();
	}
}

void FPCGUtilsEditor::ShutdownModule()
{
	PluginCustomizations::UnregisterCustomizations();

	if (GUnrealEd)
	{
		GUnrealEd->UnregisterComponentVisualizer(UPCGMarkerComponent::StaticClass()->GetFName());
		GUnrealEd->UnregisterComponentVisualizer(UPCGVolumeComponent::StaticClass()->GetFName());
		GUnrealEd->UnregisterComponentVisualizer(UPCGSplineComponent::StaticClass()->GetFName());
		GUnrealEd->UnregisterComponentVisualizer(UPCGChildSplineComponent::StaticClass()->GetFName());
		GUnrealEd->UnregisterComponentVisualizer(UShapePathComponent::StaticClass()->GetFName());
		GUnrealEd->UnregisterComponentVisualizer(UImagePathComponent::StaticClass()->GetFName());
	}

	UnregisterPinIcons();
	FPCGUtilsEditorStyle::Shutdown();
}

void FPCGUtilsEditor::RegisterPinIcons()
{
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::SelectionFactoryInputPinIcon
					: FPCGUtilsEditorStyle::SelectionFactoryOutputPinIcon);

			return MakeTuple(Brush, Brush);
		});

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::PainterFactoryInputPinIcon
					: FPCGUtilsEditorStyle::PainterFactoryOutputPinIcon);
			return MakeTuple(Brush, Brush);
		});

	// A Vertex Value pin is fed by Painters and looks like a Painter pin.
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::PainterFactoryInputPinIcon
					: FPCGUtilsEditorStyle::PainterFactoryOutputPinIcon);
			return MakeTuple(Brush, Brush);
		});

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties& PinProperties, const bool bIsInput)
		{
			const bool bIsMultiple =
				PinProperties.bAllowMultipleData || PinProperties.AllowsMultipleConnections();
			const FName& BrushName = bIsMultiple
				? (bIsInput
					? FPCGUtilsEditorStyle::PrimitiveFactoriesInputPinIcon
					: FPCGUtilsEditorStyle::PrimitiveFactoriesOutputPinIcon)
				: (bIsInput
					? FPCGUtilsEditorStyle::PrimitiveFactoryInputPinIcon
					: FPCGUtilsEditorStyle::PrimitiveFactoryOutputPinIcon);
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(BrushName);

			return MakeTuple(Brush, Brush);
		});

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsFractureFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::FractureFactoryInputPinIcon
					: FPCGUtilsEditorStyle::FractureFactoryOutputPinIcon);
			return MakeTuple(Brush, Brush);
		});

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::GCSelectionFactoryInputPinIcon
					: FPCGUtilsEditorStyle::GCSelectionFactoryOutputPinIcon);
			return MakeTuple(Brush, Brush);
		});

	// A Voxel Selector pin looks like the other selector pins.
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGVoxelSelectorDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties&, const bool bIsInput)
		{
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(
				bIsInput
					? FPCGUtilsEditorStyle::SelectionFactoryInputPinIcon
					: FPCGUtilsEditorStyle::SelectionFactoryOutputPinIcon);
			return MakeTuple(Brush, Brush);
		});

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinIconsFunction(
		FPCGVoxelPatternDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&, const FPCGPinProperties& PinProperties, const bool bIsInput)
		{
			const bool bIsMultiple =
				PinProperties.bAllowMultipleData || PinProperties.AllowsMultipleConnections();
			const FName& BrushName = bIsMultiple
				? (bIsInput
					? FPCGUtilsEditorStyle::VoxelPatternsInputPinIcon
					: FPCGUtilsEditorStyle::VoxelPatternsOutputPinIcon)
				: (bIsInput
					? FPCGUtilsEditorStyle::VoxelPatternInputPinIcon
					: FPCGUtilsEditorStyle::VoxelPatternOutputPinIcon);
			const FSlateBrush* Brush = FPCGUtilsEditorStyle::Get().GetBrush(BrushName);
			return MakeTuple(Brush, Brush);
		});

	bPinIconsRegistered = true;
}

void FPCGUtilsEditor::UnregisterPinIcons()
{
	if (!bPinIconsRegistered || !FModuleManager::Get().IsModuleLoaded(TEXT("PCG")))
	{
		return;
	}

	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsFractureFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGVoxelSelectorDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinIconsFunction(
		FPCGVoxelPatternDataTypeInfo::AsId());
	bPinIconsRegistered = false;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPCGUtilsEditor, PCGUtilsEditor)
