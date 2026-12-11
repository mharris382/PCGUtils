// Copyright Max Harris

// Slice 1 of "Procedural Modelling Direction" (See selections and Builders), the DynMesh half:
//  - Realize Selection accepts a Builder and gives a Builder whose realised mesh carries the selection. Held to the
//    Builder parity rule (0a27ec6): the same chain on a realised mesh gives the same mesh.
//  - A topology node's Result pin carries a bound Selector: a child of the Selector type with its own pin colour that
//    keeps the node's main outputs for display only.

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshRealizeSelectionBuilderTests
{
	using namespace PCGUtilsDynMeshBuilderParity;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const UPCGUtilsDynMeshBuilderFactoryData* StarBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	}

	UPCGPrimitiveBuilderFactoryData* BoxBuilder()
	{
		auto* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->DimensionX = Box->DimensionY = Box->DimensionZ = 100;
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		auto* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Box;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	UPCGDynMeshNormalSelectionFactoryData* ByNormal(const FVector& Direction, double Dot, bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = Dot;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	UPCGBuildDynMeshSelectionSettings* RealizeSelection(EPCGUtilsDynMeshSelectionElementType ElementType = EPCGUtilsDynMeshSelectionElementType::Triangle)
	{
		UPCGBuildDynMeshSelectionSettings* Settings = NewObject<UPCGBuildDynMeshSelectionSettings>();
		Settings->ElementType = ElementType;
		return Settings;
	}

	FStep MakeStep(UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr)
	{
		FStep Step;
		Step.Settings = Settings;
		Step.Selector = Selector;
		return Step;
	}

	FPCGDataCollection Run(UPCGSettings* Settings, const TArray<const UPCGData*>& Inputs, FName InputPin,
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr, FName SelectorPin = NAME_None)
	{
		FPCGDataCollection Input;
		for (const UPCGData* Data : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = Data;
			Tagged.Pin = InputPin;
		}
		if (Selector)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Data = Selector;
			Tagged.Pin = SelectorPin;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	/** Realises a Builder for the identity seed, keeping the active selection Realize Builders would drop. */
	FPCGUtilsDynMeshBuildResult BuildOnce(const UPCGUtilsDynMeshBuilderFactoryData* Builder)
	{
		FPCGUtilsDynMeshBuildResult Result;
		if (!Builder) { return Result; }
		FPCGContext Context;
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder->CreateOperation(&Context);
		FPCGUtilsDynMeshBuildContext BuildContext;
		BuildContext.Context = &Context;
		BuildContext.SeedLocalBounds = FBox(FVector(-50.0), FVector(50.0));
		if (!Operation || !Operation->Build(BuildContext, Result)) { return {}; }
		return Result;
	}

	int32 CountUniqueEdges(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection& Selection)
	{
		TSet<int32> Edges;
		for (const uint64 Encoded : Selection.Selection)
		{
			const UE::Geometry::FMeshTriEdgeID TriEdge(UE::Geometry::FGeoSelectionID(Encoded).GeometryID);
			Edges.Add(Mesh.GetTriEdge(static_cast<int32>(TriEdge.TriangleID), static_cast<int32>(TriEdge.TriEdgeIndex)));
		}
		return Edges.Num();
	}

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRealizeSelectionBuilderPinsTest,
	"PCGUtils.DynMesh.RealizeSelection.Builder.Pins", PCGUtilsDynMeshRealizeSelectionBuilderTests::Flags)
bool FPCGUtilsRealizeSelectionBuilderPinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshRealizeSelectionBuilderTests;
	const FPCGDataTypeIdentifier SelectionType(UPCGDynamicMeshSelectionData::StaticClass());
	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier MeshType(EPCGDataType::DynamicMesh);

	UPCGNode* Node = NewObject<UPCGNode>();
	UPCGBuildDynMeshSelectionSettings* Settings = NewObject<UPCGBuildDynMeshSelectionSettings>(Node);
	Node->SetSettingsInterface(Settings);

	// Mesh, then Selectors; the engine appends its own pins (overrides, dependencies) after these.
	const TArray<FPCGPinProperties> Inputs = Settings->AllInputPinProperties();
	TArray<FString> Labels;
	for (const FPCGPinProperties& Pin : Inputs) { Labels.Add(Pin.Label.ToString()); }
	AddInfo(TEXT("Input pins: ") + FString::Join(Labels, TEXT(", ")));
	if (!TestTrue(TEXT("At least two input pins"), Inputs.Num() >= 2)) { return false; }
	TestEqual(TEXT("First pin is the mutated data (Mesh)"), Inputs[0].Label, PCGDynamicMeshSelectionConstants::MeshInputPin);
	TestEqual(TEXT("Second pin is the required Selectors"), Inputs[1].Label, PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
	TestTrue(TEXT("Mesh pin still takes DynMesh"), Inputs[0].AllowedTypes.Intersects(MeshType));
	TestTrue(TEXT("Mesh pin still takes DynMesh Selection"), Inputs[0].AllowedTypes.Intersects(SelectionType));
	TestTrue(TEXT("Mesh pin now takes a Builder"), Inputs[0].AllowedTypes.Intersects(BuilderType));

	UPCGPin* Out = Node->GetOutputPin(PCGDynamicMeshSelectionConstants::SelectionOutputPin);
	if (!TestNotNull(TEXT("Selection output pin exists"), Out)) { return false; }
	TestTrue(TEXT("Unconnected: the output reads DynMesh Selection, as before"), Out->GetCurrentTypesID() == SelectionType);

	UPCGNode* MeshAnchor = NewObject<UPCGNode>();
	MeshAnchor->SetSettingsInterface(MeshAnchor->GetSettings());
	MeshAnchor->GetOutputPin(TEXT("Out"))->Properties.AllowedTypes = MeshType;
	Node->GetInputPin(PCGDynamicMeshSelectionConstants::MeshInputPin)->AddEdgeTo(MeshAnchor->GetOutputPin(TEXT("Out")));
	TestTrue(TEXT("A mesh wired in: DynMesh Selection out"), Out->GetCurrentTypesID() == SelectionType);
	Node->GetInputPin(PCGDynamicMeshSelectionConstants::MeshInputPin)->BreakAllEdges();

	UPCGNode* BuilderAnchor = NewObject<UPCGNode>();
	BuilderAnchor->SetSettingsInterface(BuilderAnchor->GetSettings());
	BuilderAnchor->GetOutputPin(TEXT("Out"))->Properties.AllowedTypes = BuilderType;
	Node->GetInputPin(PCGDynamicMeshSelectionConstants::MeshInputPin)->AddEdgeTo(BuilderAnchor->GetOutputPin(TEXT("Out")));
	TestTrue(TEXT("A Builder wired in: Builder out"), Out->GetCurrentTypesID() == BuilderType);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRealizeSelectionBuilderCarriesSelectionTest,
	"PCGUtils.DynMesh.RealizeSelection.Builder.CarriesSelection", PCGUtilsDynMeshRealizeSelectionBuilderTests::Flags)
bool FPCGUtilsRealizeSelectionBuilderCarriesSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshRealizeSelectionBuilderTests;

	// Box, top face selected: two triangles (a box face is two triangles).
	const FPCGDataCollection Output = Run(RealizeSelection(), { BoxBuilder() }, PCGDynamicMeshSelectionConstants::MeshInputPin,
		ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
	const TArray<FPCGTaggedData> Selections = Output.GetInputsByPin(PCGDynamicMeshSelectionConstants::SelectionOutputPin);
	if (!TestEqual(TEXT("One output per Builder input"), Selections.Num(), 1)) { return false; }
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Selections[0].Data);
	if (!TestNotNull(TEXT("A Builder in gives a Builder out"), Builder)) { return false; }
	TestTrue(TEXT("No new Builder type: it is the generic process decorator"), Builder->IsA<UPCGUtilsDynMeshProcessBuilderFactoryData>());

	const FPCGUtilsDynMeshBuildResult Result = BuildOnce(Builder);
	if (!TestTrue(TEXT("The Builder realises"), Result.IsValid())) { return false; }
	if (!TestTrue(TEXT("The realised Builder carries an active selection"), Result.HasSelection())) { return false; }
	const UE::Geometry::FDynamicMesh3& Mesh = *Result.MeshData->GetDynamicMesh()->GetMeshPtr();
	TestEqual(TEXT("The box keeps its 12 triangles (Realize Selection never changes geometry)"), Mesh.TriangleCount(), 12);
	TestEqual(TEXT("The selection is the top face: 2 triangles"), Result.SelectionData->GetSelection().Selection.Num(), 2);
	TestTrue(TEXT("The selection references the realised mesh"), Result.SelectionData->GetSourceMeshData() == Result.MeshData);
	for (const uint64 Encoded : Result.SelectionData->GetSelection().Selection)
	{
		const int32 TriangleID = UE::Geometry::FGeoSelectionID(Encoded).GeometryID;
		TestTrue(TEXT("Every selected triangle faces up"), Mesh.GetTriNormal(TriangleID).Z > 0.9);
	}

	// Edge mode: the Builder must select the same edges as the realised node on the same mesh.
	const FPCGDataCollection EdgeOutput = Run(RealizeSelection(EPCGUtilsDynMeshSelectionElementType::Edge), { BoxBuilder() },
		PCGDynamicMeshSelectionConstants::MeshInputPin, ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
	const TArray<FPCGTaggedData> EdgeSelections = EdgeOutput.GetInputsByPin(PCGDynamicMeshSelectionConstants::SelectionOutputPin);
	const FPCGUtilsDynMeshBuildResult EdgeResult = BuildOnce(EdgeSelections.IsEmpty() ? nullptr : Cast<UPCGUtilsDynMeshBuilderFactoryData>(EdgeSelections[0].Data));
	if (TestTrue(TEXT("Edge mode: realised with a selection"), EdgeResult.IsValid() && EdgeResult.HasSelection()))
	{
		const FPCGDataCollection Realised = Run(RealizeSelection(EPCGUtilsDynMeshSelectionElementType::Edge), { EdgeResult.MeshData },
			PCGDynamicMeshSelectionConstants::MeshInputPin, ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
		const TArray<FPCGTaggedData> RealisedSelections = Realised.GetInputsByPin(PCGDynamicMeshSelectionConstants::SelectionOutputPin);
		const UPCGDynamicMeshSelectionData* RealisedSelection = RealisedSelections.IsEmpty() ? nullptr : Cast<UPCGDynamicMeshSelectionData>(RealisedSelections[0].Data);
		if (TestNotNull(TEXT("Edge mode on the realised mesh gives Selection data"), RealisedSelection))
		{
			const UE::Geometry::FDynamicMesh3& EdgeMesh = *EdgeResult.MeshData->GetDynamicMesh()->GetMeshPtr();
			TestEqual(TEXT("Edge mode: the Builder's selection has the same edges as the realised node's"),
				CountUniqueEdges(EdgeMesh, EdgeResult.SelectionData->GetSelection()), CountUniqueEdges(EdgeMesh, RealisedSelection->GetSelection()));
			TestTrue(TEXT("Edge mode: the Builder's selection is in edges"), EdgeResult.SelectionData->GetSelection().ElementType == UE::Geometry::EGeometryElementType::Edge);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRealizeSelectionBuilderParityTest,
	"PCGUtils.DynMesh.BuilderParity.RealizeSelection", PCGUtilsDynMeshRealizeSelectionBuilderTests::Flags)
bool FPCGUtilsRealizeSelectionBuilderParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshRealizeSelectionBuilderTests;

	struct FCase { const TCHAR* Name; TArray<FStep> Steps; };
	UPCGBevelEdgesSettings* BevelWithSelection = NewObject<UPCGBevelEdgesSettings>();
	BevelWithSelection->bOutputSelectionData = true; // hands its selection on, so Realize Selection meets an incoming one
	TArray<FCase> Cases;
	Cases.Add({ TEXT("Realize Selection [up] -> Extrude"),
		{ MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9)), MakeStep(NewObject<UPCGDynMeshExtrudeSettings>()) } });
	Cases.Add({ TEXT("Realize Selection [not up] -> Delete Selection"),
		{ MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9, true)), MakeStep(NewObject<UPCGDeleteDynamicMeshSelectionSettings>()) } });
	Cases.Add({ TEXT("Realize Selection edges [up] -> Bevel Edges"),
		{ MakeStep(RealizeSelection(EPCGUtilsDynMeshSelectionElementType::Edge), ByNormal(FVector::UpVector, 0.9)), MakeStep(NewObject<UPCGBevelEdgesSettings>()) } });
	Cases.Add({ TEXT("Realize Selection [up 0.5] -> Realize Selection [up 0.9] -> Extrude: the incoming selection clamps"),
		{ MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.5)), MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9)),
		  MakeStep(NewObject<UPCGDynMeshExtrudeSettings>()) } });
	Cases.Add({ TEXT("Bevel [up] (Output Selection Data) -> Realize Selection [not up] -> Delete Selection"),
		{ MakeStep(BevelWithSelection, ByNormal(FVector::UpVector, 0.9)), MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9, true)),
		  MakeStep(NewObject<UPCGDeleteDynamicMeshSelectionSettings>()) } });
	Cases.Add({ TEXT("Realize Selection [up] -> Extrude -> Realize Selection [down] -> Delete Selection"),
		{ MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9)), MakeStep(NewObject<UPCGDynMeshExtrudeSettings>()),
		  MakeStep(RealizeSelection(), ByNormal(FVector::DownVector, 0.9)), MakeStep(NewObject<UPCGDeleteDynamicMeshSelectionSettings>()) } });
	Cases.Add({ TEXT("Realize Selection last (the chain's mesh is unchanged)"),
		{ MakeStep(RealizeSelection(), ByNormal(FVector::UpVector, 0.9)) } });

	for (const FCase& Case : Cases)
	{
		const FReport Report = PCGUtilsDynMeshBuilderParity::Run(StarBuilder(), Case.Steps);
		TestFalse(FString::Printf(TEXT("%s: the chain produced a mesh"), Case.Name), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> %s: as a Builder = realised first (%s)"), Case.Name, *Report.Summary()), Report.Matches());
		for (const FString& Note : Report.Notes) { AddError(FString::Printf(TEXT("%s: %s"), Case.Name, *Note)); }
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBoundSelectorResultPinTest,
	"PCGUtils.DynMesh.BoundSelector.ResultPin", PCGUtilsDynMeshRealizeSelectionBuilderTests::Flags)
bool FPCGUtilsBoundSelectorResultPinTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshRealizeSelectionBuilderTests;
	const FPCGDataTypeIdentifier SelectorType(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier BoundType(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();

	TestTrue(TEXT("The bound Selector type is a child of the Selector type"), BoundType.IsChildOf(SelectorType));
	TestEqual(TEXT("A bound Selector wire connects to a Selector pin as-is"),
		static_cast<int32>(Registry.IsCompatible(BoundType, SelectorType)), static_cast<int32>(EPCGDataTypeCompatibilityResult::Compatible));
	const FLinearColor RuleColor = FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("EDD76CFF")));
	const FLinearColor BoundColor = FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("FFB31AFF")));
	TestTrue(TEXT("A pure rule Selector pin keeps its selection yellow (EDD76C)"), Registry.GetPinColor(SelectorType).Equals(RuleColor));
	TestTrue(TEXT("A bound Selector pin is gold (FFB31A)"), Registry.GetPinColor(BoundType).Equals(BoundColor));
	TestFalse(TEXT("Bound and rule pins differ in colour"), Registry.GetPinColor(BoundType).Equals(Registry.GetPinColor(SelectorType)));

	// Realised input: the Result keeps the node's realised meshes, in output order, for display.
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	Extrude->bOutputResultSelector = true;
	const FPCGUtilsDynMeshBuildResult BoxA = BuildOnce(BoxBuilder());
	const FPCGUtilsDynMeshBuildResult BoxB = BuildOnce(BoxBuilder());
	if (!TestTrue(TEXT("Boxes realise"), BoxA.IsValid() && BoxB.IsValid())) { return false; }
	const FPCGDataCollection Output = Run(Extrude, { BoxA.MeshData, BoxB.MeshData }, TEXT("In"),
		ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	const TArray<FPCGTaggedData> Results = Output.GetInputsByPin(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	const TArray<FPCGTaggedData> Mains = Output.GetInputsByPin(TEXT("Out"));
	if (!TestEqual(TEXT("One Result Selector"), Results.Num(), 1) || !TestEqual(TEXT("Two meshes out"), Mains.Num(), 2)) { return false; }
	const UPCGDynMeshResultSelectionFactoryData* Bound = Cast<UPCGDynMeshResultSelectionFactoryData>(Results[0].Data);
	if (!TestNotNull(TEXT("The Result is a bound Selector"), Bound)) { return false; }
	TestTrue(TEXT("Its data type is the bound type"), FPCGDataTypeIdentifier(Bound->GetDataTypeId()) == BoundType);
	TestTrue(TEXT("It is still a PolyGroup Selector (same selection code)"), Bound->IsA<UPCGDynMeshPolygroupSelectionFactoryData>());
	if (TestEqual(TEXT("It keeps both meshes for display"), Bound->BoundTargets.Num(), 2))
	{
		TestTrue(TEXT("First target is the first output"), Bound->BoundTargets[0] == Mains[0].Data);
		TestTrue(TEXT("Second target is the second output"), Bound->BoundTargets[1] == Mains[1].Data);
	}

	// Executing, not just connecting: a node's Selector pin takes the bound Selector (factory inputs accept child types).
	UPCGDynMeshExtrudeSettings* Next = NewObject<UPCGDynMeshExtrudeSettings>();
	const FPCGDataCollection Chained = Run(Next, { Mains[0].Data }, TEXT("In"), Bound, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	TestEqual(TEXT("A Selector pin executes with the bound Selector"), Chained.GetInputsByPin(TEXT("Out")).Num(), 1);

	// Display only: the targets are not in the cache identity.
	UPCGDynMeshResultSelectionFactoryData* Copy = DuplicateObject(Bound, GetTransientPackage());
	Copy->BoundTargets.Reset();
	TestEqual(TEXT("Bound targets do not change the full CRC"), Copy->GetOrComputeCrc(true).GetValue(),
		DuplicateObject(Bound, GetTransientPackage())->GetOrComputeCrc(true).GetValue());

	// Builder input: the Result keeps the Builders.
	const FPCGDataCollection Deferred = Run(Extrude, { BoxBuilder() }, TEXT("In"),
		ByNormal(FVector::UpVector, 0.9), PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin);
	const TArray<FPCGTaggedData> DeferredResults = Deferred.GetInputsByPin(PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	const UPCGDynMeshResultSelectionFactoryData* DeferredBound = DeferredResults.IsEmpty() ? nullptr : Cast<UPCGDynMeshResultSelectionFactoryData>(DeferredResults[0].Data);
	if (TestNotNull(TEXT("Builder input: the Result is a bound Selector"), DeferredBound) &&
		TestEqual(TEXT("Builder input: one target"), DeferredBound->BoundTargets.Num(), 1))
	{
		TestTrue(TEXT("Builder input: the target is the emitted Builder"), DeferredBound->BoundTargets[0] && DeferredBound->BoundTargets[0]->IsA<UPCGUtilsDynMeshBuilderFactoryData>());
	}
	return true;
}

#endif
