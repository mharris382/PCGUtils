// Copyright Max Harris

#include "DataVisualizations/PCGUtilsDynMeshDataVisualizations.h"

#include "AdvancedPreviewScene.h"
#include "Components/DynamicMeshComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DataVisualizations/PCGDataVisualizationHelpers.h"
#include "Editor.h"
#include "Modules/ModuleManager.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace PCGUtilsDynMeshDataVisualizations
{
	/** Summary is the attribute set's @Data domain, Elements its element domain (UPCGParamData's two domains). */
	const FPCGMetadataDomainID& SummaryDomain() { return PCGMetadataDomainID::Data; }
	const FPCGMetadataDomainID& ElementsDomain() { return PCGMetadataDomainID::Elements; }
}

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

TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> FPCGUtilsDynMeshDataVisualization::GetOrBuildDisplay(const UPCGData* Data) const
{
	if (!Data) { return nullptr; }
	if (!CachedDisplay || CachedData.Get() != Data)
	{
		CachedData = Data;
		CachedDisplay = MakeShared<const PCGUtilsDynMeshDisplay::FDisplay>(PCGUtilsDynMeshDisplay::BuildDisplay(Data));
		CachedTable.Reset();
	}
	return CachedDisplay;
}

UPCGParamData* FPCGUtilsDynMeshDataVisualization::GetOrBuildTable(const UPCGData* Data) const
{
	const TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> Display = GetOrBuildDisplay(Data);
	if (!Display) { return nullptr; }
	if (!CachedTable) { CachedTable.Reset(PCGUtilsDynMeshDisplay::MakeTable(*Display)); }
	return CachedTable.Get();
}

void FPCGUtilsDynMeshDataVisualization::ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data, AActor* TargetActor) const
{
	const TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> Display = GetOrBuildDisplay(Data);
	if (!Display || !Display->bHasMesh)
	{
		// A pure rule has no mesh to draw in the level; the attribute list (A) shows its summary instead.
		UE_LOGF(LogPCG, Log, "%ls", *(Display ? Display->StatusLine : FString(TEXT("Nothing to debug-display."))));
		return;
	}
	// The engine's DynMesh debug display draws the display mesh as a transient managed component on the target actor.
	const IPCGDataVisualization* MeshVisualization = FPCGModule::GetConstPCGDataVisualizationRegistry().GetDataVisualization(UPCGDynamicMeshData::StaticClass());
	if (!MeshVisualization || MeshVisualization == this) { return; }
	TStrongObjectPtr<UPCGDynamicMeshData> DisplayData(PCGUtilsDynMeshDisplay::MakeDisplayData(*Display));
	MeshVisualization->ExecuteDebugDisplay(Context, SettingsInterface, DisplayData.Get(), TargetActor);
}

FPCGTableVisualizerInfo FPCGUtilsDynMeshDataVisualization::GetTableVisualizerInfoWithDomain(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const
{
	using namespace PCGUtilsDynMeshDataVisualizations;
	UPCGParamData* Table = GetOrBuildTable(Data);
	if (!Table) { return {}; }
	const FPCGMetadataDomainID& Domain = DomainID == ElementsDomain() ? ElementsDomain() : SummaryDomain();
	FPCGTableVisualizerInfo Info = PCGDataVisualizationHelpers::CreateDefaultMetadataColumnInfos(Table, Domain);
	// The attribute list keeps the table it is given alive (SPCGEditorGraphAttributeListView holds it in a UPROPERTY-like
	// TObjectPtr), and the original data stays what the viewport shows.
	Info.Data = Table;
	return Info;
}

FPCGMetadataDomainID FPCGUtilsDynMeshDataVisualization::GetDefaultDomainForInspection(const UPCGData* Data) const
{
	return Data ? PCGUtilsDynMeshDataVisualizations::SummaryDomain() : PCGMetadataDomainID::Invalid;
}

TArray<FPCGMetadataDomainID> FPCGUtilsDynMeshDataVisualization::GetAllSupportedDomainsForInspection(const UPCGData* Data) const
{
	using namespace PCGUtilsDynMeshDataVisualizations;
	if (!Data) { return {}; }
	return { SummaryDomain(), ElementsDomain() };
}

FString FPCGUtilsDynMeshDataVisualization::GetDomainDisplayNameForInspection(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const
{
	return DomainID == PCGUtilsDynMeshDataVisualizations::ElementsDomain() ? TEXT("Elements") : TEXT("Summary");
}

FPCGSetupSceneFunc FPCGUtilsDynMeshDataVisualization::GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const
{
	return [this, WeakData = TWeakObjectPtr<const UPCGData>(Data)](FPCGSceneSetupParams& InOutParams)
	{
		if (!InOutParams.Scene) { return; }
		const TSharedPtr<const PCGUtilsDynMeshDisplay::FDisplay> Display = GetOrBuildDisplay(WeakData.Get());
		if (!Display) { return; }

		InOutParams.ViewportToolbarWidget = SNew(SBox)
			.Padding(FMargin(6.0f, 2.0f))
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Display->StatusLine))
				.ToolTipText(FText::FromString(Display->Kind))
			];

		if (!Display->bHasMesh) { return; }
		UDynamicMeshComponent* Component = NewObject<UDynamicMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		TStrongObjectPtr<UPCGDynamicMeshData> DisplayData(PCGUtilsDynMeshDisplay::MakeDisplayData(*Display));
		DisplayData->InitializeDynamicMeshComponentFromData(Component);
		Component->SetEnableWireframeRenderPass(true);
		InOutParams.ManagedResources.Add(Component);
		if (GEditor && GEditor->PreviewPlatform.GetEffectivePreviewFeatureLevel() <= ERHIFeatureLevel::ES3_1)
		{
			Component->SetMobility(EComponentMobility::Static);
		}
		InOutParams.Scene->AddComponent(Component, FTransform::Identity);
		InOutParams.FocusBounds = Component->CalcLocalBounds();
	};
}
