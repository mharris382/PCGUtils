// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/PCGBasePointData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Helpers/PCGHelpers.h"
#include "Points/PCGUtilsElementPoints.h"
#include "Elements/Edit/PCGPruneGeometryCollection.h"
#include "Elements/PCGSelectorConstant.h"
#include "Elements/PCGSelectorConversions.h"
#include "Elements/PCGSelectorInBounds.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Elements/PCGVoxelPattern.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Misc/ScopeExit.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Selectors/PCGVoxelSelector.h"
#include "UObject/Package.h"

/*
 * "Drop a wire on a selector pin and the converting node is inserted" (Docs/PCGUtilsSelectors.md, Automatic
 * conversion). Two things are checked for every domain, at every step the editor takes (the registry answer, the pin
 * compatibility the schema reads, and the node insertion the schema performs through
 * FPCGDataTypeInfo::AddConversionNodesFrom):
 *
 * - a Selector dropped on the domain's selector pin gets the Selector | To node, which this module registers;
 * - data another plugin registered a conversion to Selector for gets both nodes, chained. The interop plugin
 *   registers PCGEx filters -> SelectorEx | By Filters; it cannot be built here, so these tests register a stand-in
 *   of the same shape: plain points -> Selector | In Bounds, whose first input pin (Bounds) takes points.
 */
namespace PCGUtilsSelectorsConversionTests
{
	constexpr EAutomationTestFlags ConversionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	struct FConversionDomainCase
	{
		const TCHAR* Name;
		FPCGDataTypeBaseId TargetType;
		TSubclassOf<UPCGSettings> ConverterClass;
		TSubclassOf<UPCGSettings> ConsumerClass;
	};

	TArray<FConversionDomainCase> ConversionDomainCases()
	{
		return {
			{ TEXT("Voxel"), FPCGVoxelSelectorDataTypeInfo::AsId(), UPCGSelectorToVoxelSettings::StaticClass(), UPCGVoxelPatternSettings::StaticClass() },
			{ TEXT("DynMesh"), FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToDynMeshSettings::StaticClass(), UPCGBuildDynMeshSelectionSettings::StaticClass() },
			{ TEXT("GC"), FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToGCSettings::StaticClass(), UPCGPruneGeometryCollectionSettings::StaticClass() },
		};
	}

	FPCGDataTypeBaseId PointTypeId()
	{
		return FPCGDataTypeIdentifier(EPCGDataType::Point).GetId();
	}

