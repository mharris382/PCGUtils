// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PCGSettings.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

/**
 * Guards the Details-panel layout rules in Docs/Settings Panel Conventions.md for every PCGUtils node.
 *
 * Every editable property a PCGUtils class adds to a node must sit under one of the fixed top-level headers.
 * The walk mirrors the engine's own (DetailLayoutHelpers.cpp): a struct property carrying
 * ShowOnlyInnerProperties is flattened, and each member then appears under the MEMBER's category, so the
 * members are what gets checked. Members of engine structs cannot be recategorised and are skipped.
 *
 * Lives in PCGUtilsFracture for the same reason as the palette contract: classes are reached through
 * TObjectIterator, so no extra module dependency is needed.
 */
namespace PCGUtilsSettingsPanelContract
{
	bool IsPCGUtilsPackage(const UObject* Object)
	{
		return Object && Object->GetOutermost()->GetName().StartsWith(TEXT("/Script/PCGUtils"));
	}

	FString RootOf(const FString& Category)
	{
		FString Root = Category;
		int32 Pipe = INDEX_NONE;
		if (Root.FindChar(TEXT('|'), Pipe))
		{
			Root.LeftInline(Pipe);
		}
		Root.TrimStartAndEndInline();
		return Root;
	}

	void Walk(const UStruct* Struct, const UClass* NodeClass, const FString& Path, const FString& Hidden, TArray<FString>& OutProblems)
	{
		static const TSet<FString> AllowedRoots = {
			TEXT("Settings"), TEXT("Selection Input"), TEXT("Grid"), TEXT("Advanced"), TEXT("Debug"), TEXT("Deprecated")};

		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			const FProperty* Property = *It;
			if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Deprecated))
			{
				continue;
			}

			// Only properties this plugin declares can be recategorised.
			if (!IsPCGUtilsPackage(Property->GetOwnerStruct()))
			{
				continue;
			}

			const FString PropertyPath = Path.IsEmpty() ? Property->GetName() : Path + TEXT(".") + Property->GetName();

			const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
			if (StructProperty && Property->HasMetaData(TEXT("ShowOnlyInnerProperties")))
			{
				Walk(StructProperty->Struct, NodeClass, PropertyPath, Hidden, OutProblems);
				continue;
			}

			const FString Category = Property->GetMetaData(TEXT("Category"));
			const FString Root = RootOf(Category);
			if (AllowedRoots.Contains(Root) || (!Root.IsEmpty() && Hidden.Contains(Root)))
			{
				continue;
			}

			OutProblems.Add(FString::Printf(TEXT("%s: property '%s' is under header '%s'"),
				*NodeClass->GetName(), *PropertyPath, *Category));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsSettingsPanelContractTest,
	"PCGUtils.SettingsPanel.Contract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGUtilsSettingsPanelContractTest::RunTest(const FString& Parameters)
{
	using namespace PCGUtilsSettingsPanelContract;

	TArray<FString> Problems;
	int32 NumClasses = 0;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const UClass* Class = *It;
		if (!Class->IsChildOf(UPCGSettings::StaticClass()) || !IsPCGUtilsPackage(Class) ||
			Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_Hidden))
		{
			continue;
		}

		++NumClasses;
		Walk(Class, Class, FString(), Class->GetMetaData(TEXT("HideCategories")), Problems);
	}

	Problems.Sort();
	for (const FString& Problem : Problems)
	{
		AddError(Problem + TEXT(". Allowed top-level headers: Settings, Selection Input, Grid, Advanced, Debug, Deprecated."));
	}

	TestTrue(TEXT("Found PCGUtils node classes to check"), NumClasses > 0);
	return true;
}

#endif
