// Copyright Max Harris
//
// A point selector as a Voxel Selector, through Voxel | Apply Patterns: the In Bounds versions of the selector
// checks in PCGUtils.Voxel.Patterns (containment, invert, scope, empty cells for Add patterns), and the
// Selector | In Bounds node itself, converted for every domain by the Selector | To nodes.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Elements/PCGSelectorConstant.h"
#include "Elements/PCGSelectorInBounds.h"
#include "Elements/PCGVoxelApplyPatterns.h"
#include "Elements/PCGVoxelExtrude.h"
#include "Selectors/PCGUtilsConstantPointSelector.h"
#include "Elements/PCGVoxelPattern.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "PCGUtilsSelectorsTestHelpers.h"
#include "Voxel/PCGVoxelGrid.h"
#include "Voxel/PCGVoxelPatterns.h"

namespace PCGUtilsSelectorsVoxelTests
{
	using namespace PCGUtilsSelectorsTests;

	/** A voxel set: one point per cell, cells 100 across, @Data.VoxelSize set. Cell (x, y, z) is centred at 100 * (x, y, z). */
	UPCGPointArrayData* MakeVoxels(const TArray<FIntVector>& Cells)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Cells.Num());
		Points->AllocateProperties(EPCGPointNativeProperties::All);
		if (FPCGMetadataDomain* Data = PCGUtilsDataDomain::GetMutableDataDomain(Points))
		{
			PCGUtilsDataDomain::WriteValue(*Data, TEXT("VoxelSize"), FVector(100.0));
		}
		auto Transforms = Points->GetTransformValueRange();
		auto Mins = Points->GetBoundsMinValueRange();
		auto Maxs = Points->GetBoundsMaxValueRange();
		for (int32 Index = 0; Index < Cells.Num(); ++Index)
		{
			Transforms[Index] = FTransform(FVector(Cells[Index]) * 100.0);
			Mins[Index] = FVector(-50.0);
			Maxs[Index] = FVector(50.0);
		}
		return Points;
	}

	FPCGVoxelPattern Strip(const FIntVector& Span)
	{
		FPCGVoxelPattern Pattern;
		Pattern.Boxes[0].Span = Span;
		Pattern.Turns = EPCGVoxelRuleTurns::Exact;
		return Pattern;
	}

	/** Runs Voxel | Apply Patterns with one pattern limited by Selector, and returns how many chunks came out. */
	int32 CountChunks(const TArray<FIntVector>& Cells, const FPCGVoxelPattern& Pattern, const UPCGVoxelSelectorData* Selector,
		EPCGVoxelPatternSelectorScope Scope = EPCGVoxelPatternSelectorScope::Cells)
	{
		UPCGVoxelPatternData* PatternData = NewObject<UPCGVoxelPatternData>();
		PatternData->Pattern = Pattern;
		PatternData->Selectors.Add(Selector);
		PatternData->SelectorScope = Scope;

		UPCGVoxelApplyPatternsSettings* Settings = NewObject<UPCGVoxelApplyPatternsSettings>();
		for (const FPCGTaggedData& Output : Run(Settings, {
			{ PCGPinConstants::DefaultInputLabel, MakeVoxels(Cells) },
			{ PCGVoxelPatternPins::PatternsLabel, PatternData } }))
		{
			if (Output.Pin != TEXT("Unmatched"))
			{
				if (const UPCGBasePointData* Out = Cast<UPCGBasePointData>(Output.Data))
				{
					return Out->GetNumPoints();
				}
			}
		}
		return 0;
	}

	FPCGVoxelPointConversion CellConversion(EPCGVoxelCellPoints CellPoints)
	{
		FPCGVoxelPointConversion Out;
		Out.CellPoints = CellPoints;
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsVoxelTest,
	"PCGUtils.Selectors.Voxel", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsSelectorsVoxelTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsVoxelTests;
	using EContain = EPCGUtilsSelectorContainment;
	const int32 BuildsBefore = FPCGUtilsElementPoints::GetTotalPointDataBuildCount();

	// Four cells in a row, centres at X 0, 100, 200, 300. A pattern only takes the cells its selector selects.
	TArray<FIntVector> Row;
	for (int32 X = 0; X < 4; ++X)
	{
		Row.Add(FIntVector(X, 0, 0));
	}
	const FPCGVoxelPattern Single = Strip(FIntVector(1));
	const FVector Center(50.0, 0.0, 0.0);
	const FVector Wide(110.0, 60.0, 60.0);

	// Center With Bounds (the default): a cell is its centre and its box, so Containment decides.
	TestTrue(TEXT("Default conversion is Center With Bounds"), FPCGVoxelPointConversion().CellPoints == EPCGVoxelCellPoints::CenterWithBounds);
	TestEqual(TEXT("Centre: the box from -60 to 160 holds two cell centres"), CountChunks(Row, Single, WrapForVoxel(MakeInBounds(Center, Wide, EContain::Center))), 2);
	TestEqual(TEXT("Any Part: it also touches the third cell"), CountChunks(Row, Single, WrapForVoxel(MakeInBounds(Center, Wide, EContain::AnyPart))), 3);
	TestEqual(TEXT("Fully Inside: the box from -60 to 140 holds one whole cell"),
		CountChunks(Row, Single, WrapForVoxel(MakeInBounds(FVector(40.0, 0.0, 0.0), FVector(100.0, 60.0, 60.0), EContain::FullyInside))), 1);
	TestEqual(TEXT("Invert: the other two cells"),
		CountChunks(Row, Single, WrapForVoxel(MakeInBounds(Center, Wide, EContain::Center), FPCGVoxelPointConversion(), true)), 2);

	// Center: the cell is only its centre, so Any Part no longer reaches the third cell.
	TestEqual(TEXT("Center only, Any Part: two cells"),
		CountChunks(Row, Single, WrapForVoxel(MakeInBounds(Center, Wide, EContain::AnyPart), CellConversion(EPCGVoxelCellPoints::Center))), 2);

	// Scope: a two-cell strip that starts inside the box but reaches outside it.
	const FPCGVoxelPattern Pair = Strip(FIntVector(2, 1, 1));
	TestEqual(TEXT("Cells: a strip reaching out of the selection is not made"),
		CountChunks(Row, Pair, WrapForVoxel(MakeInBounds(FVector::ZeroVector, FVector(60.0), EContain::Center)), EPCGVoxelPatternSelectorScope::Cells), 0);
	TestEqual(TEXT("Origin: only the starting cell has to be selected"),
		CountChunks(Row, Pair, WrapForVoxel(MakeInBounds(FVector::ZeroVector, FVector(60.0), EContain::Center)), EPCGVoxelPatternSelectorScope::Origin), 1);

	// An Add pattern asks about EMPTY cells. An L of three cells, two layers: the empty inside corner is (1,1,*).
	TArray<FIntVector> Corner;
	for (int32 Z = 0; Z < 2; ++Z)
	{
		Corner.Append({ FIntVector(0, 0, Z), FIntVector(1, 0, Z), FIntVector(0, 1, Z) });
	}
	const FPCGVoxelPattern Fill = PCGVoxelPatterns::Presets::InsideCornerFill();
	TestEqual(TEXT("Add: a box over everything lets the empty corner be filled"),
		CountChunks(Corner, Fill, WrapForVoxel(MakeInBounds(FVector(50.0), FVector(300.0), EContain::Center))), 1);
	// Inverted, a thin box up the corner column selects every cell but the empty corner cells.
	const UPCGVoxelSelectorData* NotTheCorner = WrapForVoxel(MakeInBounds(FVector(100.0, 100.0, 50.0), FVector(40.0, 40.0, 300.0), EContain::Center), FPCGVoxelPointConversion(), true);
	TestEqual(TEXT("Add, Cells scope: an unselected empty cell is not filled"), CountChunks(Corner, Fill, NotTheCorner), 0);
	TestEqual(TEXT("Add, Origin scope: only the filled cell the pattern starts on has to be selected"),
		CountChunks(Corner, Fill, NotTheCorner, EPCGVoxelPatternSelectorScope::Origin), 1);

	// The wrapper answers for any coordinate, straight from the operation.
	{
		FPCGVoxelGrid Grid;
		Grid.PointFirst = Row;
		Grid.PointSpan.Init(FIntVector(1), Row.Num());
		Grid.PointUsed.Init(true, Row.Num());
		Grid.BuildCells();
		const UPCGVoxelPointSelectorData* Wrapper = WrapForVoxel(MakeInBounds(FVector(0.0, 100.0, 0.0), FVector(60.0), EContain::Center));
		const TSharedPtr<FPCGVoxelSelectorOperation> Operation = Wrapper->CreateOperation(nullptr, Grid);
		if (TestTrue(TEXT("The wrapper prepares against a grid"), Operation.IsValid()))
		{
			TestFalse(TEXT("A filled cell outside the box"), Operation->Test(FIntVector(0, 0, 0)));
			TestTrue(TEXT("An empty cell inside the box"), Operation->Test(FIntVector(0, 1, 0)));
			TestTrue(TEXT("Asked again: the same answer"), Operation->Test(FIntVector(0, 1, 0)));
			TestFalse(TEXT("An empty cell far away"), Operation->Test(FIntVector(-40, 7, 3)));
		}
	}

	TestEqual(TEXT("In Bounds never made point data"), FPCGUtilsElementPoints::GetTotalPointDataBuildCount(), BuildsBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsNodeTest,
	"PCGUtils.Selectors.Node", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsSelectorsNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsVoxelTests;
	const UPCGPointArrayData* Bounds = MakeBoxPoint(FVector(50.0, 0.0, 0.0), FVector(110.0, 60.0, 60.0));

	auto RunNode = [&](TFunctionRef<void(UPCGSelectorInBoundsSettings&)> Edit) -> FPCGTaggedData
	{
		UPCGSelectorInBoundsSettings* Settings = NewObject<UPCGSelectorInBoundsSettings>();
		Edit(*Settings);
		const TArray<FPCGTaggedData> Outputs = Run(Settings, { { PCGSelectorInBoundsPins::BoundsLabel, Bounds } });
		return Outputs.IsEmpty() ? FPCGTaggedData() : Outputs[0];
	};
	auto FirstOutputPin = [](const UPCGSettings* Settings) -> FPCGPinProperties
	{
		const TArray<FPCGPinProperties> Pins = Settings->AllOutputPinProperties();
		return Pins.IsEmpty() ? FPCGPinProperties(NAME_None, FPCGDataTypeIdentifier()) : Pins[0];
	};
	auto FirstInputPin = [](const UPCGSettings* Settings) -> FPCGPinProperties
	{
		const TArray<FPCGPinProperties> Pins = Settings->AllInputPinProperties();
		return Pins.IsEmpty() ? FPCGPinProperties(NAME_None, FPCGDataTypeIdentifier()) : Pins[0];
	};
	const FPCGDataTypeIdentifier SelectorType(FPCGUtilsSelectorDataTypeInfo::AsId());

	// A Selector | node has one output: a Selector, which belongs to no domain.
	TestTrue(TEXT("In Bounds: a Selector pin"), FirstOutputPin(GetDefault<UPCGSelectorInBoundsSettings>()).AllowedTypes == SelectorType);
	TestEqual(TEXT("In Bounds: the pin is named Selector"), FirstOutputPin(GetDefault<UPCGSelectorInBoundsSettings>()).Label, FName(TEXT("Selector")));

	// Each Selector | To node takes Selectors first and puts out its domain's own selector pin: its type and its label.
	TestTrue(TEXT("To Voxel: takes a Selector"), FirstInputPin(GetDefault<UPCGSelectorToVoxelSettings>()).AllowedTypes == SelectorType);
	TestTrue(TEXT("To Voxel: a Voxel Selector pin"), FirstOutputPin(GetDefault<UPCGSelectorToVoxelSettings>()).AllowedTypes == FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId()));
	TestEqual(TEXT("To Voxel: the pin is named Selector"), FirstOutputPin(GetDefault<UPCGSelectorToVoxelSettings>()).Label, FName(TEXT("Selector")));
	TestTrue(TEXT("To DynMesh: takes a Selector"), FirstInputPin(GetDefault<UPCGSelectorToDynMeshSettings>()).AllowedTypes == SelectorType);
	TestTrue(TEXT("To DynMesh: a DynMesh Selector pin"), FirstOutputPin(GetDefault<UPCGSelectorToDynMeshSettings>()).AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId()));
	TestEqual(TEXT("To DynMesh: the pin is named as DynMesh selector nodes name theirs"), FirstOutputPin(GetDefault<UPCGSelectorToDynMeshSettings>()).Label, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
	TestTrue(TEXT("To GC: takes a Selector"), FirstInputPin(GetDefault<UPCGSelectorToGCSettings>()).AllowedTypes == SelectorType);
	TestTrue(TEXT("To GC: a GC Selection pin"), FirstOutputPin(GetDefault<UPCGSelectorToGCSettings>()).AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId()));
	TestEqual(TEXT("To GC: the pin is named as GC selection nodes name theirs"), FirstOutputPin(GetDefault<UPCGSelectorToGCSettings>()).Label, PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin);

	// What comes out of the Selector | node is the selector itself, carrying the node's settings.
	const FPCGTaggedData Inverted = RunNode([](UPCGSelectorInBoundsSettings& Settings)
	{
		Settings.bInvert = true;
		Settings.Containment = EPCGUtilsSelectorContainment::AnyPart;
	});
	{
		const UPCGUtilsInBoundsPointSelectorData* Selector = Cast<UPCGUtilsInBoundsPointSelectorData>(Inverted.Data);
		if (TestNotNull(TEXT("The node emits the In Bounds selector"), Selector))
		{
			TestEqual(TEXT("On the Selector pin"), Inverted.Pin, FName(TEXT("Selector")));
			TestTrue(TEXT("Of the Selector type"), Selector->GetDataTypeId() == FPCGUtilsSelectorDataTypeInfo::AsId());
			TestTrue(TEXT("Carrying Invert"), Selector->bInvert);
			TestTrue(TEXT("With the node's Containment"), Selector->Containment == EPCGUtilsSelectorContainment::AnyPart);
			TestEqual(TEXT("And the Bounds pin's points"), Selector->PointData.Num(), 1);
		}
	}

	// What comes out of each Selector | To node is the domain's wrapper, holding the selector and the node's conversion.
	{
		const FPCGTaggedData Out = ConvertSelector<UPCGSelectorToVoxelSettings>(Inverted.Data, [](UPCGSelectorToVoxelSettings& Settings)
		{
			Settings.Conversion.CellPoints = EPCGVoxelCellPoints::Center;
		});
		const UPCGVoxelPointSelectorData* Wrapper = Cast<UPCGVoxelPointSelectorData>(Out.Data);
		if (TestNotNull(TEXT("To Voxel: emits a voxel selector"), Wrapper))
		{
			TestEqual(TEXT("On the Selector pin"), Out.Pin, FName(TEXT("Selector")));
			TestTrue(TEXT("Invert goes into the voxel selector's own flag"), Wrapper->bInvert);
			TestTrue(TEXT("The Conversion is carried"), Wrapper->Conversion.CellPoints == EPCGVoxelCellPoints::Center);
			TestTrue(TEXT("Holding the selector it was given"), Wrapper->PointSelector == Inverted.Data);
		}
	}
	{
		const FPCGTaggedData Out = ConvertSelector<UPCGSelectorToDynMeshSettings>(Inverted.Data, [](UPCGSelectorToDynMeshSettings& Settings)
		{
			Settings.Priority = 5;
			Settings.Conversion.TrianglePoints = EPCGUtilsDynMeshTrianglePoints::Vertices;
			Settings.Conversion.Match = EPCGUtilsElementPointMatch::All;
		});
		const UPCGUtilsDynMeshPointSelectorData* Wrapper = Cast<UPCGUtilsDynMeshPointSelectorData>(Out.Data);
		if (TestNotNull(TEXT("To DynMesh: emits a DynMesh selector"), Wrapper))
		{
			TestEqual(TEXT("On the DynMesh selector output pin"), Out.Pin, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
			TestTrue(TEXT("Invert goes into the DynMesh selector's own flag"), Wrapper->bInvertSelection);
			TestEqual(TEXT("Priority is the node's"), Wrapper->Priority, 5);
			TestTrue(TEXT("The Conversion is carried"),
				Wrapper->Conversion.TrianglePoints == EPCGUtilsDynMeshTrianglePoints::Vertices && Wrapper->Conversion.Match == EPCGUtilsElementPointMatch::All);
		}
	}
	{
		const FPCGTaggedData Out = ConvertSelector<UPCGSelectorToGCSettings>(Inverted.Data, [](UPCGSelectorToGCSettings& Settings)
		{
			Settings.Conversion.BonePoints = EPCGUtilsGeometryCollectionBonePoints::BoundsCorners;
		});
		const UPCGUtilsGeometryCollectionPointSelectorData* Wrapper = Cast<UPCGUtilsGeometryCollectionPointSelectorData>(Out.Data);
		if (TestNotNull(TEXT("To GC: emits a GC selection"), Wrapper))
		{
			TestEqual(TEXT("On the GC selection output pin"), Out.Pin, PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin);
			TestTrue(TEXT("Invert goes into the GC selection's own flag"), Wrapper->bInvertSelection);
			TestTrue(TEXT("The Conversion is carried"), Wrapper->Conversion.BonePoints == EPCGUtilsGeometryCollectionBonePoints::BoundsCorners);
		}
	}

	// One selector per input, in order, each with its input's tags; anything that is not a Selector is refused by name.
	{
		UPCGSelectorToVoxelSettings* Settings = NewObject<UPCGSelectorToVoxelSettings>();
		FPCGDataCollection Input;
		const FPCGTaggedData PlainOut = RunNode([](UPCGSelectorInBoundsSettings&) {});
		const UPCGData* Plain = PlainOut.Data.Get();
		for (const UPCGData* Each : { Inverted.Data.Get(), Plain })
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = PCGUtilsSelectorPins::SelectorLabel;
			Tagged.Data = Each;
			Tagged.Tags.Add(Each == Plain ? TEXT("Plain") : TEXT("Inverted"));
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 32 && !Element->Execute(Context.Get()); ++Iteration) {}
		const TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;
		if (TestEqual(TEXT("Two selectors in, two voxel selectors out"), Outputs.Num(), 2))
		{
			TestTrue(TEXT("In input order, with the input's tags"), Outputs[0].Tags.Contains(TEXT("Inverted")) && Outputs[1].Tags.Contains(TEXT("Plain")));
			const UPCGVoxelPointSelectorData* Second = Cast<UPCGVoxelPointSelectorData>(Outputs[1].Data);
			TestTrue(TEXT("Each with its own selector's Invert"), Second && !Second->bInvert);
		}

		AddExpectedError(TEXT("Selector input 0 is PCGPointArrayData; the Selector pin takes Selector data only"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNull(TEXT("Points on the Selector pin: nothing comes out"), ConvertSelector<UPCGSelectorToVoxelSettings>(Bounds).Data.Get());
	}

	// End to end through the voxel nodes: Selector | In Bounds -> Selector | To Voxel -> Voxel | Pattern -> Voxel | Apply Patterns.
	{
		const FPCGTaggedData Selector = ConvertSelector<UPCGSelectorToVoxelSettings>(RunNode([](UPCGSelectorInBoundsSettings&) {}).Data);
		UPCGVoxelPatternSettings* PatternSettings = NewObject<UPCGVoxelPatternSettings>();
		PatternSettings->Pattern = Strip(FIntVector(1));
		const UPCGVoxelPatternData* Pattern = FirstOutput<UPCGVoxelPatternData>(Run(PatternSettings, { { PCGVoxelSelectorPins::SelectorLabel, Selector.Data } }));
		if (TestNotNull(TEXT("Voxel | Pattern takes the selector on its Selector pin"), Pattern))
		{
			TestEqual(TEXT("And keeps it"), Pattern->Selectors.Num(), 1);
			TArray<FIntVector> Row;
			for (int32 X = 0; X < 4; ++X)
			{
				Row.Add(FIntVector(X, 0, 0));
			}
			UPCGVoxelApplyPatternsSettings* Apply = NewObject<UPCGVoxelApplyPatternsSettings>();
			int32 Chunks = 0;
			for (const FPCGTaggedData& Output : Run(Apply, { { PCGPinConstants::DefaultInputLabel, MakeVoxels(Row) }, { PCGVoxelPatternPins::PatternsLabel, Pattern } }))
			{
				if (Output.Pin != TEXT("Unmatched"))
				{
					const UPCGBasePointData* Out = Cast<UPCGBasePointData>(Output.Data);
					Chunks = Out ? Out->GetNumPoints() : 0;
				}
			}
			TestEqual(TEXT("The box from -60 to 160 limits the pattern to two cells"), Chunks, 2);
		}
		const TArray<FPCGPinProperties> PatternInputs = GetDefault<UPCGVoxelPatternSettings>()->AllInputPinProperties();
		const FPCGPinProperties* SelectorPin = PatternInputs.FindByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == FName(TEXT("Selector")); });
		if (TestNotNull(TEXT("Voxel | Pattern keeps its Selector pin"), SelectorPin))
		{
			TestTrue(TEXT("Which is a Voxel Selector pin"), SelectorPin->AllowedTypes == FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId()));
		}
	}

	// A Match Fraction outside 0 to 1 is refused on the node that owns it, by name; nothing is emitted.
	{
		AddExpectedError(TEXT("Selector | To DynMesh: Conversion > Match Fraction is 1.5; expected a value from 0 to 1"), EAutomationExpectedErrorFlags::Contains, 1);
		const FPCGTaggedData Out = ConvertSelector<UPCGSelectorToDynMeshSettings>(Inverted.Data, [](UPCGSelectorToDynMeshSettings& Settings)
		{
			Settings.Conversion.Match = EPCGUtilsElementPointMatch::AtLeastFraction;
			Settings.Conversion.MatchFraction = 1.5;
		});
		TestNull(TEXT("No selector comes out"), Out.Data.Get());
	}

