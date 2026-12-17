// Copyright Max Harris

#include "DataVisualizations/PCGUtilsGeometryCollectionDataVisualizations.h"

#include "Data/PCGGeometryCollectionData.h"
#include "Factories/PCGUtilsFractureFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Modules/ModuleManager.h"
#include "PCGModule.h"

TArray<UClass*> FPCGUtilsGeometryCollectionDataVisualization::GetVisualizedClasses()
{
	return {
		UPCGGeometryCollectionData::StaticClass(),
		UPCGUtilsGeometryCollectionSelectionFactoryData::StaticClass(),
		UPCGUtilsFractureFactoryData::StaticClass() };
}

void FPCGUtilsGeometryCollectionDataVisualization::Register()
{
	FPCGDataVisualizationRegistry& Registry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	for (UClass* Class : GetVisualizedClasses())
	{
		Registry.RegisterPCGDataVisualization(Class, MakeUnique<FPCGUtilsGeometryCollectionDataVisualization>());
	}
}

void FPCGUtilsGeometryCollectionDataVisualization::Unregister()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("PCG"))) { return; }
	FPCGDataVisualizationRegistry& Registry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	for (UClass* Class : GetVisualizedClasses())
	{
		Registry.UnregisterPCGDataVisualization(Class);
	}
}
