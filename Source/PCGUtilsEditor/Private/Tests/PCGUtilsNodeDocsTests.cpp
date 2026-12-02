// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Customizations/PCGUtilsNodeDocs.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "PCGSettings.h"
#include "UObject/UObjectIterator.h"

/**
 * Every PCGUtils node must resolve to a documentation page that exists in the repository, so the
 * Node Documentation button never opens a dead link.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsNodeDocsLinksTest,
	"PCGUtils.NodeDocs.EveryNodeLinksToAnExistingPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGUtilsNodeDocsLinksTest::RunTest(const FString& Parameters)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("PCGUtils"));
	if (!TestTrue(TEXT("PCGUtils plugin is found"), Plugin.IsValid()))
	{
		return false;
	}
	const FString PluginDir = Plugin->GetBaseDir();

	int32 NumNodes = 0;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (!PCGUtilsNodeDocs::IsPCGUtilsNode(Class) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			continue;
		}
		++NumNodes;

		const FString URL = PCGUtilsNodeDocs::GetDocumentationURL(Class);
		TestTrue(FString::Printf(TEXT("%s has a documentation address, got '%s'"), *Class->GetName(), *URL),
			URL.StartsWith(TEXT("https://")));
		TestFalse(FString::Printf(TEXT("%s documentation address '%s' contains no spaces"), *Class->GetName(), *URL),
			URL.Contains(TEXT(" ")));

		// Interop nodes live in another repository; only pages of this plugin can be checked on disk.
		if (Class->GetOutermost()->GetName().StartsWith(TEXT("/Script/PCGUtilsPCGEx")))
		{
			continue;
		}

		const FString Path = PCGUtilsNodeDocs::GetDocumentationPath(Class);
		const FString FilePath = FPaths::Combine(PluginDir, Path);
		TestTrue(FString::Printf(TEXT("%s documentation page '%s' exists in the plugin"), *Class->GetName(), *Path),
			IFileManager::Get().FileExists(*FilePath));
	}

	TestTrue(TEXT("Found PCGUtils nodes to check"), NumNodes > 0);

	TestTrue(TEXT("A class outside PCGUtils gets no documentation address"),
		PCGUtilsNodeDocs::GetDocumentationURL(UPCGSettings::StaticClass()).IsEmpty());
	return true;
}

#endif
