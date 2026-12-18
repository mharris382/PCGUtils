#include "Data/PCGBakeSettings.h"

#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"
#include "PCGUtilsCustomVersion.h"
#include "Settings/PCGUtilsSettings.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "PCGUtilsBakeSettings"

namespace PCGUtilsBakeSettingsPrivate
{
	FString NormalizeBakeFolder(const FString& Raw)
	{
		FString Folder = Raw.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/"));
		while (Folder.EndsWith(TEXT("/"))) Folder.LeftChopInline(1);
		if (!Folder.IsEmpty() && !Folder.StartsWith(TEXT("/"))) Folder = TEXT("/") + Folder;
		return Folder;
	}
}

bool FPCGUtilsBakeSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	// Only a package load has a saved version to read; duplication and undo carry the current values.
	if (Ar.IsLoading() && Ar.GetLinker() && Ar.CustomVer(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::BakeSettingsLocalFolderAndNoGroup)
	{
		// The defaults these settings were saved against. A value that was changed is in the file and replaces them.
		BakedAssetGroupLabel = TEXT("DefaultGroup");
		SaveFolderMode = EPCGUtilsBakeFolderMode::GlobalFolder;
	}
	return false;
}

FString FPCGUtilsBakeSettings::WithGroupLabel(const FString& Name) const
{
	return BakedAssetGroupLabel.IsEmpty() ? Name : BakedAssetGroupLabel + TEXT("_") + Name;
}

bool FPCGUtilsBakeSettings::ResolveSaveFolder(const AActor* LevelActor, FString& OutFolder, FText* OutNote) const
{
	using namespace PCGUtilsBakeSettingsPrivate;
	OutFolder.Reset();
	const UPCGUtilsSettings* Project = GetDefault<UPCGUtilsSettings>();
	if (SaveFolderMode == EPCGUtilsBakeFolderMode::LocalFolder)
	{
		const ULevel* Level = LevelActor ? LevelActor->GetLevel() : nullptr;
		const FString LevelPackage = Level ? Level->GetPackage()->GetName() : FString();
		const FString FolderName = Project->LocalGeneratedFolderName.TrimStartAndEnd();
		const bool bSavedLevel = !LevelPackage.IsEmpty() && !LevelPackage.StartsWith(TEXT("/Temp/")) && !LevelPackage.StartsWith(TEXT("/Engine/Transient"));
		if (bSavedLevel && !FolderName.IsEmpty())
		{
			OutFolder = NormalizeBakeFolder(FPackageName::GetLongPackagePath(LevelPackage) / FolderName);
			return true;
		}
		if (OutNote)
		{
			*OutNote = !LevelActor ? LOCTEXT("LocalNoActor", "Save Folder Mode is Local Folder but there is no actor to take a level from; the Global Folder is used.")
				: !bSavedLevel ? FText::Format(LOCTEXT("LocalUnsavedLevel", "Save Folder Mode is Local Folder but the level '{0}' has not been saved, so it has no folder; the Global Folder is used. Save the level to bake beside it."), FText::FromString(LevelPackage))
				: LOCTEXT("LocalNoFolderName", "Save Folder Mode is Local Folder but Project Settings > PCGKitchen > Local Generated Folder Name is empty; the Global Folder is used.");
		}
	}
	OutFolder = NormalizeBakeFolder(BakedAssetSavePath.Path);
	if (OutFolder.IsEmpty())
	{
		OutFolder = NormalizeBakeFolder(Project->DefaultAssetSavePath.Path);
	}
	if (OutFolder.IsEmpty())
	{
		if (OutNote)
		{
			*OutNote = LOCTEXT("NoGlobalFolder", "Baked Asset Save Path is empty and Project Settings > PCGKitchen > Default Asset Save Path is empty; expected a long package folder such as /Game/Baked.");
		}
		return false;
	}
	return true;
}


bool FPCGUtilsBakeSettings::IsValidSavePath() const
{
	return !BakedAssetSaveName.IsEmpty();
}

FSoftObjectPath FPCGUtilsBakeSettings::GetBakedAssetSoftPath() const
{
	return BakedAssetSavePath.Path + "\\" + GetBakeAssetSaveName() ;
}

FSoftObjectPath FPCGUtilsBakeSettings::GetBakedAssetObjectPath(const FString& NameSuffix) const
{
	FString Directory = BakedAssetSavePath.Path.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/"));
	while (Directory.EndsWith(TEXT("/")))
	{
		Directory.LeftChopInline(1);
	}
	if (BakedAssetSaveName.IsEmpty() || Directory.IsEmpty())
	{
		return FSoftObjectPath();
	}
	if (!Directory.StartsWith(TEXT("/")))
	{
		Directory = TEXT("/") + Directory;
	}

	const FString AssetName = BakedAssetSaveName + NameSuffix;
	return FSoftObjectPath(FString::Printf(TEXT("%s/%s.%s"), *Directory, *AssetName, *AssetName));
}

#undef LOCTEXT_NAMESPACE
