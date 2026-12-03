// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

/**
 * The authoring modules (PCGUtilsComponents, PCGUtilsModifiers) must stay removable. These tests read the plugin's
 * Source folder from disk; an installed plugin without source skips them.
 */
namespace PCGUtilsAuthoringBoundaryTests
{
	const TCHAR* const AuthoringModules[] = {TEXT("PCGUtilsComponents"), TEXT("PCGUtilsModifiers")};

	/** PCG element modules that must never depend on the authoring modules. */
	const TCHAR* const ElementModules[] = {
		TEXT("PCGUtils"), TEXT("PCGUtilsCore"), TEXT("PCGUtilsDynMesh"), TEXT("PCGUtilsPainter"),
		TEXT("PCGUtilsSelectors"), TEXT("PCGUtilsVoxel"), TEXT("PCGUtilsFracture"), TEXT("PCGUtilsTextures"),
		TEXT("PCGUtilsTexturesShaders"), TEXT("PCGUtilsDataCache"), TEXT("PCGUtilsNiagara")};

	/** The one folder of PCGUtilsEditor allowed to include authoring headers, relative to the editor module. */
	const TCHAR* const ComponentsEditorFolder = TEXT("Private/ComponentsEditor/");

	/** The plugin's Source folder, or empty when the plugin ships without source. */
	FString FindSourceDir()
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("PCGUtils"));
		if (!Plugin.IsValid())
		{
			return FString();
		}
		const FString SourceDir = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"));
		return IFileManager::Get().DirectoryExists(*FPaths::Combine(SourceDir, TEXT("PCGUtilsEditor"))) ? SourceDir : FString();
	}

	/** Removes // and block comments so a module named in a comment is not read as a dependency. */
	FString StripComments(const FString& Text)
	{
		FString Result;
		Result.Reserve(Text.Len());
		bool bInString = false;
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			const TCHAR Char = Text[Index];
			const TCHAR Next = Index + 1 < Text.Len() ? Text[Index + 1] : TEXT('\0');
			if (!bInString && Char == TEXT('/') && Next == TEXT('/'))
			{
				while (Index < Text.Len() && Text[Index] != TEXT('\n'))
				{
					++Index;
				}
				Result.AppendChar(TEXT('\n'));
				continue;
			}
			if (!bInString && Char == TEXT('/') && Next == TEXT('*'))
			{
				Index += 2;
				while (Index + 1 < Text.Len() && !(Text[Index] == TEXT('*') && Text[Index + 1] == TEXT('/')))
				{
					++Index;
				}
				++Index;
				continue;
			}
			if (Char == TEXT('"'))
			{
				bInString = !bInString;
			}
			Result.AppendChar(Char);
		}
		return Result;
	}

	/** Every file under Dir with one of the extensions, as paths relative to Dir with forward slashes. */
	TArray<FString> FindFilesRelative(const FString& Dir, const TArray<FString>& Extensions)
	{
		TArray<FString> Found;
		IFileManager::Get().FindFilesRecursive(Found, *Dir, TEXT("*.*"), /*Files=*/true, /*Directories=*/false);
		TArray<FString> Result;
		for (FString& Path : Found)
		{
			if (!Extensions.Contains(FPaths::GetExtension(Path)))
			{
				continue;
			}
			FPaths::NormalizeFilename(Path);
			FString Relative = Path;
			FString Base = Dir;
			FPaths::NormalizeDirectoryName(Base);
			if (Relative.StartsWith(Base + TEXT("/")))
			{
				Relative.RightChopInline(Base.Len() + 1);
			}
			Result.Add(Relative);
		}
		return Result;
	}

	/**
	 * The include spellings that resolve to a header of the authoring modules: the path relative to Public/ or
	 * Private/ (what #include "Components/PCGSplineComponent.h" uses), and the bare file name when no other
	 * PCGUtils module has a header of that name.
	 */
	TSet<FString> CollectAuthoringIncludes(const FString& SourceDir)
	{
		TSet<FString> Relative;
		TMap<FString, int32> AuthoringNames;
		for (const TCHAR* Module : AuthoringModules)
		{
			for (const TCHAR* Root : {TEXT("Public"), TEXT("Private")})
			{
				for (const FString& Header : FindFilesRelative(FPaths::Combine(SourceDir, Module, Root), {TEXT("h")}))
				{
					Relative.Add(Header);
					AuthoringNames.FindOrAdd(FPaths::GetCleanFilename(Header))++;
				}
			}
		}

		// A bare name only counts when no other module of the plugin has a header with that name.
		TSet<FString> OtherNames;
		TArray<FString> ModuleDirs;
		IFileManager::Get().FindFiles(ModuleDirs, *FPaths::Combine(SourceDir, TEXT("*")), /*Files=*/false, /*Directories=*/true);
		for (const FString& ModuleDir : ModuleDirs)
		{
			if (ModuleDir == AuthoringModules[0] || ModuleDir == AuthoringModules[1])
			{
				continue;
			}
			for (const FString& Header : FindFilesRelative(FPaths::Combine(SourceDir, ModuleDir), {TEXT("h")}))
			{
				OtherNames.Add(FPaths::GetCleanFilename(Header));
			}
		}

		TSet<FString> Result = Relative;
		for (const TPair<FString, int32>& Pair : AuthoringNames)
		{
			if (!OtherNames.Contains(Pair.Key))
			{
				Result.Add(Pair.Key);
			}
		}
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsAuthoringBoundaryTest,
	"PCGUtils.Modules.AuthoringBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGUtilsAuthoringBoundaryTest::RunTest(const FString& Parameters)
{
	using namespace PCGUtilsAuthoringBoundaryTests;

	const FString SourceDir = FindSourceDir();
	if (SourceDir.IsEmpty())
	{
		AddInfo(TEXT("PCGUtils source is not present (installed plugin); the authoring boundary is not checked."));
		return true;
	}

	// (a) No element module names an authoring module in its Build.cs.
	int32 NumBuildFiles = 0;
	for (const TCHAR* Module : ElementModules)
	{
		const FString BuildFile = FPaths::Combine(SourceDir, Module, FString(Module) + TEXT(".Build.cs"));
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *BuildFile))
		{
			AddError(FString::Printf(TEXT("Build file of element module %s not found at '%s'."), Module, *BuildFile));
			continue;
		}
		++NumBuildFiles;
		const FString Code = StripComments(Text);
		for (const TCHAR* Authoring : AuthoringModules)
		{
			const FString Quoted = FString::Printf(TEXT("\"%s\""), Authoring);
			TestFalse(FString::Printf(TEXT("%s.Build.cs names %s; element modules must not depend on the authoring modules"),
				Module, Authoring), Code.Contains(Quoted, ESearchCase::CaseSensitive));
		}
	}
	TestEqual(TEXT("Every element module's Build.cs was read"), NumBuildFiles, static_cast<int32>(UE_ARRAY_COUNT(ElementModules)));

	// (b) Outside Private/ComponentsEditor, no PCGUtilsEditor file includes an authoring header.
	const TSet<FString> AuthoringIncludes = CollectAuthoringIncludes(SourceDir);
	TestTrue(TEXT("Found the authoring modules' headers"), AuthoringIncludes.Contains(TEXT("Components/PCGSplineComponent.h"))
		&& AuthoringIncludes.Contains(TEXT("Modifiers/PCGUtilsModifierStack.h")));

	const FString EditorDir = FPaths::Combine(SourceDir, TEXT("PCGUtilsEditor"));
	const FRegexPattern IncludePattern(TEXT("^\\s*#\\s*include\\s*[\"<]([^\">]+)[\">]"));
	int32 NumEditorFiles = 0;
	for (const FString& File : FindFilesRelative(EditorDir, {TEXT("h"), TEXT("cpp"), TEXT("inl")}))
	{
		if (File.StartsWith(ComponentsEditorFolder))
		{
			continue;
		}
		++NumEditorFiles;
		TArray<FString> Lines;
		FFileHelper::LoadFileToStringArray(Lines, *FPaths::Combine(EditorDir, File));
		for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
		{
			FRegexMatcher Matcher(IncludePattern, Lines[LineIndex]);
			if (!Matcher.FindNext())
			{
				continue;
			}
			FString Included = Matcher.GetCaptureGroup(1);
			FPaths::NormalizeFilename(Included);
			TestFalse(FString::Printf(TEXT("PCGUtilsEditor/%s:%d includes '%s' from an authoring module; only %s may"),
				*File, LineIndex + 1, *Included, ComponentsEditorFolder), AuthoringIncludes.Contains(Included));
		}
	}
	TestTrue(TEXT("Scanned PCGUtilsEditor source files"), NumEditorFiles > 0);
	return true;
}

