// Copyright Max Harris
//
// Compound selectors unified (2026-12-09): one AND / OR / NOT node per selector family over the shared core in
// Compound/PCGUtilsCompoundSelectors.h. Truth tables for the Voxel and Selector families (the DynMesh family's are
// PCGUtils.DynMesh.SelectorSemantics.*, the GC family's PCGUtils.Selectors.GC.Compound), the exact NOT arity error,
// hard-typed pins, the Selector | To conversion onto the typed pins, cache identity without Priority, the redirects of
// the moved DynMesh node, the palette, and the deprecated GC | Select | Logic.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Compound/PCGDynMeshCompoundSelector.h"
#include "Compound/PCGGeometryCollectionCompoundSelector.h"
#include "Compound/PCGUtilsCompoundPointSelector.h"
#include "Compound/PCGVoxelCompoundSelector.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Elements/PCGSelectorConstant.h"
#include "Elements/PCGSelectorConversions.h"
#include "Elements/PCGVoxelApplyPatterns.h"
#include "Elements/PCGVoxelPattern.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGGeometryCollectionSelectionLogic.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsSelectorsTestHelpers.h"
#include "Selectors/PCGVoxelSelector.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "Voxel/PCGVoxelPatterns.h"

namespace PCGUtilsSelectorsCompoundTests
{
	using namespace PCGUtilsSelectorsTests;
	using EMode = EPCGUtilsCompoundSelectorMode;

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