	/** Points -> Selector | In Bounds, registered as producing ToType. */
	FPCGUtilsConversion MakeInBoundsConversion(const FPCGDataTypeBaseId& FromType, const FPCGDataTypeBaseId& ToType, bool bExact = false)
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FromType;
		Conversion.bExactFromType = bExact;
		Conversion.ToType = ToType;
		Conversion.SettingsClass = UPCGSelectorInBoundsSettings::StaticClass();
		Conversion.Message = FText::FromString(TEXT("Select in the points' bounds"));
		return Conversion;
	}

	/** What UPCGEditorGraphSchema::TryCreateConnectionInternal does when a wire needs a conversion: the upstream types convert To, else the downstream types convert From. */
	TOptional<TArray<UPCGNode*>> InsertConversion(UPCGGraph* Graph, UPCGPin* UpstreamPin, UPCGPin* DownstreamPin, bool& bOutUpstreamTypeInserted)
	{
		const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
		const FPCGDataTypeIdentifier UpstreamTypes = UpstreamPin->GetCurrentTypesID();
		const FPCGDataTypeIdentifier DownstreamTypes = DownstreamPin->GetCurrentTypesID();
		bOutUpstreamTypeInserted = false;
		for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			TOptional<TArray<UPCGNode*>> Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, DownstreamPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				bOutUpstreamTypeInserted = true;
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

	/** The first input pin of Node whose type is exactly Type. */
	UPCGPin* FindInputPinOfType(UPCGNode* Node, const FPCGDataTypeBaseId& Type)
	{
		for (UPCGPin* Pin : Node->GetInputPins())
		{
			if (Pin && Pin->Properties.AllowedTypes == FPCGDataTypeIdentifier(Type))
			{
				return Pin;
			}
		}
		return nullptr;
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsConversionRegistryTest,
	"PCGUtils.Selectors.Conversions.Registry",
	PCGUtilsSelectorsConversionTests::ConversionTestFlags)

bool FPCGUtilsSelectorsConversionRegistryTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsConversionTests;

	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeIdentifier Points(PointTypeId());
	const int32 BaselineCount = PCGUtilsConversions::Num();

	// Nothing registered: every selector type answers as the engine default does.
	for (const FConversionDomainCase& Case : ConversionDomainCases())
	{
		TestFalse(*FString::Printf(TEXT("%s: no conversion from points before registering"), Case.Name),
			PCGUtilsConversions::FindConversion(Points, Case.TargetType));
		TestFalse(*FString::Printf(TEXT("%s: points onto the selector pin need no conversion node before registering"), Case.Name), 
			Registry.IsCompatible(Points, FPCGDataTypeIdentifier(Case.TargetType)) == EPCGDataTypeCompatibilityResult::RequireConversion);
	}

	TestTrue(TEXT("A conversion without a settings class is refused"),
		PCGUtilsConversions::Register(FPCGUtilsConversion{ PointTypeId(), false, FPCGVoxelSelectorDataTypeInfo::AsId(), nullptr }) == 0);

	// Registered for the Voxel Selector only.
	const FPCGUtilsConversionHandle VoxelHandle = PCGUtilsConversions::Register(MakeInBoundsConversion(PointTypeId(), FPCGVoxelSelectorDataTypeInfo::AsId()));
	ON_SCOPE_EXIT { PCGUtilsConversions::Unregister(VoxelHandle); };
	TestTrue(TEXT("Registering returns a handle"), VoxelHandle != 0);
	TestEqual(TEXT("One more conversion is registered"), PCGUtilsConversions::Num(), BaselineCount + 1);

	const FPCGDataTypeInfo* VoxelInfo = Registry.GetTypeInfo(FPCGVoxelSelectorDataTypeInfo::AsId());
	if (TestNotNull(TEXT("The Voxel Selector type info is registered with PCG"), VoxelInfo))
	{
		TSubclassOf<UPCGSettings> SettingsClass;
		FText Message;
		TestTrue(TEXT("Voxel Selector: the type info reports the conversion"),
			VoxelInfo->SupportsConversionFrom(Points, FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId()), &SettingsClass, &Message));
		TestTrue(TEXT("Voxel Selector: with Selector | In Bounds as its node"), SettingsClass == UPCGSelectorInBoundsSettings::StaticClass());
		TestEqual(TEXT("Voxel Selector: and its message"), Message.ToString(), FString(TEXT("Select in the points' bounds")));
	}
	TestTrue(TEXT("Voxel Selector: PCG now offers a conversion node for points"),
		Registry.IsCompatible(Points, FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId())) == EPCGDataTypeCompatibilityResult::RequireConversion);
	TestFalse(TEXT("DynMesh Selector: a conversion registered for another type does not apply"),
		Registry.IsCompatible(Points, FPCGDataTypeIdentifier(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId())) == EPCGDataTypeCompatibilityResult::RequireConversion);

	// Child types: a conversion from Spatial takes points (a child of Spatial) unless it is exact.
	const FPCGDataTypeBaseId SpatialId = FPCGDataTypeIdentifier(EPCGDataType::Spatial).GetId();
	{
		const FPCGUtilsConversionHandle Exact = PCGUtilsConversions::Register(MakeInBoundsConversion(SpatialId, FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), true));
		TestFalse(TEXT("An exact conversion from Spatial does not take points"),
			PCGUtilsConversions::FindConversion(Points, FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId()));
		TestTrue(TEXT("An exact conversion from Spatial takes Spatial"),
			PCGUtilsConversions::FindConversion(FPCGDataTypeIdentifier(SpatialId), FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId()));
		TestTrue(TEXT("Unregistering the exact conversion"), PCGUtilsConversions::Unregister(Exact));

		const FPCGUtilsConversionHandle Wide = PCGUtilsConversions::Register(MakeInBoundsConversion(SpatialId, FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), false));
		TestTrue(TEXT("A conversion from Spatial takes points"),
			PCGUtilsConversions::FindConversion(Points, FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId()));
		TestTrue(TEXT("Unregistering the wide conversion"), PCGUtilsConversions::Unregister(Wide));
		TestFalse(TEXT("Unregistering it twice fails"), PCGUtilsConversions::Unregister(Wide));
	}

	TestTrue(TEXT("Unregistering the Voxel conversion"), PCGUtilsConversions::Unregister(VoxelHandle));
	TestEqual(TEXT("Back to the baseline count"), PCGUtilsConversions::Num(), BaselineCount);
	TestFalse(TEXT("Voxel Selector: no conversion node once unregistered"),
		Registry.IsCompatible(Points, FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId())) == EPCGDataTypeCompatibilityResult::RequireConversion);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsConversionAutoInsertTest,
	"PCGUtils.Selectors.Conversions.AutoInsert",
	PCGUtilsSelectorsConversionTests::ConversionTestFlags)

