// Copyright Max Harris

// Automatic conversion nodes between DynMesh and GC (2026-12-10): a DynMesh wire dropped on a GC pin gets GC | From
// DynMesh, a Builder wire gets Realize Builders (No Seeds) then GC | From DynMesh, and a GC wire dropped on a pin that
// takes DynMesh alone gets GC | To DynMesh. A pin that takes several types (DynMesh | Selection | Builder, as most
// PCGUtils DynMesh processes have) is never converted into by the engine; that refusal is asserted so a change in the
// engine shows up here. Also: DynMesh To GC's Split Islands options as one struct behind an inline toggle.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "Elements/Conversion/PCGDynMeshToGeometryCollection.h"
#include "Elements/Conversion/PCGGeometryCollectionToDynMesh.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Edit/PCGPruneGeometryCollection.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UObject/Package.h"

namespace PCGUtilsFractureAutoConvertTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** What UPCGEditorGraphSchema::TryCreateConnectionInternal does for RequireConversion: upstream types convert To, else downstream types convert From. */
	TOptional<TArray<UPCGNode*>> InsertConversion(UPCGGraph* Graph, UPCGPin* UpstreamPin, UPCGPin* DownstreamPin)
	{
		const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
		const FPCGDataTypeIdentifier UpstreamTypes = UpstreamPin->GetCurrentTypesID();
		const FPCGDataTypeIdentifier DownstreamTypes = DownstreamPin->GetCurrentTypesID();
		for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			TOptional<TArray<UPCGNode*>> Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, DownstreamPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet()) { return Added; }
		}
		for (const FPCGDataTypeBaseId& Id : DownstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			TOptional<TArray<UPCGNode*>> Added = Info ? Info->AddConversionNodesFrom(UpstreamTypes, DownstreamTypes, Graph, UpstreamPin, DownstreamPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet()) { return Added; }
		}
		return {};
	}

	bool PinsAreConnected(const UPCGPin* From, const UPCGPin* To)
	{
		if (!From || !To) { return false; }
		for (const TObjectPtr<UPCGEdge>& Edge : From->Edges)
		{
			if (Edge && Edge->GetOtherPin(From) == To) { return true; }
		}
		return false;
	}

	UPCGNode* AddNode(UPCGGraph* Graph, TSubclassOf<UPCGSettings> Class)
	{
		UPCGSettings* Settings = nullptr;
		return Graph->AddNodeOfType(Class, Settings);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureAutoConvertCompatibilityTest, "PCGUtils.Fracture.AutoConvert.Compatibility",
	PCGUtilsFractureAutoConvertTests::Flags)
