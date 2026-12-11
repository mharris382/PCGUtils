// Copyright Max Harris

// The Selected output and the Result defaults. Every DynMesh process with a Selector input offers Selected: the Selector
// it used, bound to the data it used it on. Defaults: 2026-12-09 turned Selected and Result on for new nodes; 2026-12-10
// turned Selected off again everywhere and Result off on Subdivide (whose result is not a new region), leaving Result on
// for the topology nodes that make one (Extrude, Inset, Bevel, Extrude To Paths, Fill Holes). Nodes saved before
// SelectorOutputsOnByDefault load with both off unless they saved Result on; nodes saved from then up to
// SelectorOutputsMeaningfulDefaults load with both on unless they saved them off. An unwired Result writes no layer, and
// wiring it changes the node's cache identity.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Attributes/PCGDynMeshEdgeSeams.h"
#include "Elements/Conversion/PCGDynMeshSample.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshInset.h"
#include "Elements/Topology/PCGDynMeshSubdivide.h"
#include "Elements/Topology/PCGSeparateSelection.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGCrc.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace PCGUtilsDynMeshSelectedOutputTests
{
	using namespace UE::Geometry;
	using namespace PCGUtilsDynMeshBuilderParity;
	constexpr EAutomationTestFlags SelectedOutputTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGDynMeshNormalSelectionFactoryData* SelectedUp()
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		return Factory;
	}

	const UPCGUtilsDynMeshBuilderFactoryData* SelectedBoxBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
	}

	const UPCGDynamicMeshData* SelectedRealisedBox()
	{
		return RealizeWithoutSeeds(SelectedBoxBuilder(), EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	}

	/** Runs Settings on Input (and Selector on the Selector pin), optionally as Node's settings. */
	FPCGDataCollection SelectedRun(UPCGSettings* Settings, const UPCGData* Input, const UPCGData* Selector, const UPCGNode* Node = nullptr,
		FName MainPin = PCGUtilsDynMeshProcessConstants::InputPin)
	{
		FPCGDataCollection Collection;
		Collection.TaggedData.Emplace_GetRef().Data = Input;
		Collection.TaggedData.Last().Pin = MainPin;
		if (Selector)
		{
			Collection.TaggedData.Emplace_GetRef().Data = Selector;
			Collection.TaggedData.Last().Pin = PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		}
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, Node)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	bool HasPin(const TArray<FPCGPinProperties>& Pins, FName Label, const FPCGDataTypeIdentifier* Type = nullptr)
	{
		return Pins.ContainsByPredicate([Label, Type](const FPCGPinProperties& Pin)
		{
			return Pin.Label == Label && (!Type || Pin.AllowedTypes == *Type);
		});
	}

	bool HasResultLayer(const UPCGDynamicMeshData* Data)
	{
		const FDynamicMesh3& Mesh = Data->GetDynamicMesh()->GetMeshRef();
		if (!Mesh.HasAttributes()) { return false; }
		for (int32 Index = 0; Index < Mesh.Attributes()->NumPolygroupLayers(); ++Index)
		{
			if (Mesh.Attributes()->GetPolygroupLayer(Index)->GetName().ToString().StartsWith(TEXT("PCGUtils.Result."))) { return true; }
		}
		return false;
	}

	/** Saves Source as a node saved at SavedVersion would be read back: delta-serialized unless bWriteEveryProperty. */
	template <typename T>
	T* SelectedLoadAs(const T* Source, int32 SavedVersion, bool bWriteEveryProperty)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		Writer.ArNoDelta = bWriteEveryProperty;
		FObjectAndNameAsStringProxyArchive WriteProxy(Writer, false);
		const_cast<T*>(Source)->Serialize(WriteProxy);

		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Reader.SetCustomVersion(FPCGUtilsCustomVersion::GUID, SavedVersion, TEXT("PCGUtilsCustomVersion"));
		FObjectAndNameAsStringProxyArchive ReadProxy(Reader, false);
		T* Loaded = NewObject<T>(GetTransientPackage());
		Loaded->Serialize(ReadProxy);
		return Loaded;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSelectedOutputPinsTest,
	"PCGUtils.DynMesh.SelectedOutput.EveryProcessWithASelectorOffersIt", PCGUtilsDynMeshSelectedOutputTests::SelectedOutputTestFlags)
