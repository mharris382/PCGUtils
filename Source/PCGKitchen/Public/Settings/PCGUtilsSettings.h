// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "PCGComponent.h"
#include "Data/PCGBakeSettings.h"
#include "Engine/DeveloperSettings.h"
#include "PCGUtilsSettings.generated.h"




/**
 * 
 */
UCLASS(Config=Game, DefaultConfig, meta=(DisplayName="PCGKitchen"))
class PCGKITCHEN_API UPCGUtilsSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	
	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults", meta = (ToolTip = "Default Save Path where PCGActors will save assets"))
	FDirectoryPath DefaultAssetSavePath = FDirectoryPath(TEXT("/Game/_Generated"));

	/** Name of the folder made beside a level for baked assets when Bake Settings use Save Folder Mode: Local Folder. */
	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults")
	FString LocalGeneratedFolderName = TEXT("_Generated");

	/** Save Folder Mode a new PCG Actor's Bake Settings start with. Local Folder bakes beside the level, as Modeling Mode does; Global Folder uses Default Asset Save Path. */
	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults")
	EPCGUtilsBakeFolderMode DefaultBakeFolderMode = EPCGUtilsBakeFolderMode::LocalFolder;
	
	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults", meta = (ToolTip = "Default GenerationTrigger for the PCGActor's PCG Component"))
	EPCGComponentGenerationTrigger DefaultGenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;

	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults", meta = (ToolTip = "Default Behavior for the PCGActor's PCG Component"))
	bool bRegenerateInEditorByDefault = true;

	UPROPERTY(Config, EditAnywhere, Category="PCG Actor Defaults", meta = (ToolTip = "Default Behavior for the PCGActor's PCG Component"))
	bool bGenerateOnDropByDefault = true;
	
	UPROPERTY(Config, EditAnywhere, Category = "PCG Actor Defaults|RuntimeGeneration", meta = (ToolTip = "override default generation radii for the PCGActor's PCG Component"))
	bool bOverrideGenerationRadiiByDefault = false;

	UPROPERTY(Config, EditAnywhere, Category = "PCG Actor Defaults|RuntimeGeneration", meta = (EditCondition = "bOverrideGenerationRadiiByDefault", ToolTip = "PCGActor's PCG Component default generation radii"))
	FPCGRuntimeGenerationRadii DefaultGenerationRadii;
	
	UPROPERTY(Config,	EditAnywhere,Category = "PCG Editor",	meta = (DisplayName = "Disable PCG Editor Cache on Startup",ToolTip = "Automatically disables pcg.cache.editor.enabled when PCGUtils loads."))
	bool bAutoDisablePCGEditorCache = false;
	
	UPROPERTY(Config,	EditAnywhere,Category = "PCG Editor",	meta = (ToolTip = "If true, pcg util components that trigger automatic regeneration in the editor will only be able to regenerate if a PCGComponentProvider is implemented by the actor or a component on the actor.  Otherwise the first PCGComponent found will be used if no provider is located "))
	bool bRequirePCGComponentProviderForAutoRegeneration = false;	

	UPROPERTY(Config, EditAnywhere, Category="Data Cache", meta=(ContentDir, LongPackageName, ToolTip="Content folder used for PCG data cache assets intended to be cooked and loaded at runtime."))
	FDirectoryPath RuntimeCacheFolder = FDirectoryPath(TEXT("/Game/PCGUtils/DataCache/Runtime"));

	UPROPERTY(Config, EditAnywhere, Category="Data Cache", meta=(ContentDir, LongPackageName, ToolTip="Content folder used for editor-only or offline PCG data cache assets."))
	FDirectoryPath OfflineCacheFolder = FDirectoryPath(TEXT("/Game/PCGUtils/DataCache/Offline"));
	
	virtual FName GetCategoryName() const override { return FName("Plugins"); }
};
