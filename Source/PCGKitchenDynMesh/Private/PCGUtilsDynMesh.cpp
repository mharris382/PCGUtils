// Copyright Max Harris

#include "PCGUtilsDynMesh.h"


#if WITH_EDITOR
#include "PCGModule.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "Geometry/PCGUtilsStaticMeshBrushCache.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#endif

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Elements/Creation/PrimitiveBuilder/PCGDynMeshSourcePrimitive.h"
#include "PCGCommon.h"

#define LOCTEXT_NAMESPACE "FPCGUtilsDynMeshModule"

namespace
{
	/** DynMesh data dropped on a Builder pin inserts Builder | From DynMesh. */
	FPCGUtilsConversionHandle GDynMeshToBuilderConversion = 0;
}

DEFINE_LOG_CATEGORY(LogPCGUtilsDynMesh);

void FPCGUtilsDynMeshModule::StartupModule()
{
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh).GetId();
		Conversion.ToType = FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId();
		Conversion.SettingsClass = UPCGDynMeshBuilderFromDynMeshSettings::StaticClass();
		Conversion.Message = LOCTEXT("DynMeshToBuilder", "Convert DynMesh to Builder");
		GDynMeshToBuilderConversion = PCGUtilsConversions::Register(MoveTemp(Conversion));
	}

#if WITH_EDITOR
	if (FPCGModule::IsPCGModuleLoaded())
	{
		RegisterPinColors();
	}
	else
	{
		// This module loads in PreDefault so its asset-serialized UClasses exist before
		// restored PCG graphs. The PCG registry itself is initialized in PCG's Default-
		// phase StartupModule, so registry customization must wait for ModuleLoaded.
		FModuleManager::Get().OnModulesChanged().AddRaw(
			this, &FPCGUtilsDynMeshModule::OnModulesChanged);
	}

	// The registry lives in the PCG module; register cleanup on PreExit (as PCGEditor does)
	// rather than in ShutdownModule, since module shutdown order is not guaranteed here.
	FCoreDelegates::OnPreExit.AddRaw(this, &FPCGUtilsDynMeshModule::OnPreExit);
#endif
}

void FPCGUtilsDynMeshModule::ShutdownModule()
{
	if (GDynMeshToBuilderConversion != 0)
	{
		PCGUtilsConversions::Unregister(GDynMeshToBuilderConversion);
		GDynMeshToBuilderConversion = 0;
	}

#if WITH_EDITOR
	FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
#endif
}

#if WITH_EDITOR
void FPCGUtilsDynMeshModule::RegisterPinColors()
{
	if (bPinColorsRegistered)
	{
		return;
	}

	// Blender-inspired selection yellow. Convert from the authored sRGB hex value so Slate receives
	// the correct linear color, and share it across materialized selections and selection factories.
	static const FLinearColor DynamicMeshSelectionPinColor =
		FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("EDD76CFF")));

	// Copper/orange, distinct from the selection yellow, to read as "deferred geometry expression" rather
	// than "selection-predicate". Shared by every DynMesh Builder: leaves, decorators, and future binary ops.
	static const FLinearColor BuilderPinColor =
		FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("D97B3FFF")));

	// NOTE: the Painter ("scalar/color field") pin color moved to the PCGUtilsPainter module along with
	// the Painter feature family. See FPCGUtilsPainterModule::RegisterPinColors.

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGDataTypeInfoDynamicMeshSelection::AsId(),
		[](const FPCGDataTypeIdentifier&) { return DynamicMeshSelectionPinColor; });

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return DynamicMeshSelectionPinColor; });

	// A Selector that came with the geometry it selects (a topology node's Result pin) is a deeper gold (FFB31A)
	// than a pure rule, so a bound selection reads apart from a rule at a glance. Registered on a child type of
	// the Selector, so the registry (children first) picks it for that pin only.
	static const FLinearColor BoundSelectorPinColor =
		FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("FFB31AFF")));
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return BoundSelectorPinColor; });

	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return BuilderPinColor; });

	// A Vertex Value pin is fed by Painters, so it shows the Painter violet (FPCGUtilsPainterModule registers
	// the same value on the Painter type itself; the registry checks children first, so neither overrides
	// the other).
	static const FLinearColor VertexValuePinColor =
		FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("9B7BFFFF")));
	FPCGModule::GetMutableDataTypeRegistry().RegisterPinColorFunction(
		FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId(),
		[](const FPCGDataTypeIdentifier&) { return VertexValuePinColor; });

	bPinColorsRegistered = true;
}

void FPCGUtilsDynMeshModule::OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (ModuleName == FName(TEXT("PCG")) && ChangeReason == EModuleChangeReason::ModuleLoaded)
	{
		RegisterPinColors();
		FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	}
}

void FPCGUtilsDynMeshModule::OnPreExit()
{
	// Unbind the cache's Static Mesh change watchers while those assets still exist.
	FStaticMeshBrushCache::Get().Clear();

	if (!bPinColorsRegistered || !FPCGModule::IsPCGModuleLoaded())
	{
		return;
	}

	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGDataTypeInfoDynamicMeshSelection::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	FPCGModule::GetMutableDataTypeRegistry().UnregisterPinColorFunction(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId());
	bPinColorsRegistered = false;
}
#endif

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPCGUtilsDynMeshModule, PCGKitchenDynMesh)