bool FPCGUtilsDynMeshSelectedOutputPinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectedOutputTests;
	const FPCGDataTypeIdentifier BoundType = FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId();
	int32 Offered = 0;
	int32 Checked = 0;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf(UPCGUtilsDynMeshProcessBaseSettings::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) { continue; }
		if (Class->GetName().StartsWith(TEXT("SKEL_")) || Class->GetName().StartsWith(TEXT("REINST_"))) { continue; }
		// A fresh node, as the palette makes it.
		UPCGUtilsDynMeshProcessBaseSettings* Settings = NewObject<UPCGUtilsDynMeshProcessBaseSettings>(GetTransientPackage(), Class);
		++Checked;
		const bool bHasSelectorInput = HasPin(static_cast<const UPCGSettings*>(Settings)->AllInputPinProperties(), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
		const TArray<FPCGPinProperties> Outputs = static_cast<const UPCGSettings*>(Settings)->AllOutputPinProperties();
		const bool bHasSelected = HasPin(Outputs, PCGUtilsDynMeshProcessConstants::SelectedOutputPin, &BoundType);
		const FString Name = Class->GetName();
		if (Class->IsChildOf(UPCGSeparateSelectionSettings::StaticClass()))
		{
			TestFalse(Name + TEXT(": its own Selected pin (a mesh) is not replaced by the Selector"), bHasSelected);
			TestTrue(Name + TEXT(": still has its own Selected pin"), HasPin(Outputs, PCGUtilsDynMeshProcessConstants::SelectedOutputPin));
			continue;
		}
		// New nodes: Selected off, so no pin (2026-12-10).
		TestFalse(Name + TEXT(": new nodes have Selected off"), Settings->SelectedOutput.bEnabled);
		TestFalse(Name + TEXT(": and show no Selected pin"), bHasSelected);
		if (const UPCGUtilsDynMeshTopologyProcessBaseSettings* Topology = Cast<UPCGUtilsDynMeshTopologyProcessBaseSettings>(Settings))
		{
			const bool bMeaningfulResult = !Class->IsChildOf(UPCGDynMeshSubdivideSettings::StaticClass());
			TestEqual(Name + TEXT(": Result on by default exactly when the result is a new region"), Topology->bOutputResultSelector, bMeaningfulResult);
			TestEqual(Name + TEXT(": Result pin shown exactly then"), HasPin(Outputs, PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin), bMeaningfulResult);
		}
		// No new node shows more than one bound Selector output.
		int32 BoundPins = 0;
		for (const FPCGPinProperties& Pin : Outputs)
		{
			BoundPins += Pin.AllowedTypes == FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId() ? 1 : 0;
		}
		TestTrue(Name + FString::Printf(TEXT(": at most one bound Selector pin by default (has %d)"), BoundPins), BoundPins <= 1);
		// On: the pin exactly when there is a Selector input, last.
		Settings->SelectedOutput.bEnabled = true;
		const TArray<FPCGPinProperties> OnOutputs = static_cast<const UPCGSettings*>(Settings)->AllOutputPinProperties();
		const bool bHasSelectedOn = HasPin(OnOutputs, PCGUtilsDynMeshProcessConstants::SelectedOutputPin, &BoundType);
		TestEqual(Name + TEXT(": Selected shown, when on, exactly when there is a Selector input"), bHasSelectedOn, bHasSelectorInput);
		if (bHasSelectedOn)
		{
			++Offered;
			TestEqual(Name + TEXT(": Selected is the last pin"), OnOutputs.Last().Label, PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
		}
	}
	AddInfo(FString::Printf(TEXT("%d process node classes checked, %d offer Selected."), Checked, Offered));
	TestTrue(TEXT("Many process nodes offer Selected"), Offered > 20);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSelectedOutputBindsTest,
	"PCGUtils.DynMesh.SelectedOutput.BindsTheSelectorToTheInput", PCGUtilsDynMeshSelectedOutputTests::SelectedOutputTestFlags)