#if WITH_EDITOR
	// The palette: each node once. No per-domain entries.
	{
		const UPCGSelectorInBoundsSettings* Default = GetDefault<UPCGSelectorInBoundsSettings>();
		TestEqual(TEXT("In Bounds has no preconfigured entries"), Default->GetPreconfiguredInfo().Num(), 0);
		TestFalse(TEXT("So it is in the palette as itself"), Default->OnlyExposePreconfiguredSettings());
		TestEqual(TEXT("And its title carries no domain"), Default->GetAdditionalTitleInformation(), FString());
		TestEqual(TEXT("To Voxel title"), GetDefault<UPCGSelectorToVoxelSettings>()->GetDefaultNodeTitle().ToString(), FString(TEXT("Selector | To Voxel")));
		TestEqual(TEXT("To DynMesh title"), GetDefault<UPCGSelectorToDynMeshSettings>()->GetDefaultNodeTitle().ToString(), FString(TEXT("Selector | To DynMesh")));
		TestEqual(TEXT("To GC title"), GetDefault<UPCGSelectorToGCSettings>()->GetDefaultNodeTitle().ToString(), FString(TEXT("Selector | To GC")));
		FName Icon;
		TestTrue(TEXT("The To nodes are drawn compact, with the conversion arrow"),
			GetDefault<UPCGSelectorToDynMeshSettings>()->ShouldDrawNodeCompact() && GetDefault<UPCGSelectorToDynMeshSettings>()->GetCompactNodeIcon(Icon) && !Icon.IsNone());
	}
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsConstantVoxelTest,
	"PCGUtils.Selectors.Constant.Voxel", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsSelectorsConstantVoxelTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsVoxelTests;
	const int32 BuildsBefore = FPCGUtilsElementPoints::GetTotalPointDataBuildCount();
	TArray<FIntVector> Row;
	for (int32 X = 0; X < 4; ++X)
	{
		Row.Add(FIntVector(X, 0, 0));
	}
	const FPCGVoxelPattern Single = Strip(FIntVector(1));

	// Alone on a pattern's pin.
	TestEqual(TEXT("All: every cell"), CountChunks(Row, Single, WrapForVoxel(MakeConstant(true))), 4);
	TestEqual(TEXT("None: no cell (unlike an unconnected pin)"), CountChunks(Row, Single, WrapForVoxel(MakeConstant(false))), 0);
	TestEqual(TEXT("None inverted: every cell"), CountChunks(Row, Single, WrapForVoxel(MakeConstant(false), FPCGVoxelPointConversion(), true)), 4);
	TestEqual(TEXT("All inverted: no cell"), CountChunks(Row, Single, WrapForVoxel(MakeConstant(true), FPCGVoxelPointConversion(), true)), 0);

	// Beside another selector on one pin: a cell is selected when any of them selects it.
	auto CountWithTwo = [&](const UPCGVoxelSelectorData* A, const UPCGVoxelSelectorData* B)
	{
		UPCGVoxelPatternData* PatternData = NewObject<UPCGVoxelPatternData>();
		PatternData->Pattern = Single;
		PatternData->Selectors = { A, B };
		UPCGVoxelApplyPatternsSettings* Settings = NewObject<UPCGVoxelApplyPatternsSettings>();
		for (const FPCGTaggedData& Output : Run(Settings, { { PCGPinConstants::DefaultInputLabel, MakeVoxels(Row) }, { PCGVoxelPatternPins::PatternsLabel, PatternData } }))
		{
			if (Output.Pin != TEXT("Unmatched"))
			{
				const UPCGBasePointData* Out = Cast<UPCGBasePointData>(Output.Data);
				return Out ? Out->GetNumPoints() : -1;
			}
		}
		return -1;
	};
	const UPCGVoxelSelectorData* TwoCells = WrapForVoxel(MakeInBounds(FVector(50.0, 0.0, 0.0), FVector(110.0, 60.0, 60.0), EPCGUtilsSelectorContainment::Center));
	TestEqual(TEXT("None beside In Bounds: what In Bounds selects"), CountWithTwo(WrapForVoxel(MakeConstant(false)), TwoCells), 2);
	TestEqual(TEXT("All beside In Bounds: every cell"), CountWithTwo(WrapForVoxel(MakeConstant(true)), TwoCells), 4);

	// Any cell coordinate, filled or empty, gets the one answer.
	{
		FPCGVoxelGrid Grid;
		Grid.PointFirst = Row;
		Grid.PointSpan.Init(FIntVector(1), Row.Num());
		Grid.PointUsed.Init(true, Row.Num());
		Grid.BuildCells();
		const TSharedPtr<FPCGVoxelSelectorOperation> All = WrapForVoxel(MakeConstant(true))->CreateOperation(nullptr, Grid);
		const TSharedPtr<FPCGVoxelSelectorOperation> None = WrapForVoxel(MakeConstant(false))->CreateOperation(nullptr, Grid);
		if (TestTrue(TEXT("Both prepare against a grid"), All.IsValid() && None.IsValid()))
		{
			TestTrue(TEXT("All: a filled cell"), All->Test(FIntVector(1, 0, 0)));
			TestTrue(TEXT("All: an empty cell far away"), All->Test(FIntVector(-40, 7, 3)));
			TestFalse(TEXT("None: a filled cell"), None->Test(FIntVector(1, 0, 0)));
			TestFalse(TEXT("None: an empty cell"), None->Test(FIntVector(0, 1, 0)));
		}
	}

	// Through the node onto a voxel process's Selector pin: None really stops the process; All is the same as nothing connected.
	{
		auto ConstantNode = [](EPCGUtilsSelectorConstant Selects) -> const UPCGData*
		{
			UPCGSelectorConstantSettings* Settings = NewObject<UPCGSelectorConstantSettings>();
			Settings->Selects = Selects;
			const TArray<FPCGTaggedData> Outputs = Run(Settings, {});
			return Outputs.IsEmpty() ? nullptr : ConvertSelector<UPCGSelectorToVoxelSettings>(Outputs[0].Data).Data.Get();
		};
		auto ExtrudedCells = [&](const UPCGData* Selector)
		{
			UPCGVoxelExtrudeSettings* Settings = NewObject<UPCGVoxelExtrudeSettings>();
			TArray<TPair<FName, const UPCGData*>> Inputs = { { PCGPinConstants::DefaultInputLabel, MakeVoxels(Row) } };
			if (Selector)
			{
				Inputs.Add({ PCGVoxelSelectorPins::SelectorLabel, Selector });
			}
			const UPCGBasePointData* Out = FirstOutput<UPCGBasePointData>(Run(Settings, Inputs));
			return Out ? Out->GetNumPoints() : -1;
		};
		const UPCGData* AllSelector = ConstantNode(EPCGUtilsSelectorConstant::All);
		const UPCGData* NoneSelector = ConstantNode(EPCGUtilsSelectorConstant::None);
		const UPCGVoxelPointSelectorData* NoneWrapper = Cast<UPCGVoxelPointSelectorData>(NoneSelector);
		if (TestNotNull(TEXT("Selector | None, converted, is a voxel selector"), NoneWrapper))
		{
			const UPCGUtilsConstantPointSelectorData* Held = Cast<UPCGUtilsConstantPointSelectorData>(NoneWrapper->PointSelector);
			TestTrue(TEXT("Holding the constant point selector, set to nothing"), Held && !Held->bSelectAll);
		}
		TestEqual(TEXT("Extrude, nothing connected: every cell grows"), ExtrudedCells(nullptr), 8);
		TestEqual(TEXT("Extrude, Selector | All: every cell grows"), ExtrudedCells(AllSelector), 8);
		TestEqual(TEXT("Extrude, Selector | None: no cell grows"), ExtrudedCells(NoneSelector), 4);
	}

