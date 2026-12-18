// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "OverrideGraphs.h"
#include "UObject/ObjectMacros.h"

#include "PCGBakeSettings.generated.h"

class AActor;

/** Which folder baked assets are saved in. */
UENUM(BlueprintType)
enum class EPCGUtilsBakeFolderMode : uint8
{
	/**
	 * A folder beside the level the actor is in, as Modeling Mode saves the meshes it creates: {level's folder}/_Generated.
	 * The folder's name is Project Settings > PCGKitchen > Local Generated Folder Name. An unsaved level has no folder, so
	 * the Global Folder is used for it.
	 */
	LocalFolder,
	/** Baked Asset Save Path, or Project Settings > PCGKitchen > Default Asset Save Path when that is empty. */
	GlobalFolder
};

USTRUCT(BlueprintType)
struct PCGKITCHEN_API FPCGUtilsBakeSettings
{
	GENERATED_BODY()
	
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "PCG|Bake")
	FString BakedAssetSaveName;

	/** Where baked assets go: a _Generated folder beside the level (Local Folder), or one folder for the project (Global Folder). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "PCG|Bake")
	EPCGUtilsBakeFolderMode SaveFolderMode = EPCGUtilsBakeFolderMode::LocalFolder;

	/** Global Folder only: output path for baked static mesh and data assets. Empty uses Project Settings > PCGKitchen > Default Asset Save Path. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "PCG|Bake", meta = (ContentDir, EditCondition = "SaveFolderMode == EPCGUtilsBakeFolderMode::GlobalFolder"))
	FDirectoryPath BakedAssetSavePath;

	/** Optional. When set, it starts the save name: {Group Label}_{name}. Empty (the default) adds nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "PCG|Bake")
	FString BakedAssetGroupLabel;
    
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG|Bake")
	FPCGOverrideGraph PreBakeGraph;
    
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PCG|Bake")
	FPCGOverrideGraph PostBakeGraph;
	
	bool IsValidSavePath() const;
	
	FString GetBakeAssetSaveName() const { return WithGroupLabel(BakedAssetSaveName); }
	FSoftObjectPath GetBakedAssetSoftPath() const;

	/** {Group Label}_{Name}, or Name alone when the label is empty. */
	FString WithGroupLabel(const FString& Name) const;

	/**
	 * The folder baked assets go in, as a long package path without a trailing slash (/Game/Maps/_Generated).
	 * LevelActor is the actor whose level Local Folder is beside; null, or an actor in an unsaved level, uses the
	 * Global Folder, and OutNote (if given) then says why. Returns false, with OutNote set, when no folder can be
	 * resolved: Global Folder with Baked Asset Save Path and the project's Default Asset Save Path both empty.
	 */
	bool ResolveSaveFolder(const AActor* LevelActor, FString& OutFolder, FText* OutNote = nullptr) const;

	/** Keeps Bake Settings saved before FPCGUtilsCustomVersion::BakeSettingsLocalFolderAndNoGroup as they were. Always returns false: the properties are saved as usual. */
	bool Serialize(FArchive& Ar);

	/**
	 * Object path of a baked asset: {BakedAssetSavePath}/{BakedAssetSaveName}{NameSuffix}. This matches what the bake
	 * subgraphs write, where BakedAssetSaveName already carries the group label. Backslashes and a trailing slash in
	 * the save path are tolerated. Returns a null path when the save name or the save path is empty.
	 */
	FSoftObjectPath GetBakedAssetObjectPath(const FString& NameSuffix = FString()) const;
};

template<>
struct TStructOpsTypeTraits<FPCGUtilsBakeSettings> : public TStructOpsTypeTraitsBase2<FPCGUtilsBakeSettings>
{
	enum { WithSerializer = true };
};

