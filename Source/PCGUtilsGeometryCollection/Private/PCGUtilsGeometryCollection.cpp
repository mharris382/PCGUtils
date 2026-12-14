// Copyright Max Harris

#include "PCGUtilsGeometryCollection.h"

#if WITH_EDITOR
#include "Data/PCGGeometryCollectionData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Misc/CoreDelegates.h"
#include "PCGModule.h"
#endif

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Elements/Conversion/PCGDynMeshToGeometryCollection.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Pieces/PCGUtilsGeometryCollectionPieceProvider.h"

#define LOCTEXT_NAMESPACE "FPCGUtilsGeometryCollectionModule"

DEFINE_LOG_CATEGORY(LogPCGUtilsGeometryCollection);

namespace
{
	/** Lets opted-in mesh nodes run on a GC's pieces. Stateless, so one for the life of the module. */
	FPCGUtilsGeometryCollectionPieceProvider GPieceProvider;
}

void FPCGUtilsGeometryCollectionModule::StartupModule()
{
	RegisterConversions();
	PCGUtilsDynMeshPieceProviders::Register(&GPieceProvider);
#if WITH_EDITOR
	if (FPCGModule::IsPCGModuleLoaded())
	{
		RegisterPinColors();
	}
	else
	{
		FModuleManager::Get().OnModulesChanged().AddRaw(
			this, &FPCGUtilsGeometryCollectionModule::OnModulesChanged);
	}

	// The registry lives in the PCG module, so clean up on PreExit rather than in ShutdownModule - module
	// shutdown order is not guaranteed. Mirrors FPCGUtilsDynMeshModule.
	FCoreDelegates::OnPreExit.AddRaw(this, &FPCGUtilsGeometryCollectionModule::OnPreExit);
#endif
}

void FPCGUtilsGeometryCollectionModule::ShutdownModule()
{
	UnregisterConversions();
	PCGUtilsDynMeshPieceProviders::Unregister(&GPieceProvider);
#if WITH_EDITOR
	FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	FCoreDelegates::OnPreExit.RemoveAll(this);
#endif
}

void FPCGUtilsGeometryCollectionModule::RegisterConversions()
{
	if (!ConversionHandles.IsEmpty()) { return; }
	auto Register = [this](FPCGUtilsConversion&& Conversion)
	{
		if (const FPCGUtilsConversionHandle Handle = PCGUtilsConversions::Register(MoveTemp(Conversion)); Handle != 0)
		{
			ConversionHandles.Add(Handle);
		}
	};

	// DynMesh on a GC pin.
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh).GetId();
		Conversion.ToType = FPCGGeometryCollectionDataTypeInfo::AsId();
		Conversion.SettingsClass = UPCGDynMeshToGeometryCollectionSettings::StaticClass();
		Conversion.Message = LOCTEXT("DynMeshToGC", "Convert with GC | From DynMesh");
		Register(MoveTemp(Conversion));
	}
	// A Builder realised to a DynMesh. Never a direct hook (DynMesh pins are the engine's type); it is the first half of
	// the Builder -> GC chain: Realize Builders (No Seeds), then GC | From DynMesh.
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId();
		Conversion.ToType = FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh).GetId();
		Conversion.SettingsClass = UPCGDynMeshRealizeBuildersSettings::StaticClass();
		// No Seeds: the Builders pin is then the first input, which receives the dropped wire.
		Conversion.ConfigureNode = [](UPCGSettings* Settings, const FPCGDataTypeBaseId&)
		{
			UPCGDynMeshRealizeBuildersSettings* Realize = CastChecked<UPCGDynMeshRealizeBuildersSettings>(Settings);
			Realize->Mode = EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds;
			return true;
		};
		Conversion.Message = LOCTEXT("BuilderToDynMesh", "Convert with Realize Builders");
		Register(MoveTemp(Conversion));
	}
}

void FPCGUtilsGeometryCollectionModule::UnregisterConversions()
{
	for (const FPCGUtilsConversionHandle Handle : ConversionHandles) { PCGUtilsConversions::Unregister(Handle); }
	ConversionHandles.Reset();
}

#if WITH_EDITOR
void FPCGUtilsGeometryCollectionModule::RegisterPinColors()
{
	if (bPinColorsRegistered)
	{
		return;
	}

	// One colour for the whole fracture domain. Authored as sRGB hex, converted so Slate receives linear -
	// same idiom as FPCGUtilsDynMeshModule::RegisterPinColors.
	static const FLinearColor FractureDomainPinColor =
		FLinearColor::FromSRGBColor(FColor::FromHex(PCGUtilsFracture::DomainColorHex));

	FPCGDataTypeRegistry& Registry = FPCGModule::GetMutableDataTypeRegistry();
	const auto ColorFn = [](const FPCGDataTypeIdentifier&) { return FractureDomainPinColor; };

	Registry.RegisterPinColorFunction(FPCGGeometryCollectionDataTypeInfo::AsId(), ColorFn);
	Registry.RegisterPinColorFunction(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), ColorFn);
	bPinColorsRegistered = true;
}

void FPCGUtilsGeometryCollectionModule::OnModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (ModuleName == FName(TEXT("PCG")) && ChangeReason == EModuleChangeReason::ModuleLoaded)
	{
		RegisterPinColors();
		FModuleManager::Get().OnModulesChanged().RemoveAll(this);
	}
}

void FPCGUtilsGeometryCollectionModule::OnPreExit()
{
	if (!bPinColorsRegistered || !FPCGModule::IsPCGModuleLoaded())
	{
		return;
	}

	FPCGDataTypeRegistry& Registry = FPCGModule::GetMutableDataTypeRegistry();
	Registry.UnregisterPinColorFunction(FPCGGeometryCollectionDataTypeInfo::AsId());
	Registry.UnregisterPinColorFunction(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId());
	bPinColorsRegistered = false;
}
#endif

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPCGUtilsGeometryCollectionModule, PCGUtilsGeometryCollection)