#if WITH_EDITOR
	// The palette: Selector | All and Selector | None, once each; an entry sets Selects.
	{
		const UPCGSelectorConstantSettings* Default = GetDefault<UPCGSelectorConstantSettings>();
		TestTrue(TEXT("Only the entries are in the palette"), Default->OnlyExposePreconfiguredSettings());
		TestEqual(TEXT("No input pins but the overrides pin"), Default->AllInputPinProperties().FilterByPredicate(
			[](const FPCGPinProperties& Pin) { return Pin.Label != PCGPinConstants::DefaultParamsLabel && Pin.Label != PCGPinConstants::DefaultExecutionDependencyLabel; }).Num(), 0);
		const TArray<FPCGPreConfiguredSettingsInfo> Entries = Default->GetPreconfiguredInfo();
		const TCHAR* Labels[] = { TEXT("Selector | All"), TEXT("Selector | None") };
		if (TestEqual(TEXT("Two entries"), Entries.Num(), 2))
		{
			for (int32 Index = 0; Index < 2; ++Index)
			{
				TestEqual(TEXT("Entry label"), Entries[Index].Label.ToString(), FString(Labels[Index]));
				UPCGSelectorConstantSettings* Placed = NewObject<UPCGSelectorConstantSettings>();
				Placed->ApplyPreconfiguredSettings(Entries[Index]);
				TestTrue(TEXT("Placing an entry sets Selects"), Placed->Selects == (Index == 0 ? EPCGUtilsSelectorConstant::All : EPCGUtilsSelectorConstant::None));
				TestEqual(TEXT("The title follows Selects"), Placed->GetDefaultNodeTitle().ToString(), FString(Labels[Index]));
			}
		}
	}
#endif

	TestEqual(TEXT("All and None never made point data"), FPCGUtilsElementPoints::GetTotalPointDataBuildCount(), BuildsBefore);
	return true;
}

#endif // WITH_AUTOMATION_TESTS
