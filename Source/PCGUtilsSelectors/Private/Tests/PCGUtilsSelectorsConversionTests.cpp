// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/PCGBasePointData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Helpers/PCGHelpers.h"
#include "Points/PCGUtilsElementPoints.h"
#include "Elements/Edit/PCGPruneGeometryCollection.h"
#include "Elements/PCGSelectorInBounds.h"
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
 * The PCGUtils half of "drop a foreign wire on a selector pin and the converting node is inserted"
 * (Docs/PCGUtilsSelectors.md, Automatic conversion). The interop plugin registers PCGEx filters -> SelectorEx |
 * By Filters; it cannot be built here, so these tests register a stand-in conversion of the same shape - plain
 * points -> Selector | In Bounds, whose first input pin (Bounds) takes points and whose output pin follows its
 * Domain - and check every step the editor takes: the registry answer, the pin compatibility the schema reads, and
 * the node insertion the schema performs through FPCGDataTypeInfo::AddConversionNodesFrom.
 */
namespace PCGUtilsSelectorsConversionTests
{
	constexpr EAutomationTestFlags ConversionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	struct FConversionDomainCase
	{
		const TCHAR* Name;
		FPCGDataTypeBaseId TargetType;
		EPCGUtilsSelectorDomain Domain;
		TSubclassOf<UPCGSettings> ConsumerClass;
	};

	TArray<FConversionDomainCase> ConversionDomainCases()
	{
		return {
			{ TEXT("Voxel"), FPCGVoxelSelectorDataTypeInfo::AsId(), EPCGUtilsSelectorDomain::Voxel, UPCGVoxelPatternSettings::StaticClass() },
			{ TEXT("DynMesh"), FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), EPCGUtilsSelectorDomain::DynMesh, UPCGBuildDynMeshSelectionSettings::StaticClass() },
			{ TEXT("GC"), FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), EPCGUtilsSelectorDomain::GC, UPCGPruneGeometryCollectionSettings::StaticClass() },
		};
	}

	FPCGDataTypeBaseId PointTypeId()
	{
		return FPCGDataTypeIdentifier(EPCGDataType::Point).GetId();
	}

	/** Points -> Selector | In Bounds, with Domain set to the domain the target pin type belongs to. */
	FPCGUtilsConversion MakeInBoundsConversion(const FPCGDataTypeBaseId& FromType, const FPCGDataTypeBaseId& ToType, bool bExact = false)
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FromType;
		Conversion.bExactFromType = bExact;
		Conversion.ToType = ToType;
		Conversion.SettingsClass = UPCGSelectorInBoundsSettings::StaticClass();
		Conversion.Message = FText::FromString(TEXT("Select in the points' bounds"));
		Conversion.ConfigureNode = [](UPCGSettings* Settings, const FPCGDataTypeBaseId& Target)
		{
			UPCGSelectorInBoundsSettings* InBounds = Cast<UPCGSelectorInBoundsSettings>(Settings);
			if (!InBounds)
			{
				return false;
			}
			InBounds->Domain = Target == FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId() ? EPCGUtilsSelectorDomain::DynMesh
				: Target == FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId() ? EPCGUtilsSelectorDomain::GC
				: EPCGUtilsSelectorDomain::Voxel;
			return true;
		};
		return Conversion;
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

	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	UClass* CreatePointsClass = FindObject<UClass>(nullptr, TEXT("/Script/PCG.PCGCreatePointsSettings"));
	if (!TestNotNull(TEXT("The engine Create Points node exists"), CreatePointsClass))
	{
		return false;
	}

	TArray<FPCGUtilsConversionHandle> Handles;
	ON_SCOPE_EXIT { for (const FPCGUtilsConversionHandle Handle : Handles) { PCGUtilsConversions::Unregister(Handle); } };
	for (const FConversionDomainCase& Case : ConversionDomainCases())
	{
		Handles.Add(PCGUtilsConversions::Register(MakeInBoundsConversion(PointTypeId(), Case.TargetType)));
	}

	for (const FConversionDomainCase& Case : ConversionDomainCases())
	{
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

		// What UPCGEditorGraphSchema::TryCreateConnectionInternal does then: the upstream types convert To, else the downstream types convert From.
		const FPCGDataTypeIdentifier UpstreamTypes = UpstreamPin->GetCurrentTypesID();
		const FPCGDataTypeIdentifier DownstreamTypes = SelectorPin->GetCurrentTypesID();
		TOptional<TArray<UPCGNode*>> Added;
		for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, SelectorPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				break;
			}
		}
		TestFalse(*FString::Printf(TEXT("%s: the point type itself inserts nothing"), Case.Name), Added.IsSet());
		for (const FPCGDataTypeBaseId& Id : DownstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			Added = Info ? Info->AddConversionNodesFrom(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, SelectorPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				break;
			}
		}
		if (!TestTrue(*FString::Printf(TEXT("%s: the selector type inserts the conversion node"), Case.Name), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
		{
			continue;
		}

		UPCGNode* Inserted = (*Added)[0];
		const UPCGSelectorInBoundsSettings* InBounds = Cast<UPCGSelectorInBoundsSettings>(Inserted->GetSettings());
		if (!TestNotNull(*FString::Printf(TEXT("%s: the inserted node is Selector | In Bounds"), Case.Name), InBounds))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: set to the domain of the pin it was dropped on"), Case.Name), InBounds->Domain == Case.Domain);
		TestTrue(*FString::Printf(TEXT("%s: the points go to its Bounds pin"), Case.Name),
			PinsAreConnected(UpstreamPin, Inserted->GetInputPin(PCGSelectorInBoundsPins::BoundsLabel)));
		const UPCGPin* InsertedOutput = Inserted->GetOutputPin(InBounds->GetMainOutputPin());
		if (TestNotNull(*FString::Printf(TEXT("%s: its output pin follows the domain"), Case.Name), InsertedOutput))
		{
			TestTrue(*FString::Printf(TEXT("%s: of the selector type"), Case.Name), InsertedOutput->Properties.AllowedTypes == FPCGDataTypeIdentifier(Case.TargetType));
			TestTrue(*FString::Printf(TEXT("%s: and is wired to the selector pin"), Case.Name), PinsAreConnected(InsertedOutput, SelectorPin));
		}
		TestFalse(*FString::Printf(TEXT("%s: the points are not wired straight to the selector pin"), Case.Name), PinsAreConnected(UpstreamPin, SelectorPin));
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

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
