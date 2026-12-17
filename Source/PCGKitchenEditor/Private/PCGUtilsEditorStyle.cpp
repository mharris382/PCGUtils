#include "PCGUtilsEditorStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "DynMesh/PCGDynMeshExpandContractSelection.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"

TSharedPtr<FSlateStyleSet> FPCGUtilsEditorStyle::StyleInstance;

const FName FPCGUtilsEditorStyle::SelectionFactoryInputPinIcon(TEXT("PCGUtils.Pin.IN_SelectionFactory"));
const FName FPCGUtilsEditorStyle::SelectionFactoryOutputPinIcon(TEXT("PCGUtils.Pin.OUT_SelectionFactory"));
const FName FPCGUtilsEditorStyle::PainterFactoryInputPinIcon(TEXT("PCGUtils.Pin.IN_PainterFactory"));
const FName FPCGUtilsEditorStyle::PainterFactoryOutputPinIcon(TEXT("PCGUtils.Pin.OUT_Painter"));
const FName FPCGUtilsEditorStyle::PrimitiveFactoryInputPinIcon(TEXT("PCGUtils.Pin.IN_PrimitiveFactory"));
const FName FPCGUtilsEditorStyle::PrimitiveFactoryOutputPinIcon(TEXT("PCGUtils.Pin.OUT_PrimitiveFactory"));
const FName FPCGUtilsEditorStyle::PrimitiveFactoriesInputPinIcon(TEXT("PCGUtils.Pin.IN_PrimitiveFactories"));
const FName FPCGUtilsEditorStyle::PrimitiveFactoriesOutputPinIcon(TEXT("PCGUtils.Pin.OUT_PrimitiveFactories"));
const FName FPCGUtilsEditorStyle::FractureFactoryInputPinIcon(TEXT("PCGUtils.Pin.IN_FractureFactory"));
const FName FPCGUtilsEditorStyle::FractureFactoryOutputPinIcon(TEXT("PCGUtils.Pin.OUT_FractureFactory"));
const FName FPCGUtilsEditorStyle::GCSelectionFactoryInputPinIcon(TEXT("PCGUtils.Pin.IN_GCSelectionFactory"));
const FName FPCGUtilsEditorStyle::MixedSelectorPinIcon(TEXT("PCGUtils.Pin.MixedSelector"));
const FName FPCGUtilsEditorStyle::GCSelectionFactoryOutputPinIcon(TEXT("PCGUtils.Pin.OUT_GCSelectionFactory"));
const FName FPCGUtilsEditorStyle::VoxelPatternInputPinIcon(TEXT("PCGUtils.Pin.IN_VoxelPattern"));
const FName FPCGUtilsEditorStyle::VoxelPatternOutputPinIcon(TEXT("PCGUtils.Pin.OUT_VoxelPattern"));
const FName FPCGUtilsEditorStyle::VoxelPatternsInputPinIcon(TEXT("PCGUtils.Pin.IN_VoxelPatterns"));
const FName FPCGUtilsEditorStyle::VoxelPatternsOutputPinIcon(TEXT("PCGUtils.Pin.OUT_VoxelPatterns"));

void FPCGUtilsEditorStyle::Initialize()
{
	if (StyleInstance.IsValid()) return;

	StyleInstance = Create();
	FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	AddCompactNodeIconsToPCGEditorStyle();
}