bool FPCGUtilsSelectorsConversionAutoInsertTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsConversionTests;

	const FPCGDataTypeIdentifier SelectorType(FPCGUtilsSelectorDataTypeInfo::AsId());
	UClass* CreatePointsClass = FindObject<UClass>(nullptr, TEXT("/Script/PCG.PCGCreatePointsSettings"));
	if (!TestNotNull(TEXT("The engine Create Points node exists"), CreatePointsClass))
	{
		return false;
	}

	// A Selector dropped on a domain's selector pin: the module registered the Selector | To node for it.
	for (const FConversionDomainCase& Case : ConversionDomainCases())
	{
		TestTrue(*FString::Printf(TEXT("%s: Selector -> the domain's selector is registered by the module"), Case.Name),
			PCGUtilsConversions::FindConversion(SelectorType, Case.TargetType));

		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGSettings* UpstreamSettings = nullptr;
		UPCGNode* Upstream = Graph->AddNodeOfType(UPCGSelectorConstantSettings::StaticClass(), UpstreamSettings);
		UPCGSettings* ConsumerSettings = nullptr;
		UPCGNode* Consumer = Graph->AddNodeOfType(Case.ConsumerClass, ConsumerSettings);
		if (!TestNotNull(*FString::Printf(TEXT("%s: Selector | All added"), Case.Name), Upstream) || !TestNotNull(*FString::Printf(TEXT("%s: consumer added"), Case.Name), Consumer))
		{
			continue;
		}
		UPCGPin* UpstreamPin = Upstream->GetOutputPin(PCGUtilsSelectorPins::SelectorLabel);
		UPCGPin* SelectorPin = FindInputPinOfType(Consumer, Case.TargetType);
		if (!TestNotNull(*FString::Printf(TEXT("%s: Selector | All has a Selector pin"), Case.Name), UpstreamPin)
			|| !TestNotNull(*FString::Printf(TEXT("%s: the consumer has a pin of the selector type"), Case.Name), SelectorPin))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: dropping a Selector on the selector pin asks for a conversion node"), Case.Name),
			UpstreamPin->GetCompatibilityWithOtherPin(SelectorPin) == EPCGDataTypeCompatibilityResult::RequireConversion);

		bool bUpstreamTypeInserted = false;
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, UpstreamPin, SelectorPin, bUpstreamTypeInserted);
		if (!TestTrue(*FString::Printf(TEXT("%s: one node is inserted"), Case.Name), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
		{
			continue;
		}
		UPCGNode* Inserted = (*Added)[0];
		TestTrue(*FString::Printf(TEXT("%s: it is the domain's Selector | To node"), Case.Name), Inserted->GetSettings() && Inserted->GetSettings()->GetClass() == Case.ConverterClass.Get());
		TestTrue(*FString::Printf(TEXT("%s: the Selector goes to its Selector pin"), Case.Name),
			PinsAreConnected(UpstreamPin, Inserted->GetInputPin(PCGUtilsSelectorPins::SelectorLabel)));
		TestTrue(*FString::Printf(TEXT("%s: its output is wired to the selector pin"), Case.Name),
			Inserted->GetOutputPins().Num() > 0 && PinsAreConnected(Inserted->GetOutputPins()[0], SelectorPin));
		TestFalse(*FString::Printf(TEXT("%s: the Selector is not wired straight to the selector pin"), Case.Name), PinsAreConnected(UpstreamPin, SelectorPin));
	}

	// Foreign data with a conversion to Selector (points -> Selector | In Bounds, standing in for PCGEx filters ->
	// SelectorEx | By Filters), dropped on a domain's selector pin: both nodes, chained.
	const FPCGUtilsConversionHandle PointsHandle = PCGUtilsConversions::Register(MakeInBoundsConversion(PointTypeId(), FPCGUtilsSelectorDataTypeInfo::AsId()));
	ON_SCOPE_EXIT { PCGUtilsConversions::Unregister(PointsHandle); };

	for (const FConversionDomainCase& Case : ConversionDomainCases())
	{
		TArray<FPCGUtilsConversion> Chain;
		TestTrue(*FString::Printf(TEXT("%s: points reach the selector through two conversions"), Case.Name),
			PCGUtilsConversions::FindConversionChain(FPCGDataTypeIdentifier(PointTypeId()), Case.TargetType, Chain) && Chain.Num() == 2);
		TestFalse(*FString::Printf(TEXT("%s: there is no direct conversion from points"), Case.Name),
			PCGUtilsConversions::FindConversion(FPCGDataTypeIdentifier(PointTypeId()), Case.TargetType));

		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGSettings* UpstreamSettings = nullptr;
		UPCGNode* Upstream = Graph->AddNodeOfType(CreatePointsClass, UpstreamSettings);
		UPCGSettings* ConsumerSettings = nullptr;
		UPCGNode* Consumer = Graph->AddNodeOfType(Case.ConsumerClass, ConsumerSettings);
		if (!TestNotNull(*FString::Printf(TEXT("%s: nodes added"), Case.Name), Upstream) || !TestNotNull(*FString::Printf(TEXT("%s: consumer added"), Case.Name), Consumer)
			|| !TestTrue(*FString::Printf(TEXT("%s: Create Points has an output pin"), Case.Name), Upstream->GetOutputPins().Num() > 0))
		{
			continue;
		}
		UPCGPin* UpstreamPin = Upstream->GetOutputPins()[0];
		UPCGPin* SelectorPin = FindInputPinOfType(Consumer, Case.TargetType);
		if (!TestNotNull(*FString::Printf(TEXT("%s: the consumer has a pin of the selector type"), Case.Name), SelectorPin))
		{
			continue;
		}

		// What the editor reads while the wire is dragged over the pin.
		TestTrue(*FString::Printf(TEXT("%s: dropping points on the selector pin asks for a conversion node"), Case.Name),
			UpstreamPin->GetCompatibilityWithOtherPin(SelectorPin) == EPCGDataTypeCompatibilityResult::RequireConversion);

		bool bUpstreamTypeInserted = false;
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, UpstreamPin, SelectorPin, bUpstreamTypeInserted);
		TestFalse(*FString::Printf(TEXT("%s: the point type itself inserts nothing"), Case.Name), bUpstreamTypeInserted);
		if (!TestTrue(*FString::Printf(TEXT("%s: the selector type inserts two nodes"), Case.Name), Added.IsSet() && Added->Num() == 2 && (*Added)[0] && (*Added)[1]))
		{
			continue;
		}

		UPCGNode* First = (*Added)[0];
		UPCGNode* Second = (*Added)[1];
		const UPCGSelectorInBoundsSettings* InBounds = Cast<UPCGSelectorInBoundsSettings>(First->GetSettings());
		if (!TestNotNull(*FString::Printf(TEXT("%s: the first inserted node is Selector | In Bounds"), Case.Name), InBounds))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: the second is the domain's Selector | To node"), Case.Name), Second->GetSettings() && Second->GetSettings()->GetClass() == Case.ConverterClass.Get());
		TestTrue(*FString::Printf(TEXT("%s: the points go to the Bounds pin"), Case.Name),
			PinsAreConnected(UpstreamPin, First->GetInputPin(PCGSelectorInBoundsPins::BoundsLabel)));
		UPCGPin* MiddleIn = Second->GetInputPin(PCGUtilsSelectorPins::SelectorLabel);
		TestTrue(*FString::Printf(TEXT("%s: In Bounds feeds the Selector | To node"), Case.Name),
			PinsAreConnected(First->GetOutputPin(PCGUtilsSelectorPins::SelectorLabel), MiddleIn));
		TestTrue(*FString::Printf(TEXT("%s: nothing else feeds it"), Case.Name), MiddleIn && MiddleIn->EdgeCount() == 1);
		TestTrue(*FString::Printf(TEXT("%s: the Selector | To node is wired to the selector pin"), Case.Name),
			Second->GetOutputPins().Num() > 0 && PinsAreConnected(Second->GetOutputPins()[0], SelectorPin));
		TestFalse(*FString::Printf(TEXT("%s: the points are not wired straight to the selector pin"), Case.Name), PinsAreConnected(UpstreamPin, SelectorPin));
		TestTrue(*FString::Printf(TEXT("%s: the selector pin has one wire"), Case.Name), SelectorPin->EdgeCount() == 1);
	}

	// Points dropped on a Selector | To node's own input: the first node only.
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGSettings* UpstreamSettings = nullptr;
		UPCGNode* Upstream = Graph->AddNodeOfType(CreatePointsClass, UpstreamSettings);
		UPCGSettings* ConverterSettings = nullptr;
		UPCGNode* Converter = Graph->AddNodeOfType(UPCGSelectorToDynMeshSettings::StaticClass(), ConverterSettings);
		UPCGPin* SelectorIn = Converter ? Converter->GetInputPin(PCGUtilsSelectorPins::SelectorLabel) : nullptr;
		if (TestNotNull(TEXT("Selector | To DynMesh has a Selector input"), SelectorIn) && TestTrue(TEXT("Create Points has an output pin"), Upstream && Upstream->GetOutputPins().Num() > 0))
		{
			bool bUpstreamTypeInserted = false;
			const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, Upstream->GetOutputPins()[0], SelectorIn, bUpstreamTypeInserted);
			TestTrue(TEXT("Points on a Selector pin: one node, Selector | In Bounds"),
				Added.IsSet() && Added->Num() == 1 && (*Added)[0] && Cast<UPCGSelectorInBoundsSettings>((*Added)[0]->GetSettings()));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsElementPointSeedsTest,
	"PCGUtils.Selectors.ElementPoints.Seeds",
	PCGUtilsSelectorsConversionTests::ConversionTestFlags)