bool FPCGUtilsDynMeshSelectedOutputBindsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectedOutputTests;
	const UPCGDynamicMeshData* Box = SelectedRealisedBox();
	if (!TestNotNull(TEXT("The box realises"), Box)) { return false; }
	UPCGDynMeshNormalSelectionFactoryData* Up = SelectedUp();

	// A non-topology node: Set Sharp Edges on the top face's edges.
	UPCGDynMeshEdgeSeamsSettings* Seams = NewObject<UPCGDynMeshEdgeSeamsSettings>();
	Seams->SelectedOutput.bEnabled = true;
	Seams->SelectedOutput.Tag = TEXT("TopFace");
	const FPCGDataCollection Output = SelectedRun(Seams, Box, Up);
	const TArray<FPCGTaggedData> Selected = Output.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
	if (TestEqual(TEXT("One Selected"), Selected.Num(), 1))
	{
		const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(Selected[0].Data);
		if (TestNotNull(TEXT("Selected is a bound Selector"), Bound))
		{
			TestTrue(TEXT("It wraps the Selector the node received"), Bound->Inner == Up);
			TestTrue(TEXT("It is bound to the node's input mesh (what the Selector was evaluated on)"), Bound->BoundTargets.Num() == 1 && Bound->BoundTargets[0] == Box);
			TestTrue(TEXT("Its Summary names the node"), Bound->BoundBy.Contains(TEXT("(Selected)")));
		}
		TestTrue(TEXT("It carries the Selected Tag"), Selected[0].Tags.Contains(TEXT("TopFace")));
	}
	TestEqual(TEXT("The mesh is still emitted on Out"), Output.GetInputsByPin(PCGUtilsDynMeshProcessConstants::OutputPin).Num(), 1);

	// No Selector: nothing on Selected (the node used the whole mesh).
	TestEqual(TEXT("No Selector: Selected is empty"), SelectedRun(Seams, Box, nullptr).GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectedOutputPin).Num(), 0);

	// Off: nothing.
	Seams->SelectedOutput.bEnabled = false;
	TestEqual(TEXT("Off: Selected is empty"), SelectedRun(Seams, Box, Up).GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectedOutputPin).Num(), 0);

	// A node that copies its input's tagged data into its output and relabels its main input (Sample: "Mesh"). With
	// Selected it has two output pins, so the base routes the copied data to its one data pin; Selected binds to the mesh.
	UPCGDynMeshSampleSettings* Sample = NewObject<UPCGDynMeshSampleSettings>();
	Sample->SelectedOutput.bEnabled = true;
	const FPCGDataCollection Sampled = SelectedRun(Sample, Box, Up, nullptr, TEXT("Mesh"));
	TestTrue(TEXT("Sample: every output is on a declared pin"), Sampled.TaggedData.FindByPredicate([](const FPCGTaggedData& Data)
	{
		return !Data.bPinlessData && Data.Pin != PCGPinConstants::DefaultOutputLabel && Data.Pin != PCGUtilsDynMeshProcessConstants::SelectedOutputPin;
	}) == nullptr);
	TestEqual(TEXT("Sample: points on Out"), Sampled.GetInputsByPin(PCGPinConstants::DefaultOutputLabel).Num(), 1);
	const TArray<FPCGTaggedData> SampleSelected = Sampled.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
	if (TestEqual(TEXT("Sample: one Selected"), SampleSelected.Num(), 1))
	{
		const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(SampleSelected[0].Data);
		TestTrue(TEXT("Sample: Selected is bound to the mesh on its Mesh pin"), Bound && Bound->BoundTargets.Num() == 1 && Bound->BoundTargets[0] == Box);
	}

	// A Builder input: bound to the Builder.
	const UPCGUtilsDynMeshBuilderFactoryData* BoxBuilder = SelectedBoxBuilder();
	UPCGDynMeshInsetSettings* Inset = NewObject<UPCGDynMeshInsetSettings>();
	Inset->SelectedOutput.bEnabled = true;
	const FPCGDataCollection Deferred = SelectedRun(Inset, BoxBuilder, Up);
	const TArray<FPCGTaggedData> DeferredSelected = Deferred.GetInputsByPin(PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
	if (TestEqual(TEXT("Builder input: one Selected"), DeferredSelected.Num(), 1))
	{
		const UPCGDynMeshBoundSelectionFactoryData* Bound = Cast<UPCGDynMeshBoundSelectionFactoryData>(DeferredSelected[0].Data);
		TestTrue(TEXT("Builder input: bound to the input Builder"), Bound && Bound->BoundTargets.Num() == 1 && Bound->BoundTargets[0] == BoxBuilder);
	}
	return true;
}

