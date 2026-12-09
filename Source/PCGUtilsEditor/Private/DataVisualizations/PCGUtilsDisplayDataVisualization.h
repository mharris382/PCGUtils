// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "AdvancedPreviewScene.h"
#include "Components/DynamicMeshComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "DataVisualizations/PCGDataVisualizationHelpers.h"
#include "DataVisualizations/PCGUtilsDataDisplay.h"
#include "Editor.h"
#include "PCGDataVisualization.h"
#include "PCGModule.h"
#include "PCGParamData.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

/**
 * Inspect (A) and Debug (D) for one PCGUtils data family, through the engine's data visualization registry
 * (PCGDataVisualizationRegistry.h). A family supplies how to build its display (DisplayType derives from
 * PCGUtilsDataDisplay::FDisplayBase) and how to turn it into an attribute set; this draws it:
 *
 *  - Data viewport (inspect): the display mesh with wireframe, plus the one-line status in the viewport toolbar.
 *  - Attribute list (inspect): two domains, Summary (the @Data row) and the family's element rows.
 *  - Level viewport (debug): the same display mesh, through the engine's DynMesh debug display, which draws it as a
 *    transient component on the target actor - so it lands at the actor transform, like any DynMesh.
 *
 * The display and the table are built once per data and reused while that data is inspected (switching domains,
 * redrawing the viewport), never per repaint, and never during graph execution.
 */
template<typename DisplayType>
class TPCGUtilsDisplayDataVisualization : public IPCGDataVisualization
{
public:
	virtual void ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data, AActor* TargetActor) const override
	{
		const TSharedPtr<const DisplayType> Display = GetOrBuildDisplay(Data);
		if (!Display || !Display->bHasMesh)
		{
			// A pure rule has no mesh to draw in the level; the attribute list (A) shows its summary instead.
			UE_LOGF(LogPCG, Log, "%ls", *(Display ? Display->StatusLine : FString(TEXT("Nothing to debug-display."))));
			return;
		}
		const IPCGDataVisualization* MeshVisualization = FPCGModule::GetConstPCGDataVisualizationRegistry().GetDataVisualization(UPCGDynamicMeshData::StaticClass());
		if (!MeshVisualization || MeshVisualization == this) { return; }
		TStrongObjectPtr<UPCGDynamicMeshData> DisplayData(PCGUtilsDataDisplay::MakeDisplayData(Display->DisplayMesh));
		MeshVisualization->ExecuteDebugDisplay(Context, SettingsInterface, DisplayData.Get(), TargetActor);
	}

	virtual FPCGTableVisualizerInfo GetTableVisualizerInfoWithDomain(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const override
	{
		UPCGParamData* Table = GetOrBuildTable(Data);
		if (!Table) { return {}; }
		const FPCGMetadataDomainID& Domain = DomainID == PCGMetadataDomainID::Elements ? PCGMetadataDomainID::Elements : PCGMetadataDomainID::Data;
		FPCGTableVisualizerInfo Info = PCGDataVisualizationHelpers::CreateDefaultMetadataColumnInfos(Table, Domain);
		// The attribute list keeps the table it is given alive, and the original data stays what the viewport shows.
		Info.Data = Table;
		return Info;
	}

	virtual FPCGMetadataDomainID GetDefaultDomainForInspection(const UPCGData* Data) const override
	{
		return Data ? PCGMetadataDomainID::Data : PCGMetadataDomainID::Invalid;
	}

	virtual TArray<FPCGMetadataDomainID> GetAllSupportedDomainsForInspection(const UPCGData* Data) const override
	{
		if (!Data) { return {}; }
		return { PCGMetadataDomainID::Data, PCGMetadataDomainID::Elements };
	}

	virtual FString GetDomainDisplayNameForInspection(const UPCGData* Data, const FPCGMetadataDomainID& DomainID) const override
	{
		return DomainID == PCGMetadataDomainID::Elements ? GetElementsDomainName() : FString(TEXT("Summary"));
	}

	virtual FPCGSetupSceneFunc GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const override
	{
		return [this, WeakData = TWeakObjectPtr<const UPCGData>(Data)](FPCGSceneSetupParams& InOutParams)
		{
			if (!InOutParams.Scene) { return; }
			const TSharedPtr<const DisplayType> Display = GetOrBuildDisplay(WeakData.Get());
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
			TStrongObjectPtr<UPCGDynamicMeshData> DisplayData(PCGUtilsDataDisplay::MakeDisplayData(Display->DisplayMesh));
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

protected:
	/** Builds what is shown for Data. Called at most once per data while it stays inspected. */
	virtual DisplayType BuildDisplayFor(const UPCGData* Data) const = 0;
	/** The Summary row in @Data, the family's rows in the element domain. */
	virtual UPCGParamData* MakeTableFor(const DisplayType& Display) const = 0;
	/** The attribute list's tab name for the element domain. */
	virtual FString GetElementsDomainName() const { return TEXT("Elements"); }

private:
	TSharedPtr<const DisplayType> GetOrBuildDisplay(const UPCGData* Data) const
	{
		if (!Data) { return nullptr; }
		if (!CachedDisplay || CachedData.Get() != Data)
		{
			CachedData = Data;
			CachedDisplay = MakeShared<const DisplayType>(BuildDisplayFor(Data));
			CachedTable.Reset();
		}
		return CachedDisplay;
	}

	UPCGParamData* GetOrBuildTable(const UPCGData* Data) const
	{
		const TSharedPtr<const DisplayType> Display = GetOrBuildDisplay(Data);
		if (!Display) { return nullptr; }
		if (!CachedTable) { CachedTable.Reset(MakeTableFor(*Display)); }
		return CachedTable.Get();
	}

	mutable TWeakObjectPtr<const UPCGData> CachedData;
	mutable TSharedPtr<const DisplayType> CachedDisplay;
	mutable TStrongObjectPtr<UPCGParamData> CachedTable;
};