bool FPCGUtilsSelectorsElementPointSeedsTest::RunTest(const FString&)
{
	// Point selectors that wrap filters (a random or seed compare filter) read $Seed, so the default point data
	// seeds each point from its position, as PCG does for the points it makes.
	FPCGUtilsElementPoints Points;
	const FVector A(10.0, 20.0, 30.0);
	const FVector B(-400.0, 5.0, 0.0);
	Points.BeginElement(0);
	Points.AddPoint(A);
	Points.BeginElement(1);
	Points.AddPoint(B);
	const UPCGBasePointData* Data = Points.GetOrBuildPointData(nullptr);
	if (!TestNotNull(TEXT("Point data is built"), Data) || !TestEqual(TEXT("One point per point"), Data->GetNumPoints(), 2))
	{
		return false;
	}
	const TConstPCGValueRange<int32> Seeds = Data->GetConstSeedValueRange();
	TestEqual(TEXT("Point 0 is seeded from its position"), Seeds[0], PCGHelpers::ComputeSeedFromPosition(A));
	TestEqual(TEXT("Point 1 is seeded from its position"), Seeds[1], PCGHelpers::ComputeSeedFromPosition(B));
	return true;
}

/*
 * Engine contract for input pins that accept two types (FPCGDataTypeIdentifier::Construct of two ids), which is what a
 * selector pin taking both its own domain's selector and a common selector would be. Two existing selector types stand
 * in for the pair. What it pins down: each named type connects as is, any other type is refused, and a registered
 * conversion (points -> selector) is no longer offered on such a pin, because PCG never converts onto a composition.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsTwoTypePinTest,
	"PCGUtils.Selectors.Conversions.TwoTypePins",
	PCGUtilsSelectorsConversionTests::ConversionTestFlags)

bool FPCGUtilsSelectorsTwoTypePinTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsConversionTests;

	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeIdentifier Points(PointTypeId());
	const FPCGDataTypeIdentifier DynMeshSelector(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier VoxelSelector(FPCGVoxelSelectorDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier GCSelection(FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier TwoTypes = FPCGDataTypeIdentifier::Construct(
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), FPCGVoxelSelectorDataTypeInfo::AsId());

	TestTrue(TEXT("Two unrelated types make a composition"), TwoTypes.IsComposition());
	TestEqual(TEXT("The first type connects as is"),
		static_cast<int32>(Registry.IsCompatible(DynMeshSelector, TwoTypes)), static_cast<int32>(EPCGDataTypeCompatibilityResult::Compatible));
	TestEqual(TEXT("The second type connects as is"),
		static_cast<int32>(Registry.IsCompatible(VoxelSelector, TwoTypes)), static_cast<int32>(EPCGDataTypeCompatibilityResult::Compatible));
	TestEqual(TEXT("A third type is refused"),
		static_cast<int32>(Registry.IsCompatible(GCSelection, TwoTypes)), static_cast<int32>(EPCGDataTypeCompatibilityResult::NotCompatible));
	TestEqual(TEXT("A two type output onto a one type pin needs a filter"),
		static_cast<int32>(Registry.IsCompatible(TwoTypes, DynMeshSelector)), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireFilter));

	const FPCGUtilsConversionHandle Handle = PCGUtilsConversions::Register(MakeInBoundsConversion(PointTypeId(), FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId()));
	ON_SCOPE_EXIT { PCGUtilsConversions::Unregister(Handle); };
	TestEqual(TEXT("Points onto the one type pin get the conversion node"),
		static_cast<int32>(Registry.IsCompatible(Points, DynMeshSelector)), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireConversion));
	TestEqual(TEXT("Points onto the two type pin are refused: no conversion onto a composition"),
		static_cast<int32>(Registry.IsCompatible(Points, TwoTypes)), static_cast<int32>(EPCGDataTypeCompatibilityResult::NotCompatible));
	return true;
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