	/** How many of the four cells in a row (centres at X 0, 100, 200, 300) Selector selects, through Voxel | Apply Patterns. */
	int32 CountCells(const UPCGVoxelSelectorData* Selector)
	{
		TArray<FIntVector> Row;
		for (int32 X = 0; X < 4; ++X)
		{
			Row.Add(FIntVector(X, 0, 0));
		}
		UPCGVoxelPatternData* PatternData = NewObject<UPCGVoxelPatternData>();
		PatternData->Pattern.Boxes[0].Span = FIntVector(1);
		PatternData->Pattern.Turns = EPCGVoxelRuleTurns::Exact;
		PatternData->Selectors.Add(Selector);
		PatternData->SelectorScope = EPCGVoxelPatternSelectorScope::Cells;

		UPCGVoxelApplyPatternsSettings* Settings = NewObject<UPCGVoxelApplyPatternsSettings>();
		for (const FPCGTaggedData& Output : Run(Settings, {
			{ PCGPinConstants::DefaultInputLabel, MakeVoxels(Row) },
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

	/** Cells 0 and 1 (box from -60 to 160 on X, centres only). */
	UPCGUtilsInBoundsPointSelectorData* CellsA() { return MakeInBounds(FVector(50.0, 0.0, 0.0), FVector(110.0, 60.0, 60.0), EPCGUtilsSelectorContainment::Center); }
	/** Cells 1 and 2. */
	UPCGUtilsInBoundsPointSelectorData* CellsB() { return MakeInBounds(FVector(150.0, 0.0, 0.0), FVector(110.0, 60.0, 60.0), EPCGUtilsSelectorContainment::Center); }

	template<typename TSettings, typename TData>
	const TData* RunCompound(EMode Mode, FName Pin, const TArray<const UPCGData*>& Inputs, TFunctionRef<void(TSettings&)> Edit = [](TSettings&) {})
	{
		TSettings* Settings = NewObject<TSettings>();
		Settings->Mode = Mode;
		Edit(*Settings);
		TArray<TPair<FName, const UPCGData*>> Pins;
		for (const UPCGData* Input : Inputs)
		{
			Pins.Emplace(Pin, Input);
		}
		return FirstOutput<TData>(Run(Settings, Pins));
	}

	const UPCGUtilsCompoundPointSelectorData* SelectorCompound(EMode Mode, const TArray<const UPCGData*>& Inputs)
	{
		return RunCompound<UPCGUtilsCompoundPointSelectorSettings, UPCGUtilsCompoundPointSelectorData>(Mode, PCGUtilsCompoundSelectors::SelectorsInputPin, Inputs);
	}

	const UPCGVoxelCompoundSelectorData* VoxelCompound(EMode Mode, const TArray<const UPCGData*>& Inputs, bool bInvert = false)
	{
		return RunCompound<UPCGVoxelCompoundSelectorSettings, UPCGVoxelCompoundSelectorData>(Mode, PCGUtilsCompoundSelectors::SelectorsInputPin, Inputs,
			[bInvert](UPCGVoxelCompoundSelectorSettings& Settings) { Settings.bInvert = bInvert; });
	}

	/** AddExpectedError takes a regular expression; node titles are full of pipes. */
	FString Literal(const FString& Text)
	{
		FString Out;
		for (const TCHAR Char : Text)
		{
			if (FCString::Strchr(TEXT("\\^$.|?*+()[]{}"), Char))
			{
				Out.AppendChar(TEXT('\\'));
			}
			Out.AppendChar(Char);
		}
		return Out;
	}

	/** A graph node of Class with its first output pin, or the named one. */
	UPCGNode* AddNode(UPCGGraph* Graph, UClass* Class)
	{
		UPCGSettings* Settings = nullptr;
		return Graph->AddNodeOfType(Class, Settings);
	}

	bool PinsAreConnected(const UPCGPin* From, const UPCGPin* To)
	{
		if (!From || !To)
		{
			return false;
		}
		for (const TObjectPtr<UPCGEdge>& Edge : From->Edges)
		{
			if (Edge && Edge->GetOtherPin(From) == To)
			{
				return true;
			}
		}
		return false;
	}

	/** What UPCGEditorGraphSchema::TryCreateConnectionInternal does when a wire needs a conversion (as in PCGUtils.Selectors.Conversions). */
	TOptional<TArray<UPCGNode*>> InsertConversion(UPCGGraph* Graph, UPCGPin* UpstreamPin, UPCGPin* DownstreamPin)
	{
		const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
		const FPCGDataTypeIdentifier UpstreamTypes = UpstreamPin->GetCurrentTypesID();
		const FPCGDataTypeIdentifier DownstreamTypes = DownstreamPin->GetCurrentTypesID();
		for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			TOptional<TArray<UPCGNode*>> Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, DownstreamPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				return Added;
			}
		}
		for (const FPCGDataTypeBaseId& Id : DownstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			TOptional<TArray<UPCGNode*>> Added = Info ? Info->AddConversionNodesFrom(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, DownstreamPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				return Added;
			}
		}
		return {};
	}

	struct FFamily
	{
		const TCHAR* Name;
		UClass* SettingsClass;
		FName InputPin;
		FName OutputPin;
		FPCGDataTypeBaseId Type;
		/** The Selector | To node a Selector dropped on this family's pin brings in, or null for the Selector family. */
		UClass* ConverterClass;
	};

	TArray<FFamily> Families()
	{
		return {
			{ TEXT("DynMesh"), UPCGDynMeshCompoundSelectorSettings::StaticClass(), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin,
				PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToDynMeshSettings::StaticClass() },
			{ TEXT("GC"), UPCGGeometryCollectionCompoundSelectorSettings::StaticClass(), PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
				PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin, FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToGCSettings::StaticClass() },
			{ TEXT("Voxel"), UPCGVoxelCompoundSelectorSettings::StaticClass(), PCGUtilsCompoundSelectors::SelectorsInputPin,
				PCGVoxelSelectorPins::SelectorLabel, FPCGVoxelSelectorDataTypeInfo::AsId(), UPCGSelectorToVoxelSettings::StaticClass() },
			{ TEXT("Selector"), UPCGUtilsCompoundPointSelectorSettings::StaticClass(), PCGUtilsCompoundSelectors::SelectorsInputPin,
				PCGUtilsSelectorPins::SelectorLabel, FPCGUtilsSelectorDataTypeInfo::AsId(), nullptr },
		};
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Selector | AND / OR / NOT, combined per element of the domain it is converted to (here voxel cells).
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundSelectorTruthTableTest,
	"PCGUtils.Selectors.Compound.SelectorTruthTable", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundSelectorTruthTableTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	TestEqual(TEXT("A selects cells 0 and 1"), CountCells(WrapForVoxel(CellsA())), 2);
	TestEqual(TEXT("B selects cells 1 and 2"), CountCells(WrapForVoxel(CellsB())), 2);

	struct FCase { const TCHAR* Name; EMode Mode; TArray<const UPCGData*> Inputs; int32 Expected; };
	UPCGUtilsInBoundsPointSelectorData* InvertedA = CellsA();
	InvertedA->bInvert = true;
	const TArray<FCase> Cases = {
		{ TEXT("AND(A, B): cell 1"), EMode::And, { CellsA(), CellsB() }, 1 },
		{ TEXT("OR(A, B): cells 0 to 2"), EMode::Or, { CellsA(), CellsB() }, 3 },
		{ TEXT("NOT(A): cells 2 and 3"), EMode::Not, { CellsA() }, 2 },
		{ TEXT("AND(A): A"), EMode::And, { CellsA() }, 2 },
		{ TEXT("OR(!A, B): cells 1 to 3 (an input's own Invert applies first)"), EMode::Or, { InvertedA, CellsB() }, 3 },
		{ TEXT("AND(All, A): A"), EMode::And, { MakeConstant(true), CellsA() }, 2 },
		{ TEXT("OR(None, A): A"), EMode::Or, { MakeConstant(false), CellsA() }, 2 },
		{ TEXT("NOT(None): every cell"), EMode::Not, { MakeConstant(false) }, 4 },
	};
	for (const FCase& Case : Cases)
	{
		const UPCGUtilsCompoundPointSelectorData* Compound = SelectorCompound(Case.Mode, Case.Inputs);
		if (TestNotNull(*FString::Printf(TEXT("%s: the node emits a Selector"), Case.Name), Compound))
		{
			TestTrue(*FString::Printf(TEXT("%s: of the Selector type"), Case.Name), Compound->GetDataTypeId() == FPCGUtilsSelectorDataTypeInfo::AsId());
			TestEqual(Case.Name, CountCells(WrapForVoxel(Compound)), Case.Expected);
		}
	}

	// Nested, and De Morgan.
	const UPCGUtilsCompoundPointSelectorData* NotAnd = SelectorCompound(EMode::Not, { SelectorCompound(EMode::And, { CellsA(), CellsB() }) });
	if (TestNotNull(TEXT("NOT(AND(A, B))"), NotAnd))
	{
		TestEqual(TEXT("NOT(AND(A, B)): every cell but 1"), CountCells(WrapForVoxel(NotAnd)), 3);
	}

	// Constant answers fold: no wrapper has to look at a cell.
	const UPCGUtilsCompoundPointSelectorData* AllAndNone = SelectorCompound(EMode::And, { MakeConstant(true), MakeConstant(false) });
	const UPCGUtilsCompoundPointSelectorData* AllOrNone = SelectorCompound(EMode::Or, { MakeConstant(true), MakeConstant(false) });
	const UPCGUtilsCompoundPointSelectorData* AllAndA = SelectorCompound(EMode::And, { MakeConstant(true), CellsA() });
	if (TestNotNull(TEXT("AND(All, None)"), AllAndNone) && TestNotNull(TEXT("OR(All, None)"), AllOrNone) && TestNotNull(TEXT("AND(All, A)"), AllAndA))
	{
		TestTrue(TEXT("AND(All, None) answers None without a look"), AllAndNone->GetConstantAnswer() == TOptional<bool>(false));
		TestTrue(TEXT("OR(All, None) answers All without a look"), AllOrNone->GetConstantAnswer() == TOptional<bool>(true));
		TestFalse(TEXT("AND(All, A) has no constant answer"), AllAndA->GetConstantAnswer().IsSet());
	}

	// The same through Selector | To Voxel, as the graph runs it once the editor inserts that node.
	const FPCGTaggedData Converted = ConvertSelector<UPCGSelectorToVoxelSettings>(SelectorCompound(EMode::And, { CellsA(), CellsB() }));
	if (const UPCGVoxelSelectorData* VoxelSelector = Cast<UPCGVoxelSelectorData>(Converted.Data);
		TestNotNull(TEXT("Selector | To Voxel converts the compound"), VoxelSelector))
	{
		TestEqual(TEXT("Converted AND(A, B): cell 1"), CountCells(VoxelSelector), 1);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Voxel | Select | AND / OR / NOT.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundVoxelTruthTableTest,
	"PCGUtils.Selectors.Compound.VoxelTruthTable", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundVoxelTruthTableTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	struct FCase { const TCHAR* Name; EMode Mode; TArray<const UPCGData*> Inputs; bool bInvert; int32 Expected; };
	const TArray<FCase> Cases = {
		{ TEXT("AND(A, B): cell 1"), EMode::And, { WrapForVoxel(CellsA()), WrapForVoxel(CellsB()) }, false, 1 },
		{ TEXT("OR(A, B): cells 0 to 2"), EMode::Or, { WrapForVoxel(CellsA()), WrapForVoxel(CellsB()) }, false, 3 },
		{ TEXT("NOT(A): cells 2 and 3"), EMode::Not, { WrapForVoxel(CellsA()) }, false, 2 },
		{ TEXT("AND(A, B) with the node's Invert: every cell but 1"), EMode::And, { WrapForVoxel(CellsA()), WrapForVoxel(CellsB()) }, true, 3 },
		{ TEXT("OR(!A, B): cells 1 to 3"), EMode::Or, { WrapForVoxel(CellsA(), FPCGVoxelPointConversion(), true), WrapForVoxel(CellsB()) }, false, 3 },
	};
	for (const FCase& Case : Cases)
	{
		const UPCGVoxelCompoundSelectorData* Compound = VoxelCompound(Case.Mode, Case.Inputs, Case.bInvert);
		if (TestNotNull(*FString::Printf(TEXT("%s: the node emits a Voxel Selector"), Case.Name), Compound))
		{
			TestEqual(Case.Name, CountCells(Compound), Case.Expected);
		}
	}
	const UPCGVoxelCompoundSelectorData* Inner = VoxelCompound(EMode::Or, { WrapForVoxel(CellsA()), WrapForVoxel(CellsB()) });
	const UPCGVoxelCompoundSelectorData* Outer = Inner ? VoxelCompound(EMode::Not, { Inner }) : nullptr;
	if (TestNotNull(TEXT("NOT(OR(A, B))"), Outer))
	{
		TestEqual(TEXT("NOT(OR(A, B)): cell 3"), CountCells(Outer), 1);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// NOT takes exactly one input, and says so exactly; AND / OR need at least one.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundNotArityTest,
	"PCGUtils.Selectors.Compound.NotArityError", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundNotArityTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	auto Expect = [this](const TCHAR* Title, const TCHAR* Pin)
	{
		// Anchored on the "]: " that ends the log prefix: "Select | NOT: ..." is also the tail of "Voxel | Select | NOT: ...".
		AddExpectedError(TEXT("\\]: ") + Literal(FString::Printf(TEXT("%s: NOT takes exactly one selector on its '%s' pin; 2 are connected. Use AND or OR to combine several, then NOT the result."),
			Title, Pin)), EAutomationExpectedErrorFlags::Contains, 1);
	};
	Expect(TEXT("Select | NOT"), TEXT("Selectors"));
	Expect(TEXT("GC | Select | NOT"), TEXT("Selection"));
	Expect(TEXT("Voxel | Select | NOT"), TEXT("Selectors"));
	Expect(TEXT("Selector | NOT"), TEXT("Selectors"));

	// Two different selectors: the same object wired twice is one input (GetInputFactories keeps each once).
	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	UPCGDynMeshNormalSelectionFactoryData* Side = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	Side->ReferenceDirection = FVector::ForwardVector;
	TestNull(TEXT("Select | NOT with two inputs emits nothing"), RunCompound<UPCGDynMeshCompoundSelectorSettings, UPCGUtilsDynMeshSelectionFactoryData>(
		EMode::Not, PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, { Up, Side }));
	TestNotNull(TEXT("Select | NOT with the same selector wired twice is one input, and runs"), RunCompound<UPCGDynMeshCompoundSelectorSettings, UPCGUtilsDynMeshSelectionFactoryData>(
		EMode::Not, PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, { Up, Up }));
	TestNull(TEXT("GC | Select | NOT with two inputs emits nothing"), RunCompound<UPCGGeometryCollectionCompoundSelectorSettings, UPCGUtilsGeometryCollectionSelectionFactoryData>(
		EMode::Not, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, { WrapForGC(MakeConstant(true)), WrapForGC(MakeConstant(false)) }));
	TestNull(TEXT("Voxel | Select | NOT with two inputs emits nothing"), VoxelCompound(EMode::Not, { WrapForVoxel(CellsA()), WrapForVoxel(CellsB()) }));
	TestNull(TEXT("Selector | NOT with two inputs emits nothing"), SelectorCompound(EMode::Not, { CellsA(), CellsB() }));

	// The counts themselves, and the empty case (a required pin left empty never runs the node, so asked directly).
	FText Error;
	TestTrue(TEXT("NOT with one input is valid"), PCGUtilsCompoundSelectors::ValidateInputCount(EMode::Not, 1, TEXT("Selectors"), FText::FromString(TEXT("Selector | NOT")), Error));
	TestFalse(TEXT("NOT with none is not"), PCGUtilsCompoundSelectors::ValidateInputCount(EMode::Not, 0, TEXT("Selectors"), FText::FromString(TEXT("Selector | NOT")), Error));
	TestEqual(TEXT("NOT with none names the count"), Error.ToString(),
		FString(TEXT("Selector | NOT: NOT takes exactly one selector on its 'Selectors' pin; 0 are connected. Use AND or OR to combine several, then NOT the result.")));
	TestTrue(TEXT("AND with three inputs is valid"), PCGUtilsCompoundSelectors::ValidateInputCount(EMode::And, 3, TEXT("Selectors"), FText::FromString(TEXT("Selector | AND")), Error));
	TestFalse(TEXT("OR with none is not"), PCGUtilsCompoundSelectors::ValidateInputCount(EMode::Or, 0, TEXT("Selection"), FText::FromString(TEXT("GC | Select | OR")), Error));
	TestEqual(TEXT("OR with none says the pin is empty"), Error.ToString(),
		FString(TEXT("GC | Select | OR: OR needs at least one selector on its 'Selection' pin; none is connected.")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Hard typed: each family's pin takes its own family only; a Selector converts onto the typed pins.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundHardTypedTest,
	"PCGUtils.Selectors.Compound.HardTypedPins", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundHardTypedTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	const TArray<FFamily> All = Families();
	UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	TArray<UPCGNode*> Nodes;
	for (const FFamily& Family : All)
	{
		UPCGNode* Node = AddNode(Graph, Family.SettingsClass);
		if (!TestNotNull(*FString::Printf(TEXT("%s compound added"), Family.Name), Node))
		{
			return false;
		}
		Nodes.Add(Node);
		const UPCGPin* In = Node->GetInputPin(Family.InputPin);
		const UPCGPin* Out = Node->GetOutputPin(Family.OutputPin);
		if (TestNotNull(*FString::Printf(TEXT("%s compound has its '%s' input pin"), Family.Name, *Family.InputPin.ToString()), In) &&
			TestNotNull(*FString::Printf(TEXT("%s compound has its '%s' output pin"), Family.Name, *Family.OutputPin.ToString()), Out))
		{
			TestTrue(*FString::Printf(TEXT("%s input pin is typed to its family"), Family.Name), In->Properties.AllowedTypes == FPCGDataTypeIdentifier(Family.Type));
			TestTrue(*FString::Printf(TEXT("%s input pin takes several"), Family.Name), In->Properties.AllowsMultipleConnections());
			TestTrue(*FString::Printf(TEXT("%s output pin is typed to its family"), Family.Name), Out->Properties.AllowedTypes == FPCGDataTypeIdentifier(Family.Type));
		}
	}

	for (int32 From = 0; From < All.Num(); ++From)
	{
		for (int32 To = 0; To < All.Num(); ++To)
		{
			UPCGPin* Out = Nodes[From]->GetOutputPin(All[From].OutputPin);
			UPCGPin* In = Nodes[To]->GetInputPin(All[To].InputPin);
			if (!Out || !In)
			{
				continue;
			}
			const EPCGDataTypeCompatibilityResult Result = Out->GetCompatibilityWithOtherPin(In);
			const FString Wire = FString::Printf(TEXT("%s compound -> %s compound"), All[From].Name, All[To].Name);
			if (From == To)
			{
				TestEqual(*(Wire + TEXT(": connects as is")), static_cast<int32>(Result), static_cast<int32>(EPCGDataTypeCompatibilityResult::Compatible));
			}
			else if (!All[From].ConverterClass)
			{
				TestEqual(*(Wire + TEXT(": a Selector asks for its Selector | To node")), static_cast<int32>(Result), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireConversion));
			}
			else
			{
				TestEqual(*(Wire + TEXT(": refused")), static_cast<int32>(Result), static_cast<int32>(EPCGDataTypeCompatibilityResult::NotCompatible));
			}
		}
	}

	// Selector | AND dropped on each typed compound: the editor inserts that family's Selector | To node between them.
	for (const FFamily& Family : All)
	{
		if (!Family.ConverterClass)
		{
			continue;
		}
		UPCGGraph* Wiring = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGNode* Upstream = AddNode(Wiring, UPCGUtilsCompoundPointSelectorSettings::StaticClass());
		UPCGNode* Consumer = AddNode(Wiring, Family.SettingsClass);
		UPCGPin* UpstreamPin = Upstream ? Upstream->GetOutputPin(PCGUtilsSelectorPins::SelectorLabel) : nullptr;
		UPCGPin* ConsumerPin = Consumer ? Consumer->GetInputPin(Family.InputPin) : nullptr;
		if (!TestNotNull(*FString::Printf(TEXT("%s: Selector | AND output"), Family.Name), UpstreamPin) || !TestNotNull(*FString::Printf(TEXT("%s: compound input"), Family.Name), ConsumerPin))
		{
			continue;
		}
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Wiring, UpstreamPin, ConsumerPin);
		if (!TestTrue(*FString::Printf(TEXT("%s: one node is inserted"), Family.Name), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
		{
			continue;
		}
		UPCGNode* Inserted = (*Added)[0];
		TestTrue(*FString::Printf(TEXT("%s: it is %s"), Family.Name, *Family.ConverterClass->GetName()), Inserted->GetSettings() && Inserted->GetSettings()->GetClass() == Family.ConverterClass);
		TestTrue(*FString::Printf(TEXT("%s: the Selector goes to its Selector pin"), Family.Name), PinsAreConnected(UpstreamPin, Inserted->GetInputPin(PCGUtilsSelectorPins::SelectorLabel)));
		TestTrue(*FString::Printf(TEXT("%s: its output feeds the compound"), Family.Name), Inserted->GetOutputPins().Num() > 0 && PinsAreConnected(Inserted->GetOutputPins()[0], ConsumerPin));
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Cache identity: the mode and the inputs, never Priority.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundCacheIdentityTest,
	"PCGUtils.Selectors.Compound.CacheIdentity", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundCacheIdentityTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	// The full Crc is the configuration identity (the non-full one carries each object's UID on purpose).
	auto Crc = [](const UPCGData* Data) { return Data->GetOrComputeCrc(/*bFullDataCrc=*/true).GetValue(); };

	UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	UPCGDynMeshNormalSelectionFactoryData* Side = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	Side->ReferenceDirection = FVector::ForwardVector;
	auto DynMesh = [](EMode Mode, TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Children, int32 Priority)
	{
		UPCGDynMeshCompoundSelectorData* Data = NewObject<UPCGDynMeshCompoundSelectorData>();
		Data->Mode = Mode;
		for (const UPCGUtilsDynMeshSelectionFactoryData* Child : Children) { Data->ChildFactories.Add(Child); }
		Data->Priority = Priority;
		return Data;
	};
	TestEqual(TEXT("DynMesh: Priority does not change the Crc"), Crc(DynMesh(EMode::And, { Up, Side }, 0)), Crc(DynMesh(EMode::And, { Up, Side }, 7)));
	TestNotEqual(TEXT("DynMesh: the mode does"), Crc(DynMesh(EMode::And, { Up, Side }, 0)), Crc(DynMesh(EMode::Or, { Up, Side }, 0)));
	TestNotEqual(TEXT("DynMesh: the inputs do"), Crc(DynMesh(EMode::And, { Up, Side }, 0)), Crc(DynMesh(EMode::And, { Up }, 0)));
	TestNotEqual(TEXT("DynMesh: NOT is not AND of the same input"), Crc(DynMesh(EMode::Not, { Up }, 0)), Crc(DynMesh(EMode::And, { Up }, 0)));

	auto Selector = [](EMode Mode, TArray<const UPCGUtilsPointSelectorData*> Children, int32 Priority)
	{
		UPCGUtilsCompoundPointSelectorData* Data = NewObject<UPCGUtilsCompoundPointSelectorData>();
		Data->Mode = Mode;
		for (const UPCGUtilsPointSelectorData* Child : Children) { Data->ChildSelectors.Add(Child); }
		Data->Priority = Priority;
		return Data;
	};
	const UPCGUtilsPointSelectorData* A = CellsA();
	const UPCGUtilsPointSelectorData* B = CellsB();
	TestEqual(TEXT("Selector: Priority does not change the Crc"), Crc(Selector(EMode::Or, { A, B }, 0)), Crc(Selector(EMode::Or, { A, B }, -3)));
	TestNotEqual(TEXT("Selector: the mode does"), Crc(Selector(EMode::Or, { A, B }, 0)), Crc(Selector(EMode::And, { A, B }, 0)));
	TestNotEqual(TEXT("Selector: the inputs do"), Crc(Selector(EMode::Or, { A, B }, 0)), Crc(Selector(EMode::Or, { A }, 0)));

	auto Voxel = [](EMode Mode, TArray<const UPCGVoxelSelectorData*> Children, int32 Priority)
	{
		UPCGVoxelCompoundSelectorData* Data = NewObject<UPCGVoxelCompoundSelectorData>();
		Data->Mode = Mode;
		for (const UPCGVoxelSelectorData* Child : Children) { Data->ChildSelectors.Add(Child); }
		Data->Priority = Priority;
		return Data;
	};
	const UPCGVoxelSelectorData* VA = WrapForVoxel(A);
	const UPCGVoxelSelectorData* VB = WrapForVoxel(B);
	TestEqual(TEXT("Voxel: Priority does not change the Crc"), Crc(Voxel(EMode::And, { VA, VB }, 0)), Crc(Voxel(EMode::And, { VA, VB }, 2)));
	TestNotEqual(TEXT("Voxel: the mode does"), Crc(Voxel(EMode::And, { VA, VB }, 0)), Crc(Voxel(EMode::Not, { VA }, 0)));
	TestNotEqual(TEXT("Voxel: the inputs do"), Crc(Voxel(EMode::Or, { VA, VB }, 0)), Crc(Voxel(EMode::Or, { VB }, 0)));

	auto GC = [](EMode Mode, TArray<const UPCGUtilsGeometryCollectionSelectionFactoryData*> Children, int32 Priority)
	{
		UPCGGeometryCollectionCompoundSelectorData* Data = NewObject<UPCGGeometryCollectionCompoundSelectorData>();
		Data->Mode = Mode;
		for (const UPCGUtilsGeometryCollectionSelectionFactoryData* Child : Children) { Data->ChildFactories.Add(Child); }
		Data->Priority = Priority;
		return Data;
	};
	const UPCGUtilsGeometryCollectionSelectionFactoryData* GA = WrapForGC(A);
	const UPCGUtilsGeometryCollectionSelectionFactoryData* GB = WrapForGC(B);
	TestEqual(TEXT("GC: Priority does not change the Crc"), Crc(GC(EMode::And, { GA, GB }, 0)), Crc(GC(EMode::And, { GA, GB }, 9)));
	TestNotEqual(TEXT("GC: the mode does"), Crc(GC(EMode::And, { GA, GB }, 0)), Crc(GC(EMode::Or, { GA, GB }, 0)));
	TestNotEqual(TEXT("GC: the inputs do"), Crc(GC(EMode::And, { GA, GB }, 0)), Crc(GC(EMode::And, { GA }, 0)));

	// Priority still counts for a leaf selector, whose consumers may order by it.
	UPCGDynMeshNormalSelectionFactoryData* Low = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	UPCGDynMeshNormalSelectionFactoryData* High = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
	High->Priority = 4;
	TestNotEqual(TEXT("A leaf selector's Priority is still in its Crc"), Crc(Low), Crc(High));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The DynMesh node moved from PCGUtilsDynMesh: its old names resolve to the new ones.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundRedirectsTest,
	"PCGUtils.Selectors.Compound.Redirects", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundRedirectsTest::RunTest(const FString&)
{
	struct FRedirect { ECoreRedirectFlags Flags; const TCHAR* Old; const TCHAR* New; };
	const FRedirect Redirects[] = {
		{ ECoreRedirectFlags::Type_Class, TEXT("/Script/PCGUtilsDynMesh.PCGDynMeshSelectionFactoryGroupProviderSettings"), TEXT("/Script/PCGUtilsSelectors.PCGDynMeshCompoundSelectorSettings") },
		{ ECoreRedirectFlags::Type_Class, TEXT("/Script/PCGUtilsDynMesh.PCGDynMeshSelectionFactoryGroupData"), TEXT("/Script/PCGUtilsSelectors.PCGDynMeshCompoundSelectorData") },
		{ ECoreRedirectFlags::Type_Enum, TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionFactoryGroupMode"), TEXT("/Script/PCGUtilsSelectors.EPCGUtilsCompoundSelectorMode") },
	};
	for (const FRedirect& Redirect : Redirects)
	{
		const FCoreRedirectObjectName Redirected = FCoreRedirects::GetRedirectedName(Redirect.Flags, FCoreRedirectObjectName(Redirect.Old));
		TestEqual(*FString::Printf(TEXT("%s redirects"), Redirect.Old), Redirected.ToString(), FString(Redirect.New));
	}

	// The redirect targets are the live classes (a saved node's linker resolves its class through the redirect; the
	// saved assets themselves were checked by loading them, see the overhaul note of 2026-12-09).
	auto Resolve = [](const TCHAR* Old)
	{
		const FString New = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, FCoreRedirectObjectName(Old)).ToString();
		return FindObject<UClass>(nullptr, *New);
	};
	TestTrue(TEXT("The old settings class resolves to the new class"),
		Resolve(TEXT("/Script/PCGUtilsDynMesh.PCGDynMeshSelectionFactoryGroupProviderSettings")) == UPCGDynMeshCompoundSelectorSettings::StaticClass());
	TestTrue(TEXT("The old data class resolves to the new class"),
		Resolve(TEXT("/Script/PCGUtilsDynMesh.PCGDynMeshSelectionFactoryGroupData")) == UPCGDynMeshCompoundSelectorData::StaticClass());
	const FString NewEnum = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Enum,
		FCoreRedirectObjectName(TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshSelectionFactoryGroupMode"))).ToString();
	TestTrue(TEXT("The old enum resolves to the shared enum"), FindObject<UEnum>(nullptr, *NewEnum) == StaticEnum<EPCGUtilsCompoundSelectorMode>());

	// Saved Mode values are by name: the shared enum keeps them.
	const UEnum* Enum = StaticEnum<EPCGUtilsCompoundSelectorMode>();
	TestEqual(TEXT("And keeps its name"), Enum->GetValueByNameString(TEXT("And")), static_cast<int64>(EPCGUtilsCompoundSelectorMode::And));
	TestEqual(TEXT("Or keeps its name"), Enum->GetValueByNameString(TEXT("Or")), static_cast<int64>(EPCGUtilsCompoundSelectorMode::Or));
	TestEqual(TEXT("Not keeps its name"), Enum->GetValueByNameString(TEXT("Not")), static_cast<int64>(EPCGUtilsCompoundSelectorMode::Not));

	// The node keeps its default name, so a placed node's name and the old presets read the same.
	TestEqual(TEXT("The DynMesh compound keeps the old default node name"),
		GetDefault<UPCGDynMeshCompoundSelectorSettings>()->GetDefaultNodeName(), FName(TEXT("DynMeshSelectionFactoryGroup")));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Palette: three entries per family; Select | AND / OR / NOT keep their preset indices; GC | Select | Logic is hidden.
// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCompoundPaletteTest,
	"PCGUtils.Selectors.Compound.Palette", PCGUtilsSelectorsTests::Flags)

bool FPCGUtilsCompoundPaletteTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsCompoundTests;
	const TMap<FString, TArray<FString>> Expected = {
		{ TEXT("DynMesh"), { TEXT("Select | AND"), TEXT("Select | OR"), TEXT("Select | NOT") } },
		{ TEXT("GC"), { TEXT("GC | Select | AND"), TEXT("GC | Select | OR"), TEXT("GC | Select | NOT") } },
		{ TEXT("Voxel"), { TEXT("Voxel | Select | AND"), TEXT("Voxel | Select | OR"), TEXT("Voxel | Select | NOT") } },
		{ TEXT("Selector"), { TEXT("Selector | AND"), TEXT("Selector | OR"), TEXT("Selector | NOT") } },
	};
	const EMode Modes[] = { EMode::And, EMode::Or, EMode::Not };
	for (const FFamily& Family : Families())
	{
		UPCGSettings* Settings = NewObject<UPCGSettings>(GetTransientPackage(), Family.SettingsClass);
		const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
		TestTrue(*FString::Printf(TEXT("%s compound is in the palette"), Family.Name), Settings->bExposeToLibrary);
		TestTrue(*FString::Printf(TEXT("%s compound is offered only as its presets"), Family.Name), Settings->OnlyExposePreconfiguredSettings());
		if (!TestEqual(*FString::Printf(TEXT("%s compound: AND, OR and NOT are three entries"), Family.Name), Presets.Num(), 3))
		{
			continue;
		}
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TestEqual(*FString::Printf(TEXT("%s preset %d label"), Family.Name, Index), Presets[Index].Label.ToString(), Expected[Family.Name][Index]);
			Settings->ApplyPreconfiguredSettings(Presets[Index]);
			const FEnumProperty* ModeProperty = CastField<FEnumProperty>(Family.SettingsClass->FindPropertyByName(TEXT("Mode")));
			if (TestNotNull(*FString::Printf(TEXT("%s has a Mode setting"), Family.Name), ModeProperty))
			{
				const int64 Mode = ModeProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(ModeProperty->ContainerPtrToValuePtr<void>(Settings));
				TestEqual(*FString::Printf(TEXT("%s preset %d sets the mode"), Family.Name, Index), Mode, static_cast<int64>(Modes[Index]));
			}
			TestEqual(*FString::Printf(TEXT("%s preset %d is the node title"), Family.Name, Index), Settings->GetDefaultNodeTitle().ToString(),
				PCGUtilsCompoundSelectors::GetModeTitle(Modes[Index]).ToString());
		}
	}

	// The DynMesh node keeps the preset indices saved graphs carry (two per mode: Selector, then Selection).
	UPCGDynMeshCompoundSelectorSettings* DynMesh = NewObject<UPCGDynMeshCompoundSelectorSettings>();
	for (const TPair<int32, EMode>& Saved : TArray<TPair<int32, EMode>>{ { 0, EMode::And }, { 1, EMode::And }, { 2, EMode::Or }, { 3, EMode::Or }, { 4, EMode::Not }, { 5, EMode::Not } })
	{
		FPCGPreConfiguredSettingsInfo Info;
		Info.PreconfiguredIndex = Saved.Key;
		DynMesh->ApplyPreconfiguredSettings(Info);
		TestEqual(*FString::Printf(TEXT("DynMesh preset index %d keeps its mode"), Saved.Key), static_cast<int32>(DynMesh->Mode), static_cast<int32>(Saved.Value));
	}
	TestTrue(TEXT("Select | AND / OR / NOT still show Selection Domain"), DynMesh->bShowSelectionDomain);

	// Deprecated: hidden from the palette, still loads and runs (PCGUtils.Fracture.Selectors.SelectionLogic keeps checking it).
	const UPCGGeometryCollectionSelectionLogicSettings* Logic = GetDefault<UPCGGeometryCollectionSelectionLogicSettings>();
	TestFalse(TEXT("GC | Select | Logic is hidden from the palette"), Logic->bExposeToLibrary);
	TestTrue(TEXT("GC | Select | Logic is marked deprecated"), UPCGGeometryCollectionSelectionLogicSettings::StaticClass()->HasMetaData(TEXT("DeprecatedNode")));
	TestTrue(TEXT("Its deprecation message points to the new nodes"),
		UPCGGeometryCollectionSelectionLogicSettings::StaticClass()->GetMetaData(TEXT("DeprecationMessage")).Contains(TEXT("GC | Select | AND, OR or NOT")));
	return true;
}

#endif
