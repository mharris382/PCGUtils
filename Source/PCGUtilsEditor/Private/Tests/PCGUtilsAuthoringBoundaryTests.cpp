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
	// 41 since the 2026-12-10 cleanup moved EPCGUtilsModifierAxis on to PCGUtilsCore.EPCGUtilsAxis (checked below).
	TestTrue(FString::Printf(TEXT("Found the moved types (%d)"), NumTypes), NumTypes >= 41);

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

	// The pre-release type cleanup (2026-12-10): every moved, merged or renamed type redirects from each old script path
	// to a type that exists, and every old enum value name a saved graph can hold resolves to the intended new value.
	{
		struct FTypeRedirect
		{
			ECoreRedirectFlags Flags;
			const TCHAR* Old;
			const TCHAR* New;
		};
		const ECoreRedirectFlags E = ECoreRedirectFlags::Type_Enum;
		const ECoreRedirectFlags S = ECoreRedirectFlags::Type_Struct;
		const FTypeRedirect TypeRedirects[] = {
			// (A) Fitting details moved to PCGUtilsCore.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsAxisOrder"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxisOrder")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsMakeRotAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsMakeRotAxis")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsPlaneTransformMode"), TEXT("/Script/PCGUtilsCore.EPCGUtilsPlaneTransformMode")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsFitMode"), TEXT("/Script/PCGUtilsCore.EPCGUtilsFitMode")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsScaleToFit"), TEXT("/Script/PCGUtilsCore.EPCGUtilsScaleToFit")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsJustifyFrom"), TEXT("/Script/PCGUtilsCore.EPCGUtilsJustifyFrom")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsJustifyTo"), TEXT("/Script/PCGUtilsCore.EPCGUtilsJustifyTo")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsFittingOrientation"), TEXT("/Script/PCGUtilsCore.PCGUtilsFittingOrientation")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsScaleToFitDetails"), TEXT("/Script/PCGUtilsCore.PCGUtilsScaleToFitDetails")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsSingleJustifyDetails"), TEXT("/Script/PCGUtilsCore.PCGUtilsSingleJustifyDetails")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsJustificationDetails"), TEXT("/Script/PCGUtilsCore.PCGUtilsJustificationDetails")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsFittingDetails"), TEXT("/Script/PCGUtilsCore.PCGUtilsFittingDetails")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsBoundsRelativeTransformDetails"), TEXT("/Script/PCGUtilsCore.PCGUtilsBoundsRelativeTransformDetails")},
			// (B) Comparison vocabulary.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshDistanceComparison"), TEXT("/Script/PCGUtilsCore.EPCGUtilsComparison")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshAngularDomain"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAngularDomain")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshInputValueType"), TEXT("/Script/PCGUtilsCore.EPCGUtilsPointInputValueType")},
			{S, TEXT("/Script/PCGUtilsDynMesh.PCGUtilsDynMeshDotComparison"), TEXT("/Script/PCGUtilsCore.PCGUtilsDotComparison")},
			// (C) Attribute inheritance.
			{E, TEXT("/Script/PCGUtils.EPCGUtilsPathOffsetInheritance"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGDynMeshPlanarBooleanInheritance"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshRoutePathInheritance"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance")},
			// (D) DynMesh space.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGDynMeshDirectionSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGDynMeshSelfOcclusionDirectionSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshDisplaceSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshProjectionSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			{E, TEXT("/Script/PCGUtilsPainter.EPCGUtilsDynMeshPainterCoordinateSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshPainterCoordinateSpace"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace")},
			// (E) Voxel space.
			{E, TEXT("/Script/PCGUtilsVoxel.EPCGVoxelDirectionSpace"), TEXT("/Script/PCGUtilsVoxel.EPCGVoxelSpace")},
			{E, TEXT("/Script/PCGUtilsVoxel.EPCGVoxelTransformSpace"), TEXT("/Script/PCGUtilsVoxel.EPCGVoxelSpace")},
			// (F) Selection element type.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshProcessSelectionEvaluationDomain"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGDynMeshBoundsSelectionElementType"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType")},
			// (G) Axis.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshDisplaceAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshExtrudeAlongPathAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshProjectionAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			{E, TEXT("/Script/PCGUtilsModifiers.EPCGUtilsModifierAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			{E, TEXT("/Script/PCGUtils.EPCGUtilsModifierAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			{E, TEXT("/Script/PCGUtilsVoxel.EPCGVoxelSliceAxis"), TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis")},
			// (H) Path closed mode.
			{E, TEXT("/Script/PCGUtils.EPCGUtilsPathClosedMode"), TEXT("/Script/PCGUtilsCore.EPCGUtilsPathClosedMode")},
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsLoftClosure"), TEXT("/Script/PCGUtilsCore.EPCGUtilsPathClosedMode")},
			// (I) Metadata domain.
			{E, TEXT("/Script/PCGUtils.EPCGMetadataDomainTarget"), TEXT("/Script/PCGUtilsCore.EPCGUtilsMetadataDomain")},
			{E, TEXT("/Script/PCGUtils.EPCGUtilsPointMetadataDomain"), TEXT("/Script/PCGUtilsCore.EPCGUtilsMetadataDomain")},
			// (J) Sphere topology.
			{E, TEXT("/Script/PCGUtilsDynMesh.EPCGCreatePrimitiveSphereTopology"), TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsSphereTopology")},
			// (K) Legacy Apply Points To Dynamic Mesh types.
			{E, TEXT("/Script/PCGUtils.EApplyPointsVertexColorMode"), TEXT("/Script/PCGUtils.EPCGUtilsApplyPointsVertexColorMode")},
			{S, TEXT("/Script/PCGUtils.ApplyPointsVertexColorComponentMapping"), TEXT("/Script/PCGUtils.PCGUtilsApplyPointsVertexColorComponentMapping")},
			{S, TEXT("/Script/PCGUtils.ApplyPointsUVChannelMapping"), TEXT("/Script/PCGUtils.PCGUtilsApplyPointsUVChannelMapping")},
		};
		for (const FTypeRedirect& Redirect : TypeRedirects)
		{
			const FCoreRedirectObjectName Redirected = FCoreRedirects::GetRedirectedName(Redirect.Flags, FCoreRedirectObjectName(Redirect.Old));
			TestEqual(FString::Printf(TEXT("%s redirects to %s"), Redirect.Old, Redirect.New), Redirected.ToString(), FString(Redirect.New));
			const UObject* NewType = Redirect.Flags == E
				? static_cast<const UObject*>(FindObject<UEnum>(nullptr, Redirect.New))
				: static_cast<const UObject*>(FindObject<UScriptStruct>(nullptr, Redirect.New));
			TestNotNull(FString::Printf(TEXT("%s exists"), Redirect.New), NewType);
		}

		// Every old enum value name (as a saved enum property stores it) loads as the intended value of the new enum.
		struct FValueCase
		{
			const TCHAR* NewEnum;
			const TCHAR* OldValue;
			const TCHAR* NewValue;
		};
		const FValueCase ValueCases[] = {
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsComparison"), TEXT("EPCGUtilsDynMeshDistanceComparison::NearlyNotEqual"), TEXT("NearlyNotEqual")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAngularDomain"), TEXT("EPCGUtilsDynMeshAngularDomain::Degrees"), TEXT("Degrees")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsPointInputValueType"), TEXT("EPCGUtilsDynMeshInputValueType::Constant"), TEXT("Constant")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsPointInputValueType"), TEXT("EPCGUtilsDynMeshInputValueType::Attribute"), TEXT("Attribute")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsPathOffsetInheritance::Interpolate"), TEXT("Interpolate")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsPathOffsetInheritance::Nearest"), TEXT("Nearest")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsPathOffsetInheritance::None"), TEXT("None")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGDynMeshPlanarBooleanInheritance::Nearest"), TEXT("Nearest")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGDynMeshPlanarBooleanInheritance::None"), TEXT("None")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsDynMeshRoutePathInheritance::Interpolate"), TEXT("Interpolate")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsDynMeshRoutePathInheritance::NearestSourcePoint"), TEXT("Nearest")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAttributeInheritance"), TEXT("EPCGUtilsDynMeshRoutePathInheritance::None"), TEXT("None")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGDynMeshDirectionSpace::MeshLocal"), TEXT("MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGDynMeshDirectionSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGDynMeshSelfOcclusionDirectionSpace::MeshLocal"), TEXT("MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGDynMeshSelfOcclusionDirectionSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshDisplaceSpace::Mesh"), TEXT("MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshDisplaceSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshProjectionSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshProjectionSpace::Mesh"), TEXT("MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshPainterCoordinateSpace::Local"), TEXT("MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSpace"), TEXT("EPCGUtilsDynMeshPainterCoordinateSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsVoxel.EPCGVoxelSpace"), TEXT("EPCGVoxelDirectionSpace::Grid"), TEXT("Grid")},
			{TEXT("/Script/PCGUtilsVoxel.EPCGVoxelSpace"), TEXT("EPCGVoxelTransformSpace::World"), TEXT("World")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType"), TEXT("EPCGUtilsDynMeshProcessSelectionEvaluationDomain::Edge"), TEXT("Edge")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType"), TEXT("EPCGDynMeshBoundsSelectionElementType::Vertex"), TEXT("Vertex")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType"), TEXT("EPCGDynMeshBoundsSelectionElementType::Edge"), TEXT("Edge")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionElementType"), TEXT("EPCGDynMeshBoundsSelectionElementType::Triangle"), TEXT("Triangle")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis"), TEXT("EPCGUtilsDynMeshProjectionAxis::X"), TEXT("X")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis"), TEXT("EPCGUtilsModifierAxis::Y"), TEXT("Y")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsAxis"), TEXT("EPCGVoxelSliceAxis::Z"), TEXT("Z")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsPathClosedMode"), TEXT("EPCGUtilsLoftClosure::FromAttribute"), TEXT("FromAttribute")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsPathClosedMode"), TEXT("EPCGUtilsLoftClosure::Closed"), TEXT("Closed")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsMetadataDomain"), TEXT("EPCGMetadataDomainTarget::Any"), TEXT("Any")},
			{TEXT("/Script/PCGUtilsCore.EPCGUtilsMetadataDomain"), TEXT("EPCGUtilsPointMetadataDomain::Elements"), TEXT("Elements")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsSphereTopology"), TEXT("EPCGCreatePrimitiveSphereTopology::Box"), TEXT("Box")},
			{TEXT("/Script/PCGUtils.EPCGUtilsApplyPointsVertexColorMode"), TEXT("EApplyPointsVertexColorMode::ComponentWise"), TEXT("ComponentWise")},
		};
		for (const FValueCase& Case : ValueCases)
		{
			const UEnum* Enum = FindObject<UEnum>(nullptr, Case.NewEnum);
			if (!TestNotNull(FString::Printf(TEXT("%s exists"), Case.NewEnum), Enum))
			{
				continue;
			}
			const int64 Expected = Enum->GetValueByNameString(Case.NewValue);
			TestNotEqual(FString::Printf(TEXT("%s has a value %s"), Case.NewEnum, Case.NewValue), Expected, static_cast<int64>(INDEX_NONE));
			TestEqual(FString::Printf(TEXT("Saved '%s' loads as %s"), Case.OldValue, Case.NewValue),
				Enum->GetValueByNameString(Case.OldValue), Expected);
		}

		// The value renames are recorded on the redirect from the old enum.
		struct FValueRedirect
		{
			const TCHAR* OldEnum;
			const TCHAR* OldValue;
			const TCHAR* NewValue;
		};
		const FValueRedirect ValueRedirects[] = {
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshRoutePathInheritance"), TEXT("EPCGUtilsDynMeshRoutePathInheritance::NearestSourcePoint"), TEXT("EPCGUtilsAttributeInheritance::Nearest")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshDisplaceSpace"), TEXT("EPCGUtilsDynMeshDisplaceSpace::Mesh"), TEXT("EPCGUtilsDynMeshSpace::MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshProjectionSpace"), TEXT("EPCGUtilsDynMeshProjectionSpace::Mesh"), TEXT("EPCGUtilsDynMeshSpace::MeshLocal")},
			{TEXT("/Script/PCGUtilsPainter.EPCGUtilsDynMeshPainterCoordinateSpace"), TEXT("EPCGUtilsDynMeshPainterCoordinateSpace::Local"), TEXT("EPCGUtilsDynMeshSpace::MeshLocal")},
			{TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshPainterCoordinateSpace"), TEXT("EPCGUtilsDynMeshPainterCoordinateSpace::Local"), TEXT("EPCGUtilsDynMeshSpace::MeshLocal")},
		};
		for (const FValueRedirect& Redirect : ValueRedirects)
		{
			const TMap<FString, FString>* Values = FCoreRedirects::GetValueRedirects(E, FCoreRedirectObjectName(Redirect.OldEnum));
			if (TestNotNull(FString::Printf(TEXT("%s has value redirects"), Redirect.OldEnum), Values))
			{
				const FString* NewValue = Values->Find(Redirect.OldValue);
				TestTrue(FString::Printf(TEXT("%s -> %s (got %s)"), Redirect.OldValue, Redirect.NewValue, NewValue ? **NewValue : TEXT("nothing")),
					NewValue && *NewValue == Redirect.NewValue);
			}
		}

		// The old Assign Material node is gone; saved nodes load as DynMesh | Set Material, which took over its two options.
		TestNull(TEXT("The old Assign Material class no longer exists"),
			FindObject<UClass>(nullptr, TEXT("/Script/PCGUtils.PCGAssignMaterialToDynMeshSettings")));
		TestEqual(TEXT("Assign Material redirects to DynMesh | Set Material"),
			FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class,
				FCoreRedirectObjectName(TEXT("/Script/PCGUtils.PCGAssignMaterialToDynMeshSettings"))).ToString(),
			FString(TEXT("/Script/PCGUtilsDynMesh.PCGMaterialSettings")));
		if (const UClass* SetMaterial = FindObject<UClass>(nullptr, TEXT("/Script/PCGUtilsDynMesh.PCGMaterialSettings")))
		{
			for (const TCHAR* Name : { TEXT("Material"), TEXT("MaterialSlot"), TEXT("bAssignToAllTriangles") })
			{
				TestNotNull(FString::Printf(TEXT("DynMesh | Set Material has the old node's %s"), Name),
					FindFProperty<FProperty>(SetMaterial, Name));
			}
		}
		else
		{
			AddError(TEXT("/Script/PCGUtilsDynMesh.PCGMaterialSettings was not found"));
		}

		// (K) The legacy Apply Points To Dynamic Mesh node is kept (saved graphs still use it) but hidden from the palette.
		const UClass* LegacyApplyPoints = FindObject<UClass>(nullptr, TEXT("/Script/PCGUtils.PCGApplyPointsToDynamicMeshSettings"));
		if (TestNotNull(TEXT("The legacy Apply Points To Dynamic Mesh class still exists"), LegacyApplyPoints))
		{
			const FBoolProperty* Expose = FindFProperty<FBoolProperty>(LegacyApplyPoints, TEXT("bExposeToLibrary"));
			if (TestNotNull(TEXT("UPCGSettings has bExposeToLibrary"), Expose))
			{
				TestFalse(TEXT("The legacy Apply Points To Dynamic Mesh node is hidden from the palette"),
					Expose->GetPropertyValue_InContainer(LegacyApplyPoints->GetDefaultObject()));
			}
			TestTrue(TEXT("The legacy Apply Points To Dynamic Mesh node carries the DEPRECATED keyword"),
				LegacyApplyPoints->GetMetaData(TEXT("Keywords")).Contains(TEXT("DEPRECATED")));
			TestEqual(TEXT("The legacy class is not redirected away"),
				FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class,
					FCoreRedirectObjectName(TEXT("/Script/PCGUtils.PCGApplyPointsToDynamicMeshSettings"))).ToString(),
				FString(TEXT("/Script/PCGUtils.PCGApplyPointsToDynamicMeshSettings")));
		}
	}
	return true;
}

#endif