void FPCGUtilsEditorStyle::Shutdown()
{
	if (!StyleInstance.IsValid()) return;

	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

FName FPCGUtilsEditorStyle::GetStyleSetName()
{
	static const FName StyleSetName(TEXT("PCGUtilsEditorStyle"));
	return StyleSetName;
}

const ISlateStyle& FPCGUtilsEditorStyle::Get()
{
	check(StyleInstance.IsValid());
	return *StyleInstance;
}

TSharedRef<FSlateStyleSet> FPCGUtilsEditorStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShared<FSlateStyleSet>(GetStyleSetName());
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("PCGKitchen"));
	check(Plugin.IsValid());

	Style->SetContentRoot(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources")));
	Style->Set(SelectionFactoryInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_SelectionFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(SelectionFactoryOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_SelectionFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PainterFactoryInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_PainterFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PainterFactoryOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_Painter"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PrimitiveFactoryInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_PrimitiveFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PrimitiveFactoryOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_Out_PrimitiveFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PrimitiveFactoriesInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_PrimitiveFactories"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(PrimitiveFactoriesOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_PrimitiveFactories"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));

	Style->Set(FractureFactoryInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_FractureFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(FractureFactoryOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_FractureFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(MixedSelectorPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_MixedSelector"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(GCSelectionFactoryInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_GCSelectionFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(GCSelectionFactoryOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_GCSelectionFactory"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));

	Style->Set(VoxelPatternInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_VoxelPattern"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(VoxelPatternOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_VoxelPattern"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(VoxelPatternsInputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_IN_VoxelPatterns"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));
	Style->Set(VoxelPatternsOutputPinIcon,
		new FSlateVectorImageBrush(
			Style->RootToContentDir(TEXT("Icons/PCGUtils_Pin_OUT_VoxelPatterns"), TEXT(".svg")),
			FVector2D(22.0f, 22.0f)));

	RegisterActionIcons(Style);
	RegisterCompactNodeIcons(Style);

	return Style;
}

namespace PCGUtilsEditorCompactIcons
{
	/** Brush name -> SVG under Resources/Icons. 22 x 22, the size PCG gives its own compact Convert icon. */
	struct FCompactIcon
	{
		FName BrushName;
		const TCHAR* File;
	};

	TArray<FCompactIcon> GetAll()
	{
		return {
			{ PCGDynMeshExpandContractSelectionConstants::ExpandCompactIcon, TEXT("Icons/PCGUtils_Icons_Selection_Expand") },
			{ PCGDynMeshExpandContractSelectionConstants::ContractCompactIcon, TEXT("Icons/PCGUtils_Icons_Selection_Contract") },
		};
	}

	const FVector2D CompactIconSize(22.0f, 22.0f);
}

TArray<FName> FPCGUtilsEditorStyle::GetCompactNodeIconNames()
{
	TArray<FName> Names;
	for (const PCGUtilsEditorCompactIcons::FCompactIcon& Icon : PCGUtilsEditorCompactIcons::GetAll()) { Names.Add(Icon.BrushName); }
	return Names;
}

void FPCGUtilsEditorStyle::RegisterCompactNodeIcons(const TSharedRef<FSlateStyleSet>& Style)
{
	for (const PCGUtilsEditorCompactIcons::FCompactIcon& Icon : PCGUtilsEditorCompactIcons::GetAll())
	{
		Style->Set(Icon.BrushName, new FSlateVectorImageBrush(Style->RootToContentDir(Icon.File, TEXT(".svg")), PCGUtilsEditorCompactIcons::CompactIconSize));
	}
}

void FPCGUtilsEditorStyle::AddCompactNodeIconsToPCGEditorStyle()
{
	// SPCGEditorGraphNodeCompact::CreateTitleWidget reads the icon from FPCGEditorStyle only, and that class is not
	// exported, so the brushes are added to the registered "PCGEditorStyle" set (an FSlateStyleSet). Added once:
	// a name that already resolves is left alone, so a module reload neither replaces nor leaks a brush. The style
	// set owns and frees them; nothing is removed on shutdown because FSlateStyleSet has no removal API.
	const ISlateStyle* PCGStyle = FSlateStyleRegistry::FindSlateStyle(TEXT("PCGEditorStyle"));
	if (!PCGStyle || !StyleInstance.IsValid())
	{
		return;
	}
	FSlateStyleSet* MutablePCGStyle = const_cast<FSlateStyleSet*>(static_cast<const FSlateStyleSet*>(PCGStyle));
	for (const PCGUtilsEditorCompactIcons::FCompactIcon& Icon : PCGUtilsEditorCompactIcons::GetAll())
	{
		if (PCGStyle->GetOptionalBrush(Icon.BrushName, nullptr, nullptr)) { continue; }
		MutablePCGStyle->Set(Icon.BrushName, new FSlateVectorImageBrush(StyleInstance->RootToContentDir(Icon.File, TEXT(".svg")), PCGUtilsEditorCompactIcons::CompactIconSize));
	}
}

void FPCGUtilsEditorStyle::RegisterActionIcons(const TSharedRef<FSlateStyleSet>& Style)
{
	// Inline-enum action icons for the fitting/alignment structures, ported (and renamed) from
	// PCGExtendedToolkit's Resources/Icons. The key suffix must match each enumerator's
	// UMETA(ActionIcon=...); FPCGUtilsInlineEnumCustomization prepends "PCGUtils.ActionIcon.".

	const FVector2D AIS_Med = FVector2D(22.0f, 22.0f);
	const FVector2D AIS_Wide = FVector2D(44.0f, 22.0f);

#define PCGUTILS_ADD_ACTION_ICON(_NAME, _SIZE) \
	Style->Set("PCGUtils.ActionIcon." #_NAME, new FSlateVectorImageBrush( \
		Style->RootToContentDir(TEXT("Icons/PCGUtils_Editor_" #_NAME), TEXT(".svg")), _SIZE));

	PCGUTILS_ADD_ACTION_ICON(AxisOrder_XYZ, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(AxisOrder_XZY, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(AxisOrder_YXZ, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(AxisOrder_YZX, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(AxisOrder_ZXY, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(AxisOrder_ZYX, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_X, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_XY, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_XYZ, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_XZ, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_Y, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_YX, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_YZ, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_Z, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_ZX, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(RotOrder_ZY, AIS_Wide)
	// EPCGUtilsFitMode
	PCGUTILS_ADD_ACTION_ICON(STF_None, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(STF_Uniform, AIS_Wide)
	PCGUTILS_ADD_ACTION_ICON(STF_Individual, AIS_Wide)

	// EPCGUtilsScaleToFit
	PCGUTILS_ADD_ACTION_ICON(Fit_None, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Fit_Fill, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Fit_Min, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Fit_Max, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Fit_Average, AIS_Med)

	// EPCGUtilsJustifyFrom
	PCGUTILS_ADD_ACTION_ICON(From_Min, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(From_Center, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(From_Max, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(From_Pivot, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(From_Custom, AIS_Med)

	// EPCGUtilsJustifyTo
	PCGUTILS_ADD_ACTION_ICON(To_Same, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(To_Min, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(To_Center, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(To_Max, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(To_Pivot, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(To_Custom, AIS_Med)

	// EPCGUtilsInputValueType (input shorthands): Constant vs @Data.
	PCGUTILS_ADD_ACTION_ICON(Constant, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(DataAttribute, AIS_Med)

	// Element domain drawer (PCGUtilsElementDomainCustomization): vertices, edges, triangles.
	PCGUTILS_ADD_ACTION_ICON(Domain_Vertices, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Domain_Edges, AIS_Med)
	PCGUTILS_ADD_ACTION_ICON(Domain_Triangles, AIS_Med)

#undef PCGUTILS_ADD_ACTION_ICON

	// Flat, subtly-tinted button chrome shared by every inline action-icon button, derived from the
	// engine "SimpleButton" widget style (same approach as PCGExtendedToolkit's "PCGEx.ActionIcon").
	FButtonStyle ActionIconButton = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton");

	FSlateBrush Brush = FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton").Pressed;
	Brush.Margin = FMargin(2, 2);

	Brush.TintColor = FLinearColor(0.1f, 0.1f, 0.1f, 0.5f);
	ActionIconButton.SetNormal(Brush);
	ActionIconButton.SetHovered(Brush);

	Brush.TintColor = FLinearColor(0.1f, 0.1f, 0.1f, 0.8f);
	ActionIconButton.SetPressed(Brush);

	Style->Set("PCGUtils.ActionIcon", ActionIconButton);
}
