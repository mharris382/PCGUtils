// Copyright Max Harris
//
// The spatial Selector pin (PCGUtilsSelectors) wears the same selector icon as the DynMesh Selector pin (2026-12-09).

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGModule.h"
#include "PCGPin.h"
#include "PCGUtilsEditorStyle.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Selectors/PCGVoxelSelector.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorPinIconTest,
	"PCGUtils.Selectors.Compound.SelectorPinIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsSelectorPinIconTest::RunTest(const FString&)
{
	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FSlateBrush* InputBrush = FPCGUtilsEditorStyle::Get().GetBrush(FPCGUtilsEditorStyle::SelectionFactoryInputPinIcon);
	const FSlateBrush* OutputBrush = FPCGUtilsEditorStyle::Get().GetBrush(FPCGUtilsEditorStyle::SelectionFactoryOutputPinIcon);
	if (!TestNotNull(TEXT("The selector input pin brush exists"), InputBrush) || !TestNotNull(TEXT("The selector output pin brush exists"), OutputBrush))
	{
		return false;
	}

	const FPCGDataTypeIdentifier Selector(FPCGUtilsSelectorDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier DynMeshSelector(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier VoxelSelector(FPCGVoxelSelectorDataTypeInfo::AsId());
	// The default constructor is not exported from PCG.
	FPCGPinProperties Properties(TEXT("Selector"), Selector);
	for (const bool bIsInput : { true, false })
	{
		const TCHAR* Side = bIsInput ? TEXT("input") : TEXT("output");
		const FSlateBrush* Expected = bIsInput ? InputBrush : OutputBrush;
		Properties.AllowedTypes = Selector;
		const TTuple<const FSlateBrush*, const FSlateBrush*> SelectorIcons = Registry.GetPinIcons(Selector, Properties, bIsInput);
		TestTrue(*FString::Printf(TEXT("A Selector %s pin has the selector icon (connected)"), Side), SelectorIcons.Get<0>() == Expected);
		TestTrue(*FString::Printf(TEXT("A Selector %s pin has the selector icon (unconnected)"), Side), SelectorIcons.Get<1>() == Expected);

		Properties.AllowedTypes = DynMeshSelector;
		const TTuple<const FSlateBrush*, const FSlateBrush*> DynMeshIcons = Registry.GetPinIcons(DynMeshSelector, Properties, bIsInput);
		TestTrue(*FString::Printf(TEXT("The Selector %s pin icon is the DynMesh Selector pin's"), Side), DynMeshIcons.Get<0>() == SelectorIcons.Get<0>());

		Properties.AllowedTypes = VoxelSelector;
		const TTuple<const FSlateBrush*, const FSlateBrush*> VoxelIcons = Registry.GetPinIcons(VoxelSelector, Properties, bIsInput);
		TestTrue(*FString::Printf(TEXT("The Selector %s pin icon is the Voxel Selector pin's"), Side), VoxelIcons.Get<0>() == SelectorIcons.Get<0>());
	}
	return true;
}

#endif
