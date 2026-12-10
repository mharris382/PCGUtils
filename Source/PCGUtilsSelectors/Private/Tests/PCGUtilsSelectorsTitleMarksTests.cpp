// Copyright Max Harris
//
// Title marks on placed selector nodes (2026-12-09): the inverted flag in front of the title when the node's invert
// setting is on, and the element-domain glyph after it for a DynMesh selector's output domain. Both come from the one
// hook on UPCGUtilsFactoryProviderSettings::GetDefaultNodeTitle; the class default object (what the palette reads) is
// never decorated, so PCGUtils.Palette.SearchContract sees the plain titles.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Compound/PCGVoxelCompoundSelector.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Elements/Selections/PCGDynMeshBoundsSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshIssuesSelection.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsFactoryProvider.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace PCGUtilsSelectorsTitleMarksTests
{
	/** The selector families with an invert setting, and the name each gives it. */
	struct FInvertFamily
	{
		UClass* Base;
		FName Property;
	};

	TArray<FInvertFamily> InvertFamilies()
	{
		return {
			{ UPCGUtilsDynMeshSelectionSourceSettings::StaticClass(), TEXT("bInvertSelection") },
			{ UPCGUtilsDynMeshDomainSelectionFactoryProviderSettings::StaticClass(), TEXT("bInvertSelection") },
			{ UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings::StaticClass(), TEXT("bInvertSelection") },
			{ UPCGUtilsPointSelectorProviderSettings::StaticClass(), TEXT("bInvert") },
			{ UPCGVoxelCompoundSelectorSettings::StaticClass(), TEXT("bInvert") },
		};
	}

	void SetBool(UObject* Object, FName Property, bool bValue)
	{
		const FBoolProperty* Bool = CastField<FBoolProperty>(Object->GetClass()->FindPropertyByName(Property));
		check(Bool);
		Bool->SetPropertyValue_InContainer(Object, bValue);
	}

	FString Flagged(const FString& Title) { return FString(PCGUtilsNodeTitleMarks::InvertedFlag) + TEXT(" ") + Title; }
	FString WithGlyph(const FString& Title, const TCHAR* Glyph) { return Title + TEXT(" ") + Glyph; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsTitleMarksInvertTest,
	"PCGUtils.Selectors.TitleMarks.InvertFlag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsSelectorsTitleMarksInvertTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsTitleMarksTests;

	TestEqual(TEXT("The flag is U+1F6A9 (one UTF-16 surrogate pair)"), FCString::Strlen(PCGUtilsNodeTitleMarks::InvertedFlag), 2);

	// Every concrete selector of every invert family: the flag follows the setting, and only on a placed node.
	int32 Checked = 0;
	// Held for the whole loop: Family below points into it.
	const TArray<FInvertFamily> Families = InvertFamilies();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
			!Class->GetOutermost()->GetName().StartsWith(TEXT("/Script/PCGUtils")))
		{
			continue;
		}
		const FInvertFamily* Family = nullptr;
		for (const FInvertFamily& Candidate : Families)
		{
			if (Class->IsChildOf(Candidate.Base))
			{
				Family = &Candidate;
				break;
			}
		}
		if (!Family)
		{
			continue;
		}

		const FString Name = Class->GetName();
		UPCGUtilsFactoryProviderSettings* Settings = NewObject<UPCGUtilsFactoryProviderSettings>(GetTransientPackage(), Class);
		const FString Plain = Settings->GetUndecoratedNodeTitle().ToString();
		const TArray<FPCGPreConfiguredSettingsInfo> PlainPresets = Settings->GetPreconfiguredInfo();

		// A few legacy-style nodes construct as a materialized Selection with their own Element Type, so their plain
		// instance title already carries a domain glyph; the flag goes in front of whatever the title is.
		if (!CastField<FBoolProperty>(Class->FindPropertyByName(Family->Property)))
		{
			AddError(FString::Printf(TEXT("%s derives from %s but has no bool property %s"), *Name, *Family->Base->GetName(), *Family->Property.ToString()));
			continue;
		}
		SetBool(Settings, Family->Property, false);
		const FString Unflagged = Settings->GetDefaultNodeTitle().ToString();
		TestTrue(*FString::Printf(TEXT("%s: invert off, the title is the plain title (plus any domain glyph)"), *Name), Unflagged.StartsWith(Plain));
		TestFalse(*FString::Printf(TEXT("%s: invert off, no flag"), *Name), Unflagged.StartsWith(PCGUtilsNodeTitleMarks::InvertedFlag));

		SetBool(Settings, Family->Property, true);
		TestTrue(*FString::Printf(TEXT("%s: IsNodeTitleInverted reads %s"), *Name, *Family->Property.ToString()), Settings->IsNodeTitleInverted());
		TestEqual(*FString::Printf(TEXT("%s: invert on, the flag, a space, then the title"), *Name), Settings->GetDefaultNodeTitle().ToString(), Flagged(Unflagged));
		TestTrue(*FString::Printf(TEXT("%s: toggling %s refreshes the title"), *Name, *Family->Property.ToString()), Settings->IsNodeTitleDecorationProperty(Family->Property));

		// The palette and search text: the class default object stays plain, and so do the preset labels.
		const UPCGUtilsFactoryProviderSettings* Default = Class->GetDefaultObject<UPCGUtilsFactoryProviderSettings>();
		TestEqual(*FString::Printf(TEXT("%s: the palette title has no flag"), *Name), Default->GetDefaultNodeTitle().ToString(), Default->GetUndecoratedNodeTitle().ToString());
		const TArray<FPCGPreConfiguredSettingsInfo> InvertedPresets = Settings->GetPreconfiguredInfo();
		if (TestEqual(*FString::Printf(TEXT("%s: same preset count when inverted"), *Name), InvertedPresets.Num(), PlainPresets.Num()))
		{
			for (int32 Index = 0; Index < PlainPresets.Num(); ++Index)
			{
				TestEqual(*FString::Printf(TEXT("%s: preset %d label never carries the flag"), *Name, Index), InvertedPresets[Index].Label.ToString(), PlainPresets[Index].Label.ToString());
			}
		}
		++Checked;
	}
	TestTrue(TEXT("The invert families have concrete selectors to check"), Checked >= 30);

	// A user-renamed node keeps the user's name: PCG draws an authored title instead of GetDefaultNodeTitle.
	UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage());
	UPCGDynMeshBoundsSelectionFactoryProviderSettings* Bounds = nullptr;
	UPCGNode* Node = Graph->AddNodeOfType(Bounds);
	if (TestNotNull(TEXT("Placed a Select | In Bounds node"), Node) && TestNotNull(TEXT("It has settings"), Bounds))
	{
		Bounds->bInvertSelection = true;
		TestEqual(TEXT("The graph title of an inverted node carries the flag"), Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString(),
			Flagged(Bounds->GetUndecoratedNodeTitle().ToString()));
		Node->SetNodeTitle(TEXT("My Bounds"));
		TestEqual(TEXT("A renamed node shows only the user's name"), Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString(), FString(TEXT("My Bounds")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsTitleMarksDomainTest,
	"PCGUtils.Selectors.TitleMarks.DomainGlyph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsSelectorsTitleMarksDomainTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsTitleMarksTests;
	using EDomain = EPCGUtilsDynMeshSelectorDomain;
	using EElement = EPCGUtilsDynMeshSelectionElementType;

	// A selector that shows Selection Domain: each domain its glyph, Auto none.
	UPCGDynMeshBoundsSelectionFactoryProviderSettings* Bounds = NewObject<UPCGDynMeshBoundsSelectionFactoryProviderSettings>();
	const FString Plain = Bounds->GetUndecoratedNodeTitle().ToString();
	const TPair<EDomain, const TCHAR*> Domains[] = {
		{ EDomain::Auto, nullptr },
		{ EDomain::Triangles, PCGUtilsNodeTitleMarks::TriangleGlyph },
		{ EDomain::Edges, PCGUtilsNodeTitleMarks::EdgeGlyph },
		{ EDomain::Vertices, PCGUtilsNodeTitleMarks::VertexGlyph } };
	for (const TPair<EDomain, const TCHAR*>& Domain : Domains)
	{
		Bounds->SelectionDomain = Domain.Key;
		const FString Expected = Domain.Value ? WithGlyph(Plain, Domain.Value) : Plain;
		TestEqual(*FString::Printf(TEXT("Selector, domain %d"), static_cast<int32>(Domain.Key)), Bounds->GetDefaultNodeTitle().ToString(), Expected);
	}

	// Flag and glyph together.
	Bounds->SelectionDomain = EDomain::Triangles;
	Bounds->bInvertSelection = true;
	TestEqual(TEXT("Inverted triangle selector: flag, title, glyph"), Bounds->GetDefaultNodeTitle().ToString(),
		WithGlyph(Flagged(Plain), PCGUtilsNodeTitleMarks::TriangleGlyph));
	Bounds->bInvertSelection = false;

	// As a materialized Selection the node shows the Element Type it outputs, whatever it tests.
	Bounds->Representation = EPCGUtilsDynMeshSelectionRepresentation::Selection;
	Bounds->SelectionDomain = EDomain::Vertices;
	const TPair<EElement, const TCHAR*> Elements[] = {
		{ EElement::Triangle, PCGUtilsNodeTitleMarks::TriangleGlyph },
		{ EElement::Edge, PCGUtilsNodeTitleMarks::EdgeGlyph },
		{ EElement::Vertex, PCGUtilsNodeTitleMarks::VertexGlyph } };
	for (const TPair<EElement, const TCHAR*>& Element : Elements)
	{
		Bounds->SelectionElementType = Element.Key;
		TestEqual(*FString::Printf(TEXT("Selection, element type %d"), static_cast<int32>(Element.Key)), Bounds->GetDefaultNodeTitle().ToString(),
			WithGlyph(Plain, Element.Value));
	}

	// A selector with no user-facing domain setting shows nothing: Selection Domain is hidden on a native-domain
	// selector, and Mesh Issues materializes in its own fixed domain.
	UPCGDynMeshFaceAngleSelectionSettings* FaceAngle = NewObject<UPCGDynMeshFaceAngleSelectionSettings>();
	FaceAngle->SelectionDomain = EDomain::Edges;
	TestEqual(TEXT("Hidden Selection Domain: no glyph"), FaceAngle->GetDefaultNodeTitle().ToString(), FaceAngle->GetUndecoratedNodeTitle().ToString());
	UPCGDynMeshIssuesSelectionSettings* Issues = NewObject<UPCGDynMeshIssuesSelectionSettings>();
	Issues->Representation = EPCGUtilsDynMeshSelectionRepresentation::Selection;
	Issues->SelectionElementType = EElement::Vertex;
	TestEqual(TEXT("Fixed materialized domain: no glyph"), Issues->GetDefaultNodeTitle().ToString(), Issues->GetUndecoratedNodeTitle().ToString());

	// Every property the glyph reads refreshes the title.
	for (const FName Property : { FName(TEXT("SelectionDomain")), FName(TEXT("Representation")), FName(TEXT("SelectionElementType")) })
	{
		TestTrue(*FString::Printf(TEXT("%s refreshes the title"), *Property.ToString()), Bounds->IsNodeTitleDecorationProperty(Property));
	}

	// The palette never sees a glyph: the class default object stays plain whatever the instance holds.
	TestEqual(TEXT("Palette title has no glyph"), GetDefault<UPCGDynMeshBoundsSelectionFactoryProviderSettings>()->GetDefaultNodeTitle().ToString(), Plain);
	return true;
}

#endif
