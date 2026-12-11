// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PCGSettings.h"
#include "UObject/UObjectIterator.h"

/**
 * Guards the context-menu naming contract for the whole PCGUtils modelling library.
 *
 * This lives in PCGUtilsFracture because it is the only module that can see both halves of the contract
 * (PCGUtilsDynMesh must never depend on PCGUtilsFracture), and it reaches the classes through
 * TObjectIterator rather than includes so it needs no dependency on PCGUtilsPainter either.
 *
 * The search model below is a deliberate reimplementation of the engine's own, from
 * FEdGraphSchemaAction::UpdateSearchText and SGraphActionMenu::GenerateFilteredItems:
 *
 *   - the haystack is the entry's title, its Keywords metadata and its palette category, each split on
 *     spaces, lowercased, and concatenated with NO separator between words;
 *   - the needle is the filter string split on spaces, and EVERY term must appear as a substring.
 *
 * The missing separator is the subtle part: it means a term may straddle two adjacent words, which is why
 * these assertions check real concatenated text instead of a word set. The category comes from
 * UPCGSettings::GetType() through the EPCGSettingsType enum. PCGUtils extends that reflected enum with stable
 * library categories at startup, so the category text is both part of search and the actual menu hierarchy.
 * Family prefixes remain useful search vocabulary and distinguish preconfigured entries at a glance.
 */
namespace PCGUtilsPaletteSearchContract
{
	/** One context-menu action: a node title, or one of a node's preconfigured entries. */
	struct FEntry
	{
		FString Label;
		FString SearchText;
		FString ClassName;
		FString Package;
		FString Category;
		FString Subtitle;
	};

	FString MakeSearchText(const FString& Label, const FString& Keywords, const FString& Category)
	{
		FString Out;
		for (const FString& Part : {Label, Keywords, Category})
		{
			TArray<FString> Words;
			Part.ParseIntoArray(Words, TEXT(" "), true);
			for (const FString& Word : Words)
			{
				Out += Word.ToLower();
			}
			// The engine separates the three fields, so a term can never straddle field boundaries.
			Out += TEXT("\n");
		}
		return Out;
	}

	bool Matches(const FString& SearchText, const FString& Filter)
	{
		TArray<FString> Terms;
		Filter.ToLower().ParseIntoArray(Terms, TEXT(" "), true);
		for (const FString& Term : Terms)
		{
			if (!SearchText.Contains(Term, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}

	/** Nodes that live in a DynMesh module but are genuinely not DynMesh elements.
	 *  Names are as UClass::GetName() reports them, i.e. without the U prefix. */
	bool IsDynMeshFamilyExempt(const FString& ClassName)
	{
		// Get Static Mesh Data is an actor-data node (points by default) that moved here from PCGUtils for its
		// DynMesh output mode; it keeps its engine-style title and category.
		return ClassName == TEXT("PCGPaintStaticMeshVertexColorSettings") || ClassName == TEXT("PCGGetStaticMeshDataSettings");
	}

	TArray<FEntry> CollectEntries()
	{
		static const TSet<FString> Packages = {
			TEXT("/Script/PCGUtilsDynMesh"), TEXT("/Script/PCGUtilsFracture"), TEXT("/Script/PCGUtilsPainter"),
			TEXT("/Script/PCGUtilsVoxel"), TEXT("/Script/PCGUtilsSelectors"), TEXT("/Script/PCGUtilsNiagara")};

		TArray<FEntry> Entries;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->IsChildOf(UPCGSettings::StaticClass()) ||
				Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_Hidden))
			{
				continue;
			}

			const FString Package = Class->GetOutermost()->GetName();
			if (!Packages.Contains(Package) && Class->GetName() != TEXT("PCGDecomposeClosedPathSettings") &&
				Class->GetName() != TEXT("PCGPathOffsetSettings") &&
				Class->GetName() != TEXT("PCGSwizzleBoundsSettings") &&
				Class->GetName() != TEXT("PCGGetMPCValuesSettings") &&
				Class->GetName() != TEXT("PCGAssignStaticMeshesSettings") &&
				Class->GetName() != TEXT("PCGUtilsBitPackAttributesSettings") &&
				Class->GetName() != TEXT("PCGGetActorBakeSaveParametersSettings") &&
				// A DynMesh-family node that lives in PCGUtilsComponents (named, not linked: no dependency).
				Class->GetName() != TEXT("PCGGetStaticMeshBrushDataSettings"))
			{
				continue;
			}

			const UPCGSettings* Settings = Class->GetDefaultObject<UPCGSettings>();
			if (!Settings || !Settings->bExposeToLibrary)
			{
				continue;
			}

			const FString Keywords = Class->GetMetaData(TEXT("Keywords"));
			const FString Category = StaticEnum<EPCGSettingsType>()
				->GetDisplayNameTextByValue(static_cast<int64>(Settings->GetType())).ToString();

			// Drawn under the title on the node itself, so it costs graph width the same way the title does.
			const FString Subtitle = Settings->GetAdditionalTitleInformation();

			const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
			if (Presets.IsEmpty() || !Settings->OnlyExposePreconfiguredSettings())
			{
				const FString Label = Settings->GetDefaultNodeTitle().ToString();
				Entries.Add({Label, MakeSearchText(Label, Keywords, Category), Class->GetName(), Package, Category, Subtitle});
			}
			for (const FPCGPreConfiguredSettingsInfo& Preset : Presets)
			{
				const FString Label = Preset.Label.ToString();
				const FString PresetKeywords = Keywords + TEXT(" ") + Preset.SearchHints.ToString();
				Entries.Add({Label, MakeSearchText(Label, PresetKeywords, Category), Class->GetName(), Package, Category, Subtitle});
			}
		}
		return Entries;
	}