// Box -> Inset [up] -> Extrude [Inset's Selected], and the same with the Selected of Set Sharp Edges, as Builder chains
// and on realised meshes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSelectedOutputParityTest,
	"PCGUtils.DynMesh.SelectedOutput.BuilderParity", PCGUtilsDynMeshSelectedOutputTests::SelectedOutputTestFlags)
bool FPCGUtilsDynMeshSelectedOutputParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectedOutputTests;
	auto Chain = [this](UPCGUtilsDynMeshProcessBaseSettings* First, const TCHAR* Label)
	{
		TArray<FStep> Steps;
		FStep& A = Steps.AddDefaulted_GetRef();
		First->SelectedOutput.bEnabled = true;
		A.Settings = First;
		A.Selector = SelectedUp();
		FStep& B = Steps.AddDefaulted_GetRef();
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		B.Settings = Extrude;
		B.SelectorFromResultOfStep = 0;
		B.SelectorSourcePin = PCGUtilsDynMeshProcessConstants::SelectedOutputPin;
		const FReport Report = Run(SelectedBoxBuilder(), Steps);
		AddInfo(FString(Label) + TEXT(": ") + Report.Summary());
		TestTrue(FString(Label) + TEXT(": Builder chain matches realised"), Report.Matches());
		TestFalse(FString(Label) + TEXT(": not trivially empty"), Report.BothEmpty());
	};
	Chain(NewObject<UPCGDynMeshInsetSettings>(), TEXT("Box -> Inset [up] -> Extrude [Selected]"));
	Chain(NewObject<UPCGDynMeshEdgeSeamsSettings>(), TEXT("Box -> Set Sharp Edges [up] -> Extrude [Selected]"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSelectedOutputLegacyTest,
	"PCGUtils.DynMesh.SelectedOutput.SavedNodesKeepTheirPins", PCGUtilsDynMeshSelectedOutputTests::SelectedOutputTestFlags)
bool FPCGUtilsDynMeshSelectedOutputLegacyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectedOutputTests;
	const int32 Old = FPCGUtilsCustomVersion::SelectorOutputsOnByDefault - 1;
	const int32 Window = FPCGUtilsCustomVersion::SelectorOutputsOnByDefault; // saved while both were on by default
	const int32 Latest = FPCGUtilsCustomVersion::LatestVersion;
	const FName Selected = PCGUtilsDynMeshProcessConstants::SelectedOutputPin;
	const FName Result = PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin;

	// A new node: Selected off, Result on (Extrude makes a new region).
	UPCGDynMeshExtrudeSettings* Fresh = NewObject<UPCGDynMeshExtrudeSettings>();
	TestFalse(TEXT("New: Selected off"), Fresh->SelectedOutput.bEnabled);
	TestTrue(TEXT("New: Result on"), Fresh->bOutputResultSelector);

	// Saved before 2026-12-09 with the old defaults (Result off, no Selected): neither was written, so they load off.
	UPCGDynMeshExtrudeSettings* AllOff = NewObject<UPCGDynMeshExtrudeSettings>();
	AllOff->bOutputResultSelector = false;
	const UPCGDynMeshExtrudeSettings* OldDefaults = SelectedLoadAs(Fresh, Old, /*bWriteEveryProperty=*/false);
	TestFalse(TEXT("Old node: Selected loads off"), OldDefaults->SelectedOutput.bEnabled);
	TestFalse(TEXT("Old node: Result loads off"), OldDefaults->bOutputResultSelector);
	const TArray<FPCGPinProperties> OldPins = static_cast<const UPCGSettings*>(OldDefaults)->AllOutputPinProperties();
	TestFalse(TEXT("Old node: no Selected pin"), HasPin(OldPins, Selected));
	TestFalse(TEXT("Old node: no Result pin"), HasPin(OldPins, Result));

	// Saved before 2026-12-09 with Result on: the saved value wins.
	UPCGDynMeshExtrudeSettings* WithResult = NewObject<UPCGDynMeshExtrudeSettings>();
	WithResult->bOutputResultSelector = true;
	const UPCGDynMeshExtrudeSettings* OldWithResult = SelectedLoadAs(WithResult, Old, /*bWriteEveryProperty=*/true);
	TestTrue(TEXT("Old node that saved Result on keeps it"), OldWithResult->bOutputResultSelector);

	// Saved in the on-by-default window with its defaults: neither was written, so both load on and the pins stay.
	const UPCGDynMeshExtrudeSettings* WindowDefaults = SelectedLoadAs(Fresh, Window, /*bWriteEveryProperty=*/false);
	TestTrue(TEXT("Window node: Selected loads on"), WindowDefaults->SelectedOutput.bEnabled);
	TestTrue(TEXT("Window node: Result loads on"), WindowDefaults->bOutputResultSelector);
	UPCGDynMeshSubdivideSettings* WindowSubdivide = NewObject<UPCGDynMeshSubdivideSettings>();
	TestFalse(TEXT("New Subdivide: Result off"), WindowSubdivide->bOutputResultSelector);
	TestTrue(TEXT("Window Subdivide: Result loads on"), SelectedLoadAs(WindowSubdivide, Window, false)->bOutputResultSelector);
	TestFalse(TEXT("Current Subdivide: Result stays off"), SelectedLoadAs(WindowSubdivide, Latest, false)->bOutputResultSelector);
	// Saved in the window with both turned off: written, so they stay off.
	const UPCGDynMeshExtrudeSettings* WindowOff = SelectedLoadAs(AllOff, Window, /*bWriteEveryProperty=*/true);
	TestFalse(TEXT("Window node turned off: Selected stays off"), WindowOff->SelectedOutput.bEnabled);
	TestFalse(TEXT("Window node turned off: Result stays off"), WindowOff->bOutputResultSelector);

	// Saved now: defaults stay as they are, explicit choices stay.
	TestFalse(TEXT("Current node: Selected stays off"), SelectedLoadAs(Fresh, Latest, false)->SelectedOutput.bEnabled);
	TestTrue(TEXT("Current node: Result stays on"), SelectedLoadAs(Fresh, Latest, false)->bOutputResultSelector);
	UPCGDynMeshExtrudeSettings* TurnedOn = NewObject<UPCGDynMeshExtrudeSettings>();
	TurnedOn->SelectedOutput.bEnabled = true;
	TestTrue(TEXT("Current node turned on: Selected stays on"), SelectedLoadAs(TurnedOn, Latest, false)->SelectedOutput.bEnabled);
	TestFalse(TEXT("Current node turned off: Result stays off"), SelectedLoadAs(AllOff, Latest, false)->bOutputResultSelector);

	// Duplicating (copy / paste, Duplicate) carries current values, never the legacy defaults.
	const UPCGDynMeshExtrudeSettings* Duplicate = DuplicateObject(TurnedOn, GetTransientPackage());
	TestTrue(TEXT("Duplicate keeps Selected on"), Duplicate->SelectedOutput.bEnabled);
	TestTrue(TEXT("Duplicate keeps Result on"), Duplicate->bOutputResultSelector);

	// A non-topology node.
	UPCGDynMeshEdgeSeamsSettings* Seams = NewObject<UPCGDynMeshEdgeSeamsSettings>();
	TestFalse(TEXT("Old Set Sharp Edges: Selected loads off"), SelectedLoadAs(Seams, Old, false)->SelectedOutput.bEnabled);
	TestTrue(TEXT("Window Set Sharp Edges: Selected loads on"), SelectedLoadAs(Seams, Window, false)->SelectedOutput.bEnabled);
	TestFalse(TEXT("Current Set Sharp Edges: Selected stays off"), SelectedLoadAs(Seams, Latest, false)->SelectedOutput.bEnabled);
	return true;
}