/**
 * Every reflected type of the authoring modules that moved out of PCGUtils or PCGUtilsDynMesh has a Core Redirect
 * from its old script path, so saved graphs, Blueprints and levels still find it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsAuthoringRedirectsTest,
	"PCGUtils.Modules.AuthoringRedirects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGUtilsAuthoringRedirectsTest::RunTest(const FString& Parameters)
{
	// Types that were created in the authoring modules and so have no old path. Add new types here.
	static const TSet<FString> BornInAuthoringModules = {TEXT("PCGUtilsComponentHelpers")};
	static const TCHAR* const OldPackages[] = {TEXT("/Script/PCGUtils"), TEXT("/Script/PCGUtilsDynMesh")};

	auto CheckType = [this](const UField* Type, const ECoreRedirectFlags Flags)
	{
		const FString NewPath = Type->GetPathName();
		int32 NumRedirects = 0;
		for (const TCHAR* OldPackage : OldPackages)
		{
			const FCoreRedirectObjectName Old(FString::Printf(TEXT("%s.%s"), OldPackage, *Type->GetName()));
			const FCoreRedirectObjectName Redirected = FCoreRedirects::GetRedirectedName(Flags, Old);
			if (Redirected != Old)
			{
				++NumRedirects;
				TestEqual(FString::Printf(TEXT("%s redirects to %s"), *Old.ToString(), *NewPath), Redirected.ToString(), NewPath);
			}
		}
		TestEqual(FString::Printf(TEXT("%s has exactly one redirect from its old module"), *NewPath), NumRedirects, 1);
	};

	int32 NumTypes = 0;
	for (const TCHAR* Package : {TEXT("/Script/PCGUtilsComponents"), TEXT("/Script/PCGUtilsModifiers")})
	{
		const UPackage* ScriptPackage = FindPackage(nullptr, Package);
		if (!TestNotNull(FString::Printf(TEXT("%s is loaded"), Package), ScriptPackage))
		{
			continue;
		}
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (It->GetOutermost() == ScriptPackage && !BornInAuthoringModules.Contains(It->GetName())
				&& !It->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				++NumTypes;
				CheckType(*It, ECoreRedirectFlags::Type_Class);
			}
		}
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			if (It->GetOutermost() == ScriptPackage && !BornInAuthoringModules.Contains(It->GetName()))
			{
				++NumTypes;
				CheckType(*It, ECoreRedirectFlags::Type_Struct);
			}
		}
		for (TObjectIterator<UEnum> It; It; ++It)
		{
			if (It->GetOutermost() == ScriptPackage && !BornInAuthoringModules.Contains(It->GetName()))
			{
				++NumTypes;
				CheckType(*It, ECoreRedirectFlags::Type_Enum);
			}
		}
	}
	TestTrue(FString::Printf(TEXT("Found the moved types (%d)"), NumTypes), NumTypes >= 42);

	// Blueprint calls to the bounds helpers that moved off UPCGUtilsHelpers.
	for (const TCHAR* Function : {TEXT("ComputePathBoundingBox"), TEXT("ComputeActorPCGBoundingBox"), TEXT("ComputePCGComponentBounds")})
	{
		const FCoreRedirectObjectName Old(FString::Printf(TEXT("/Script/PCGUtils.PCGUtilsHelpers.%s"), Function));
		const FCoreRedirectObjectName New = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Function, Old);
		const FCoreRedirectObjectName Expected(FString::Printf(TEXT("/Script/PCGUtilsComponents.PCGUtilsComponentHelpers.%s"), Function));
		TestTrue(FString::Printf(TEXT("%s redirects to %s (got %s)"), *Old.ToString(), *Expected.ToString(), *New.ToString()),
			New == Expected);
		const UClass* Helpers = FindObject<UClass>(nullptr, TEXT("/Script/PCGUtilsComponents.PCGUtilsComponentHelpers"));
		TestTrue(FString::Printf(TEXT("UPCGUtilsComponentHelpers::%s exists"), Function),
			Helpers && Helpers->FindFunctionByName(Function) != nullptr);
	}
	return true;
}

#endif