	bool IsDynMeshSelect(const FEntry& Entry) { return Entry.Label.StartsWith(TEXT("Select | ")); }
	bool IsGCSelect(const FEntry& Entry) { return Entry.Label.StartsWith(TEXT("GC | Select | ")); }

	/**
	 * Fracture factory elements - the ones that plug into GC | Fracture's Fracture pin - use the Fracture | [TYPE]
	 * prefix instead of the module's usual GC | prefix, so they group together as one family. GC | Fracture
	 * itself is the executor, not a factory, and keeps the GC | prefix.
	 */
	bool IsFractureFactory(const FEntry& Entry) { return Entry.Label.StartsWith(TEXT("Fracture | ")); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaletteSearchContractTest,
	"PCGUtils.Palette.SearchContract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaletteSearchContractTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaletteSearchContract;

	const TArray<FEntry> Entries = CollectEntries();
	if (!TestTrue(TEXT("The palette contract found entries to check"), Entries.Num() > 20))
	{
		return false;
	}

	int32 DynMeshSelectCount = 0;
	int32 GCSelectCount = 0;
	int32 FractureCount = 0;
	int32 FractureFactoryCount = 0;
	int32 BuilderCount = 0;
	bool bFoundRealizeBuilders = false;
	bool bFoundPathDecomposition = false;
	bool bFoundPathOffset = false;
	bool bFoundSwizzleBounds = false;
	bool bFoundGetMPCValues = false;
	bool bFoundAssignStaticMeshes = false;
	bool bFoundBitPack = false;
	TArray<FString> SaveParameterLabels;
	bool bFoundPaintPoints = false;
	int32 VoxelCount = 0;
	int32 NiagaraCount = 0;
	int32 SelectorEntryCount = 0;
	TSet<FString> SelectorLabels;
	TSet<FString> CompoundLabels;

	for (const FEntry& Entry : Entries)
	{
		const FString Where = FString::Printf(TEXT("%s (%s)"), *Entry.Label, *Entry.ClassName);

		if (Entry.ClassName == TEXT("PCGSwizzleBoundsSettings"))
		{
			bFoundSwizzleBounds = true;
			TestEqual(TEXT("Point category"), Entry.Category, FString(TEXT("PCGUtils|Points")));
			TestEqual(TEXT("Swizzle Bounds palette label"), Entry.Label, FString(TEXT("Point | Swizzle Bounds")));
			TestTrue(TEXT("Point search finds Swizzle Bounds"), Matches(Entry.SearchText, TEXT("Point Swizzle")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGPaintPointsSettings"))
		{
			// The Painter consumer for point data: a Point node, still found by the DynMesh and Painter searches
			// that return the rest of the Painter library.
			bFoundPaintPoints = true;
			TestEqual(TEXT("Paint Points category"), Entry.Category, FString(TEXT("PCGUtils|Points")));
			TestEqual(TEXT("Paint Points palette label"), Entry.Label, FString(TEXT("Point | Paint")));
			TestTrue(TEXT("Point search finds Paint Points"), Matches(Entry.SearchText, TEXT("Point Paint")));
			TestTrue(TEXT("Painter search finds Paint Points"), Matches(Entry.SearchText, TEXT("Painter")));
			TestTrue(TEXT("DynMesh search finds Paint Points"), Matches(Entry.SearchText, TEXT("DynMesh")));
			TestFalse(TEXT("Paint Points subtitle is not a qualified enum value"), Entry.Subtitle.Contains(TEXT("::")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGGetMPCValuesSettings"))
		{
			bFoundGetMPCValues = true;
			TestEqual(TEXT("Params category"), Entry.Category, FString(TEXT("PCGUtils|Params")));
			TestEqual(TEXT("Get MPC Values palette label"), Entry.Label, FString(TEXT("Param | Get MPC Values")));
			TestTrue(TEXT("Search finds Get MPC Values by its full name"), Matches(Entry.SearchText, TEXT("material parameter collection")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGAssignStaticMeshesSettings"))
		{
			bFoundAssignStaticMeshes = true;
			TestEqual(TEXT("Assign Static Meshes category"), Entry.Category, FString(TEXT("PCGUtils|Params")));
			TestEqual(TEXT("Assign Static Meshes palette label"), Entry.Label, FString(TEXT("Param | Assign Static Meshes")));
			TestTrue(TEXT("Search finds Assign Static Meshes by 'static mesh component'"), Matches(Entry.SearchText, TEXT("static mesh component")));
			TestTrue(TEXT("Search finds Assign Static Meshes by 'bake'"), Matches(Entry.SearchText, TEXT("bake")));
			TestFalse(TEXT("Assign Static Meshes subtitle is not a qualified enum value"), Entry.Subtitle.Contains(TEXT("::")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGUtilsBitPackAttributesSettings"))
		{
			bFoundBitPack = true;
			TestEqual(TEXT("Bit Pack category"), Entry.Category, FString(TEXT("PCGUtils|Params")));
			TestEqual(TEXT("Bit Pack palette label"), Entry.Label, FString(TEXT("Param | Bit Pack Attributes")));
			TestTrue(TEXT("Search finds Bit Pack by custom data"), Matches(Entry.SearchText, TEXT("custom data")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGGetActorBakeSaveParametersSettings"))
		{
			// One class, two palette entries (presets); the bare class entry is not exposed.
			SaveParameterLabels.Add(Entry.Label);
			TestEqual(TEXT("Save parameters category"), Entry.Category, FString(TEXT("PCGUtils|Params")));
			TestTrue(TEXT("Save parameters entries carry the Param | prefix"), Entry.Label.StartsWith(TEXT("Param | ")));
			TestTrue(TEXT("Search finds save parameters by 'save param'"), Matches(Entry.SearchText, TEXT("save param")));
			TestFalse(TEXT("Save parameters subtitle is not a qualified enum value"), Entry.Subtitle.Contains(TEXT("::")));
			continue;
		}
		if (Entry.ClassName == TEXT("PCGDecomposeClosedPathSettings"))
        {
            bFoundPathDecomposition = true;
            TestEqual(TEXT("Path category"), Entry.Category, FString(TEXT("PCGUtils|Paths")));
            TestEqual(TEXT("Path palette label"), Entry.Label, FString(TEXT("Path | Decompose Closed")));
            TestTrue(TEXT("Path search finds decomposition"), Matches(Entry.SearchText, TEXT("Path Decompose")));
            continue;
        }
		if (Entry.ClassName == TEXT("PCGPathOffsetSettings"))
		{
			bFoundPathOffset = true;
			TestEqual(TEXT("Path Offset category"), Entry.Category, FString(TEXT("PCGUtils|Paths")));
			TestEqual(TEXT("Path Offset palette label"), Entry.Label, FString(TEXT("Path | Offset")));
			TestTrue(TEXT("Path search finds Path Offset"), Matches(Entry.SearchText, TEXT("Path Offset")));
			TestTrue(TEXT("'inset' finds Path Offset"), Matches(Entry.SearchText, TEXT("inset")));
			TestFalse(TEXT("Path Offset subtitle is not a qualified enum value"), Entry.Subtitle.Contains(TEXT("::")));
			continue;
		}
		// The Niagara family has its own category and prefix.
		if (Entry.Package == TEXT("/Script/PCGUtilsNiagara"))
		{
			++NiagaraCount;
			TestEqual(*FString::Printf(TEXT("%s has the Niagara category"), *Where), Entry.Category, FString(TEXT("PCGUtils|Niagara")));
			TestTrue(*FString::Printf(TEXT("%s carries the Niagara | prefix"), *Where), Entry.Label.StartsWith(TEXT("Niagara | ")));
			TestTrue(*FString::Printf(TEXT("'Niagara' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Niagara")));
			const FString Name = Entry.Label.RightChop(FString(TEXT("Niagara | ")).Len()).ToLower();
			TestFalse(*FString::Printf(TEXT("%s name omits Niagara"), *Where), Name.Contains(TEXT("niagara")));
			continue;
		}
		// The compound selectors (AND / OR / NOT, 2026-12-09) live in PCGUtilsSelectors but are one typed node per
		// family, so each is checked as a member of its family: Select | (DynMesh), GC | Select | , Voxel | Select | ,
		// Selector | . Nothing else may live in that package under another prefix.
		const bool bInSelectorsModule = Entry.Package == TEXT("/Script/PCGUtilsSelectors");
		if (bInSelectorsModule)
		{
			TestTrue(*FString::Printf(TEXT("%s carries one selector family's prefix"), *Where),
				Entry.Label.StartsWith(TEXT("Selector | ")) || IsDynMeshSelect(Entry) || IsGCSelect(Entry) ||
				Entry.Label.StartsWith(TEXT("Voxel | Select | ")));
			if (!Entry.Label.StartsWith(TEXT("Selector | ")))
			{
				CompoundLabels.Add(Entry.Label);
			}
		}
		// The Voxel family has its own category and prefix and is not part of the DynMesh family.
		if (Entry.Package == TEXT("/Script/PCGUtilsVoxel") || (bInSelectorsModule && Entry.Label.StartsWith(TEXT("Voxel | "))))
		{
			++VoxelCount;
			TestEqual(*FString::Printf(TEXT("%s has the Voxel category"), *Where), Entry.Category, FString(TEXT("PCGUtils|Voxel")));
			TestTrue(*FString::Printf(TEXT("%s carries the Voxel | prefix"), *Where), Entry.Label.StartsWith(TEXT("Voxel | ")));
			TestTrue(*FString::Printf(TEXT("'Voxel' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Voxel")));
			const FString Name = Entry.Label.RightChop(FString(TEXT("Voxel | ")).Len()).ToLower();
			TestFalse(*FString::Printf(TEXT("%s name omits Voxel"), *Where), Name.Contains(TEXT("voxel")));
			TestFalse(*FString::Printf(TEXT("%s subtitle is not a qualified enum value"), *Where), Entry.Subtitle.Contains(TEXT("::")));
			continue;
		}
		// Selector | nodes make selectors that belong to no domain, so they have their own category and prefix. Each is
		// in the palette ONCE: there are no per-domain entries ("Selector | In Bounds (Voxel)" and the like flooded the
		// search menu, three entries per node). The domain is chosen by the Selector | To Voxel / To DynMesh / To GC
		// node the editor inserts. They are not DynMesh selections (Select | ) or GC selections (GC | Select | ) and
		// are checked here only.
		if (bInSelectorsModule && Entry.Label.StartsWith(TEXT("Selector | ")))
		{
			++SelectorEntryCount;
			TestEqual(*FString::Printf(TEXT("%s has the Selectors category"), *Where), Entry.Category, FString(TEXT("PCGUtils|Selectors")));
			TestTrue(*FString::Printf(TEXT("%s carries the Selector | prefix"), *Where), Entry.Label.StartsWith(TEXT("Selector | ")));
			TestTrue(*FString::Printf(TEXT("'Selector' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Selector")));
			TestFalse(*FString::Printf(TEXT("%s is not counted as a DynMesh or GC selection"), *Where), IsDynMeshSelect(Entry) || IsGCSelect(Entry));
			const FString Name = Entry.Label.RightChop(FString(TEXT("Selector | ")).Len());
			TestFalse(*FString::Printf(TEXT("%s name omits select/selection/selector"), *Where), Name.ToLower().Contains(TEXT("select")));
			TestFalse(*FString::Printf(TEXT("%s subtitle is not a qualified enum value"), *Where), Entry.Subtitle.Contains(TEXT("::")));

			// No per-domain entries, and no label twice.
			TestFalse(*FString::Printf(TEXT("%s has no per-domain suffix"), *Where), Name.Contains(TEXT("(")));
			TestFalse(*FString::Printf(TEXT("%s is in the palette once"), *Where), SelectorLabels.Contains(Entry.Label));
			SelectorLabels.Add(Entry.Label);
			continue;
		}
		// GC | Select | AND / OR / NOT are GC elements living in PCGUtilsSelectors.
		const bool bIsFracture = Entry.Package == TEXT("/Script/PCGUtilsFracture") || (bInSelectorsModule && IsGCSelect(Entry));

		if ((Entry.Package == TEXT("/Script/PCGUtilsDynMesh") || (bInSelectorsModule && IsDynMeshSelect(Entry))) &&
			!IsDynMeshFamilyExempt(Entry.ClassName))
		{
			TestTrue(*FString::Printf(TEXT("%s has a PCGUtils DynMesh menu category"), *Where),
				Entry.Category.StartsWith(TEXT("PCGUtils|DynMesh")));
		}
		if (bIsFracture)
		{
			TestTrue(*FString::Printf(TEXT("%s has a PCGUtils GC menu category"), *Where),
				Entry.Category.StartsWith(TEXT("PCGUtils|GC")));
		}

		// "DynMesh" returns every DynMesh element.
		if (!bIsFracture && !IsDynMeshFamilyExempt(Entry.ClassName))
		{
			TestTrue(*FString::Printf(TEXT("'DynMesh' finds %s"), *Where), Matches(Entry.SearchText, TEXT("DynMesh")));
		}

		// "GC" returns every PCGUtilsFracture element - fracture factories keep GC/Geometry Collection in their
		// Keywords rather than their title, so the search invariant holds even though the prefix differs.
		if (bIsFracture)
		{
			++FractureCount;
			TestTrue(*FString::Printf(TEXT("'GC' finds %s"), *Where), Matches(Entry.SearchText, TEXT("GC")));

			if (IsFractureFactory(Entry))
			{
				++FractureFactoryCount;
				TestTrue(*FString::Printf(TEXT("'Fracture' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Fracture")));

				const FString Name = Entry.Label.RightChop(FString(TEXT("Fracture | ")).Len()).ToLower();
				TestFalse(*FString::Printf(TEXT("%s name omits Fracture"), *Where), Name.Contains(TEXT("fracture")));
			}
			else
			{
				TestTrue(*FString::Printf(TEXT("%s carries the GC| prefix"), *Where), Entry.Label.StartsWith(TEXT("GC | ")));
			}
		}

		if (IsDynMeshSelect(Entry))
		{
			++DynMeshSelectCount;
			TestTrue(*FString::Printf(TEXT("'Select' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Select")));
			TestTrue(*FString::Printf(TEXT("'DynMesh Select' finds %s"), *Where),
				Matches(Entry.SearchText, TEXT("DynMesh Select")));
			// A DynMesh selection must never answer a "GC Select" search.
			TestFalse(*FString::Printf(TEXT("'GC Select' excludes %s"), *Where),
				Matches(Entry.SearchText, TEXT("GC Select")));

			const FString Name = Entry.Label.RightChop(FString(TEXT("Select | ")).Len()).ToLower();
			TestFalse(*FString::Printf(TEXT("%s name omits select/selection/selector"), *Where),
				Name.Contains(TEXT("select")));
		}

		if (IsGCSelect(Entry))
		{
			++GCSelectCount;
			TestTrue(*FString::Printf(TEXT("'Select' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Select")));
			TestTrue(*FString::Printf(TEXT("'GC Select' finds %s"), *Where),
				Matches(Entry.SearchText, TEXT("GC Select")));
			// A GC selection must never answer a "DynMesh Select" search.
			TestFalse(*FString::Printf(TEXT("'DynMesh Select' excludes %s"), *Where),
				Matches(Entry.SearchText, TEXT("DynMesh Select")));

			const FString Name = Entry.Label.RightChop(FString(TEXT("GC | Select | ")).Len()).ToLower();
			TestFalse(*FString::Printf(TEXT("%s name omits select/selection/selector"), *Where),
				Name.Contains(TEXT("select")));
			TestFalse(*FString::Printf(TEXT("%s name omits GC"), *Where), Name.Contains(TEXT("gc")));
		}

		// "Builder" and "Build" return the basic Builders and the node that realizes them.
		if (Entry.Label.StartsWith(TEXT("Builder | ")))
		{
			++BuilderCount;
			TestTrue(*FString::Printf(TEXT("'Builder' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Builder")));
			TestTrue(*FString::Printf(TEXT("'Build' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Build")));
		}
		if (Entry.ClassName == TEXT("PCGDynMeshRealizeBuildersSettings"))
		{
			bFoundRealizeBuilders = true;
			TestTrue(TEXT("'Builder' finds Realize Builders"), Matches(Entry.SearchText, TEXT("Builder")));
			TestTrue(TEXT("'Build' finds Realize Builders"), Matches(Entry.SearchText, TEXT("Build")));
			TestEqual(TEXT("Realize Builders keeps its agreed title"), Entry.Label,
				FString(TEXT("DynMesh | Realize Builders")));
		}

		// A node is as wide as its widest line of text, and a fully-qualified enum value in the subtitle is the
		// usual way that gets out of hand - UEnum::GetValueAsString yields
		// "EGeometryScriptBooleanOperation::Union" under a title that already says Boolean. The display name is
		// always the right call, so the scope operator has no business in a subtitle.
		TestFalse(*FString::Printf(TEXT("%s subtitle is not a qualified enum value"), *Where),
			Entry.Subtitle.Contains(TEXT("::")));

		// A family prefix means nothing if the process name repeats the family.
		if (Entry.Label.StartsWith(TEXT("DynMesh | ")))
		{
			const FString Name = Entry.Label.RightChop(FString(TEXT("DynMesh | ")).Len()).ToLower();
			TestFalse(*FString::Printf(TEXT("%s name omits DynMesh"), *Where), Name.Contains(TEXT("dynmesh")));
			TestFalse(*FString::Printf(TEXT("%s name omits DynamicMesh"), *Where),
				Name.Contains(TEXT("dynamicmesh")));
		}
	}

	// The withdrawn Create Primitive node must not be reachable from the menu any more.
	TestFalse(TEXT("Create Primitive is no longer exposed"),
		Entries.ContainsByPredicate([](const FEntry& Entry)
		{
			return Entry.ClassName == TEXT("PCGCreatePrimitiveSettings");
		}));

	TestTrue(TEXT("Realize Builders is exposed"), bFoundRealizeBuilders);
	TestEqual(TEXT("Primitive Builders, Star, Static Mesh and both placement decorators are present"), BuilderCount, 15);
	for (const FString& Title : {FString(TEXT("Builder | Star")), FString(TEXT("Builder | Static Mesh")),
		FString(TEXT("Builder | Refit")), FString(TEXT("Builder | Retarget")),
		FString(TEXT("GC | Transform Bones")), FString(TEXT("GC | Project Bones")),
		FString(TEXT("DynMesh | Path To Mesh")), FString(TEXT("DynMesh | Spline To Mesh")),
		// One class, two entries (2026-12-09): Displace (texture) and Randomize (Source Random).
		FString(TEXT("DynMesh | Displace")), FString(TEXT("DynMesh | Randomize")),
		FString(TEXT("DynMesh | Subdivide")),
		// One class, three entries (2026-12-10): the gradient painter by Shape.
		FString(TEXT("Painter | Linear Gradient")),
		FString(TEXT("Painter | Radial Gradient")), FString(TEXT("Painter | Cylindrical Gradient"))})
	{
		TestTrue(*FString::Printf(TEXT("%s is exposed"), *Title), Entries.ContainsByPredicate([&Title](const FEntry& Entry) { return Entry.Label == Title; }));
	}
	// The gradient painter has one Linear entry: the duplicate Axis Gradient entry was withdrawn, "axis" still finds it.
	TestFalse(TEXT("The duplicate 'Painter | Axis Gradient' entry is gone"),
		Entries.ContainsByPredicate([](const FEntry& Entry) { return Entry.Label == TEXT("Painter | Axis Gradient"); }));
	TestTrue(TEXT("'axis gradient' finds Painter | Linear Gradient"),
		Entries.ContainsByPredicate([&](const FEntry& Entry)
		{
			return Entry.Label == TEXT("Painter | Linear Gradient") && Matches(Entry.SearchText, TEXT("axis gradient"));
		}));

	TestTrue(TEXT("DynMesh selections were found"), DynMeshSelectCount > 5);
	TestTrue(TEXT("GC selections were found"), GCSelectCount > 5);
	TestTrue(TEXT("Fracture elements were found"), FractureCount > 5);
	TestEqual(TEXT("Every fracture factory is present"), FractureFactoryCount, 6);
	TestTrue(TEXT("Path decomposition is registered"), bFoundPathDecomposition);
	TestTrue(TEXT("Path | Offset is registered"), bFoundPathOffset);
	TestTrue(TEXT("Swizzle Bounds is registered"), bFoundSwizzleBounds);
	TestTrue(TEXT("Get MPC Values is registered"), bFoundGetMPCValues);
	TestTrue(TEXT("Assign Static Meshes is registered"), bFoundAssignStaticMeshes);
	TestTrue(TEXT("Bit Pack Attributes is registered"), bFoundBitPack);
	TestTrue(*FString::Printf(TEXT("Save parameters entries are Get Actor Bake Save Parameters and Write Save Parameters, nothing else (found: %s)"), *FString::Join(SaveParameterLabels, TEXT(", "))),
		SaveParameterLabels == TArray<FString>{TEXT("Param | Get Actor Bake Save Parameters"), TEXT("Param | Write Save Parameters")});
	TestTrue(TEXT("Point | Paint is registered"), bFoundPaintPoints);
	TestEqual(TEXT("Every Voxel entry is present (To DynMesh, Compress, Compress Random, Expand, Pack Points, Cell Properties, Shift Seams, Transform Grid, Rasterize, Boolean, Offset Surface, Match Rules, Extrude, Fill Gaps, Build Nav Grid, Separate Islands, Slice, Apply Patterns, Pattern, Pattern Top Edge, Pattern Upright Corner, Pattern Inside Corner Fill, Pattern Upright Corner 2 x 2, Pattern Top Outside Corner, Pattern Top Inside Corner, Pattern Skirt Edge, Pattern Skirt Outside Corner, Pattern Skirt Inside Corner, Volume Sampler, Select | AND, Select | OR, Select | NOT)"), VoxelCount, 32);
	TestEqual(TEXT("Every Niagara entry is present (Write User Parameters)"), NiagaraCount, 1);
	TestEqual(TEXT("Every Selector entry is present, once (In Bounds, All, None, To Voxel, To DynMesh, To GC, AND, OR, NOT)"), SelectorEntryCount, 9);
	for (const TCHAR* Title : { TEXT("Selector | In Bounds"), TEXT("Selector | All"), TEXT("Selector | None"),
		TEXT("Selector | To Voxel"), TEXT("Selector | To DynMesh"), TEXT("Selector | To GC"),
		TEXT("Selector | AND"), TEXT("Selector | OR"), TEXT("Selector | NOT") })
	{
		TestTrue(*FString::Printf(TEXT("%s is exposed"), Title), SelectorLabels.Contains(Title));
	}

	// One compound node per family, three entries each, in its family's prefix (2026-12-09).
	TestEqual(TEXT("The DynMesh, GC and Voxel compound selectors are the only other PCGUtilsSelectors entries"), CompoundLabels.Num(), 9);
	for (const TCHAR* Title : { TEXT("Select | AND"), TEXT("Select | OR"), TEXT("Select | NOT"),
		TEXT("GC | Select | AND"), TEXT("GC | Select | OR"), TEXT("GC | Select | NOT"),
		TEXT("Voxel | Select | AND"), TEXT("Voxel | Select | OR"), TEXT("Voxel | Select | NOT") })
	{
		TestTrue(*FString::Printf(TEXT("%s is exposed"), Title), CompoundLabels.Contains(Title));
	}

	// The old GC | Select | Logic is deprecated: hidden, so XOR / Subtract and its own AND / OR are not offered.
	TestFalse(TEXT("GC | Select | Logic (deprecated) is not in the palette"),
		Entries.ContainsByPredicate([](const FEntry& Entry) { return Entry.ClassName == TEXT("PCGGeometryCollectionSelectionLogicSettings"); }));
	return true;
}

#endif