// The Bevel regression lesson: an unwired output must cost nothing. Result writes its layer only while wired, and the
// wiring is part of the node's cache identity so wiring it later re-runs the node.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshSelectedOutputLazyTest,
	"PCGUtils.DynMesh.SelectedOutput.UnwiredResultDoesNoWork", PCGUtilsDynMeshSelectedOutputTests::SelectedOutputTestFlags)
bool FPCGUtilsDynMeshSelectedOutputLazyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectedOutputTests;
	const UPCGDynamicMeshData* Box = SelectedRealisedBox();
	if (!TestNotNull(TEXT("The box realises"), Box)) { return false; }
	const FName Result = PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin;

	UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage());
	UPCGSettings* RawSettings = nullptr;
	UPCGNode* Node = Graph->AddNodeOfType(UPCGDynMeshExtrudeSettings::StaticClass(), RawSettings);
	UPCGDynMeshExtrudeSettings* Extrude = Cast<UPCGDynMeshExtrudeSettings>(RawSettings);
	if (!TestNotNull(TEXT("Extrude node"), Extrude) || !TestNotNull(TEXT("Node"), Node)) { return false; }
	TestNotNull(TEXT("The new node has a Result pin"), Node->GetOutputPin(Result));

	const FPCGDataCollection NoInput;
	FPCGCrc UnwiredCrc;
	Extrude->GetElement()->GetDependenciesCrc(FPCGGetDependenciesCrcParams(&NoInput, Extrude, nullptr), UnwiredCrc);

	const FPCGDataCollection Unwired = SelectedRun(Extrude, Box, SelectedUp(), Node);
	const TArray<FPCGTaggedData> UnwiredOut = Unwired.GetInputsByPin(PCGUtilsDynMeshProcessConstants::OutputPin);
	if (TestEqual(TEXT("Unwired: one mesh"), UnwiredOut.Num(), 1))
	{
		TestFalse(TEXT("Unwired Result: no result layer written"), HasResultLayer(Cast<UPCGDynamicMeshData>(UnwiredOut[0].Data)));
	}
	TestEqual(TEXT("Unwired Result: nothing emitted"), Unwired.GetInputsByPin(Result).Num(), 0);
	TestFalse(TEXT("Unwired Result: the operation does not write the layer"), Extrude->ShouldWriteResultLayer());

	UPCGSettings* ConsumerSettings = nullptr;
	UPCGNode* Consumer = Graph->AddNodeOfType(UPCGDynMeshExtrudeSettings::StaticClass(), ConsumerSettings);
	Graph->AddEdge(Node, Result, Consumer, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	TestTrue(TEXT("Result is wired"), Node->IsOutputPinConnected(Result));

	FPCGCrc WiredCrc;
	Extrude->GetElement()->GetDependenciesCrc(FPCGGetDependenciesCrcParams(&NoInput, Extrude, nullptr), WiredCrc);
	TestTrue(TEXT("Wiring Result changes the cache identity"), WiredCrc.GetValue() != UnwiredCrc.GetValue());

	const FPCGDataCollection Wired = SelectedRun(Extrude, Box, SelectedUp(), Node);
	const TArray<FPCGTaggedData> WiredOut = Wired.GetInputsByPin(PCGUtilsDynMeshProcessConstants::OutputPin);
	if (TestEqual(TEXT("Wired: one mesh"), WiredOut.Num(), 1))
	{
		TestTrue(TEXT("Wired Result: the result layer is written"), HasResultLayer(Cast<UPCGDynamicMeshData>(WiredOut[0].Data)));
	}
	TestEqual(TEXT("Wired Result: one Result Selector"), Wired.GetInputsByPin(Result).Num(), 1);

	// An explicit Result PolyGroup Name can be read without the wire, so it is always written.
	Graph->RemoveEdge(Node, Result, Consumer, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	Extrude->ResultPolygroupName = TEXT("MyResult");
	TestTrue(TEXT("Named result layer: written even unwired"), Extrude->ShouldWriteResultLayer());
	return true;
}

#endif