bool FPCGUtilsFractureAutoConvertCompatibilityTest::RunTest(const FString&)
{
	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeIdentifier DynMesh(EPCGDataType::DynamicMesh);
	const FPCGDataTypeIdentifier GC(FPCGGeometryCollectionDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier Builder(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	FPCGDataTypeIdentifier ProcessInput(EPCGDataType::DynamicMesh);
	ProcessInput |= FPCGDataTypeIdentifier(UPCGDynamicMeshSelectionData::StaticClass());

	TestEqual(TEXT("DynMesh on a GC pin: conversion"), static_cast<int32>(Registry.IsCompatible(DynMesh, GC)), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireConversion));
	TestEqual(TEXT("Builder on a GC pin: conversion (a chain of two)"), static_cast<int32>(Registry.IsCompatible(Builder, GC)), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireConversion));
	TestEqual(TEXT("GC on a DynMesh pin: conversion"), static_cast<int32>(Registry.IsCompatible(GC, DynMesh)), static_cast<int32>(EPCGDataTypeCompatibilityResult::RequireConversion));
	TestEqual(TEXT("GC on a DynMesh | Selection pin: the engine refuses (no conversion into a pin of several types)"),
		static_cast<int32>(Registry.IsCompatible(GC, ProcessInput)), static_cast<int32>(EPCGDataTypeCompatibilityResult::NotCompatible));

	TArray<FPCGUtilsConversion> Chain;
	if (TestTrue(TEXT("Builder -> GC has a chain"), PCGUtilsConversions::FindConversionChain(Builder, FPCGGeometryCollectionDataTypeInfo::AsId(), Chain))
		&& TestEqual(TEXT("of two nodes"), Chain.Num(), 2))
	{
		TestTrue(TEXT("first Realize Builders"), Chain[0].SettingsClass == UPCGDynMeshRealizeBuildersSettings::StaticClass());
		TestTrue(TEXT("then GC | From DynMesh"), Chain[1].SettingsClass == UPCGDynMeshToGeometryCollectionSettings::StaticClass());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureAutoConvertInsertTest, "PCGUtils.Fracture.AutoConvert.InsertsNodes",
	PCGUtilsFractureAutoConvertTests::Flags)
bool FPCGUtilsFractureAutoConvertInsertTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureAutoConvertTests;

	// DynMesh (GC | To DynMesh's output) dropped on a GC pin (Prune's input).
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGNode* Up = AddNode(Graph, UPCGGeometryCollectionToDynMeshSettings::StaticClass());
		UPCGNode* Down = AddNode(Graph, UPCGPruneGeometryCollectionSettings::StaticClass());
		UPCGPin* From = Up->GetOutputPins()[0];
		UPCGPin* To = Down->GetInputPins()[0];
		TestTrue(TEXT("DynMesh -> GC pin asks for a conversion"), From->GetCompatibilityWithOtherPin(To) == EPCGDataTypeCompatibilityResult::RequireConversion);
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, From, To);
		if (TestTrue(TEXT("DynMesh -> GC: one node inserted"), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
		{
			UPCGNode* Node = (*Added)[0];
			TestTrue(TEXT("it is GC | From DynMesh"), Node->GetSettings()->IsA<UPCGDynMeshToGeometryCollectionSettings>());
			TestTrue(TEXT("the DynMesh goes to its input"), PinsAreConnected(From, Node->GetInputPins()[0]));
			TestTrue(TEXT("its output goes to the GC pin"), PinsAreConnected(Node->GetOutputPins()[0], To));
		}
	}

	// GC (Prune's output) dropped on a pin that takes DynMesh alone (GC | From DynMesh's input).
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGNode* Up = AddNode(Graph, UPCGPruneGeometryCollectionSettings::StaticClass());
		UPCGNode* Down = AddNode(Graph, UPCGDynMeshToGeometryCollectionSettings::StaticClass());
		UPCGPin* From = Up->GetOutputPins()[0];
		UPCGPin* To = Down->GetInputPins()[0];
		TestTrue(TEXT("GC -> DynMesh pin asks for a conversion"), From->GetCompatibilityWithOtherPin(To) == EPCGDataTypeCompatibilityResult::RequireConversion);
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, From, To);
		if (TestTrue(TEXT("GC -> DynMesh: one node inserted"), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
		{
			UPCGNode* Node = (*Added)[0];
			TestTrue(TEXT("it is GC | To DynMesh"), Node->GetSettings()->IsA<UPCGGeometryCollectionToDynMeshSettings>());
			TestTrue(TEXT("the GC goes to its input"), PinsAreConnected(From, Node->GetInputPins()[0]));
			TestTrue(TEXT("its output goes to the DynMesh pin"), PinsAreConnected(Node->GetOutputPins()[0], To));
		}
	}

	// A Builder (Builder | Box) dropped on a GC pin: Realize Builders in No Seeds mode, then GC | From DynMesh.
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGNode* Up = AddNode(Graph, UPCGBoxBuilderSettings::StaticClass());
		UPCGNode* Down = AddNode(Graph, UPCGPruneGeometryCollectionSettings::StaticClass());
		UPCGPin* From = Up->GetOutputPins()[0];
		UPCGPin* To = Down->GetInputPins()[0];
		const TOptional<TArray<UPCGNode*>> Added = InsertConversion(Graph, From, To);
		if (TestTrue(TEXT("Builder -> GC: two nodes inserted"), Added.IsSet() && Added->Num() == 2 && (*Added)[0] && (*Added)[1]))
		{
			UPCGNode* Realize = (*Added)[0];
			UPCGNode* ToGC = (*Added)[1];
			const UPCGDynMeshRealizeBuildersSettings* RealizeSettings = Cast<UPCGDynMeshRealizeBuildersSettings>(Realize->GetSettings());
			TestTrue(TEXT("first Realize Builders, set to No Seeds"), RealizeSettings && RealizeSettings->Mode == EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds);
			TestTrue(TEXT("the Builder goes to its Builders pin"), PinsAreConnected(From, Realize->GetInputPin(PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin)));
			TestTrue(TEXT("then GC | From DynMesh"), ToGC->GetSettings()->IsA<UPCGDynMeshToGeometryCollectionSettings>());
			TestTrue(TEXT("wired Realize -> From DynMesh -> GC pin"),
				PinsAreConnected(Realize->GetOutputPins()[0], ToGC->GetInputPins()[0]) && PinsAreConnected(ToGC->GetOutputPins()[0], To));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureSplitIslandsStructTest, "PCGUtils.Fracture.AutoConvert.SplitIslandsRow",
	PCGUtilsFractureAutoConvertTests::Flags)
bool FPCGUtilsFractureSplitIslandsStructTest::RunTest(const FString&)
{
	const UClass* Class = UPCGDynMeshToGeometryCollectionSettings::StaticClass();
	const FProperty* Toggle = Class->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UPCGDynMeshToGeometryCollectionSettings, bSplitIslands));
	const FProperty* Row = Class->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UPCGDynMeshToGeometryCollectionSettings, SplitIslands));
	UTEST_NOT_NULL(TEXT("bSplitIslands exists"), Toggle);
	UTEST_NOT_NULL(TEXT("SplitIslands exists"), Row);
	TestTrue(TEXT("bSplitIslands is the row's inline toggle"), Toggle->HasMetaData(TEXT("InlineEditConditionToggle")));
	TestEqual(TEXT("the row is edited under bSplitIslands"), Row->GetMetaData(TEXT("EditCondition")), FString(TEXT("bSplitIslands")));
	TestEqual(TEXT("both sit in Settings, with no Split Islands sub-category"), Toggle->GetMetaData(TEXT("Category")), FString(TEXT("Settings")));
	TestEqual(TEXT("the row too"), Row->GetMetaData(TEXT("Category")), FString(TEXT("Settings")));

	// The island options stay overridable from the graph, under their old labels, so saved override wires keep working.
	const UPCGDynMeshToGeometryCollectionSettings* Settings = NewObject<UPCGDynMeshToGeometryCollectionSettings>(GetTransientPackage());
	TArray<FString> Labels;
	for (const FPCGSettingsOverridableParam& Param : Settings->OverridableParams()) { Labels.Add(Param.Label.ToString()); }
	for (const TCHAR* Expected : { TEXT("bSplitIslands"), TEXT("bConnectIslandsByVertexOverlap"), TEXT("ConnectVerticesThreshold"), TEXT("VertexToSurfaceBridgeDistance") })
	{
		TestTrue(FString::Printf(TEXT("'%s' is overridable (labels: %s)"), Expected, *FString::Join(Labels, TEXT(", "))),
			Labels.ContainsByPredicate([Expected](const FString& Label) { return Label.Contains(FString(Expected).RightChop(Expected[0] == TCHAR('b') ? 1 : 0)); }));
	}
	return true;
}

#endif
