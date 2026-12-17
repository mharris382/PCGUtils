// Copyright Max Harris

#include "DataVisualizations/PCGUtilsDynMeshDataVisualizations.h"

#include "Data/PCGDynamicMeshSelectionData.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Modules/ModuleManager.h"
#include "PCGModule.h"

TArray<UClass*> FPCGUtilsDynMeshDataVisualization::GetVisualizedClasses()
{
	return {
		UPCGDynamicMeshSelectionData::StaticClass(),
		UPCGUtilsDynMeshSelectionFactoryData::StaticClass(),
		UPCGUtilsDynMeshBuilderFactoryData::StaticClass() };
}

void FPCGUtilsDynMeshDataVisualization::Register()
{
	FPCGDataVisualizationRegistry& Registry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	for (UClass* Class : GetVisualizedClasses())
	{
		Registry.RegisterPCGDataVisualization(Class, MakeUnique<FPCGUtilsDynMeshDataVisualization>());
	}
}

void FPCGUtilsDynMeshDataVisualization::Unregister()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("PCG"))) { return; }
	FPCGDataVisualizationRegistry& Registry = FPCGModule::GetMutablePCGDataVisualizationRegistry();
	for (UClass* Class : GetVisualizedClasses())
	{
		Registry.UnregisterPCGDataVisualization(Class);
	}
}
