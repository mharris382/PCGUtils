// Copyright Max Harris

// 2026-12-09: the data viewport draws no wireframe overlay of its own (plain edges are the viewport's Mesh Edges show
// flag); a bound Selector draws the unselected mesh as a faint engine wireframe with the selection solid; and a bound
// Selector wired into the engine's Debug node draws that in the level.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DataVisualizations/PCGUtilsDataDisplay.h"
#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Attributes/PCGDynMeshEdgeSeams.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGDebugElement.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

namespace PCGUtilsBoundSelectorDisplayTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags BoundDisplayTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	UPCGDynMeshNormalSelectionFactoryData* BoundDisplayUp()
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		return Factory;
	}

	const UPCGDynamicMeshData* BoundDisplayBox()
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
		return PCGUtilsDynMeshBuilderParity::RealizeWithoutSeeds(Builder, EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	}

	/** Runs Settings on Input with Selector, returning what it put on Pin. */
	TArray<FPCGTaggedData> BoundDisplayRun(UPCGSettings* Settings, const UPCGData* Input, const UPCGData* Selector, FName Pin)
	{
		TArray<FPCGTaggedData> Extra;
		FPCGTaggedData& SelectorInput = Extra.Emplace_GetRef();
		SelectorInput.Data = Selector;
		SelectorInput.Pin = PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		TArray<FPCGTaggedData> Main;
		FPCGTaggedData& MainInput = Main.Emplace_GetRef();
		MainInput.Data = Input;
		MainInput.Pin = PCGUtilsDynMeshProcessConstants::InputPin;
		return PCGUtilsDynMeshBuilderParity::RunNode(Settings, Main, Extra).GetInputsByPin(Pin);
	}

	int32 CountMaterialID(const FDynamicMesh3& Mesh, int32 MaterialID)
	{
		if (!Mesh.HasAttributes() || !Mesh.Attributes()->HasMaterialID()) { return MaterialID == 0 ? Mesh.TriangleCount() : 0; }
		int32 Count = 0;
		for (const int32 TriangleID : Mesh.TriangleIndicesItr()) { Count += Mesh.Attributes()->GetMaterialID()->GetValue(TriangleID) == MaterialID ? 1 : 0; }
		return Count;
	}

	/** True when Material is a wireframe material instance in the display colour. */
	bool IsWireframeDisplayMaterial(const UMaterialInterface* Material)
	{
		const UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(Material);
		if (!Instance || Instance->Parent != PCGUtilsDataDisplay::GetWireframeBaseMaterial()) { return false; }
		FLinearColor Color;
		return Instance->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Color")), Color) && Color.Equals(PCGUtilsDataDisplay::GetWireframeColor(), 1e-3f);
	}

	/** An editor world with a world context, destroyed with the fixture. */
	struct FBoundDisplayWorld
	{
		UWorld* World = nullptr;
		FBoundDisplayWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Editor, false);
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Editor);
			Context.SetCurrentWorld(World);
		}
		~FBoundDisplayWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDataViewportNoWireframeOverlayTest,
	"PCGUtils.DynMesh.Visualization.NoWireframeOverlay", PCGUtilsBoundSelectorDisplayTests::BoundDisplayTestFlags)
bool FPCGUtilsDataViewportNoWireframeOverlayTest::RunTest(const FString&)
{
	using namespace PCGUtilsBoundSelectorDisplayTests;
	const UPCGDynamicMeshData* Box = BoundDisplayBox();
	if (!TestNotNull(TEXT("The box realises"), Box)) { return false; }
	// A plain display mesh: what the data viewport draws for DynMesh Selection data (here an empty selection).
	UPCGDynamicMeshSelectionData* Selection = NewObject<UPCGDynamicMeshSelectionData>();
	FGeometrySelection Empty;
	Empty.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
	Selection->Initialize(Box, MoveTemp(Empty));
	const PCGUtilsDynMeshDisplay::FDisplay Display = PCGUtilsDynMeshDisplay::BuildDisplay(Selection);
	if (!TestTrue(TEXT("The selection display has a mesh"), Display.bHasMesh)) { return false; }
	// Every PCGUtils visualisation (DynMesh Selection, Selectors, Builders, GC) builds its viewport component here.
	UDynamicMeshComponent* Component = PCGUtilsDataDisplay::MakePreviewComponent(Display.DisplayMesh);
	if (!TestNotNull(TEXT("The preview component is made"), Component)) { return false; }
	TestFalse(TEXT("No always-on wireframe overlay"), Component->GetEnableWireframeRenderPass());
	TestEqual(TEXT("It draws the display mesh"), Component->GetMesh()->TriangleCount(), 12);
	TestEqual(TEXT("A plain display mesh has one material slot (vertex colours)"), Component->GetNumMaterials(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBoundSelectorWireframeTest,
	"PCGUtils.DynMesh.Visualization.BoundSelectorWireframe", PCGUtilsBoundSelectorDisplayTests::BoundDisplayTestFlags)
bool FPCGUtilsBoundSelectorWireframeTest::RunTest(const FString&)
{
	using namespace PCGUtilsBoundSelectorDisplayTests;
	using namespace PCGUtilsDynMeshDisplay;
	TestNotNull(TEXT("The engine wireframe material loads by path"), PCGUtilsDataDisplay::GetWireframeBaseMaterial());
	const UPCGDynamicMeshData* Box = BoundDisplayBox();
	if (!TestNotNull(TEXT("The box realises"), Box)) { return false; }

	auto Check = [this](const TCHAR* What, const UPCGData* Data)
	{
		const FDisplay Display = BuildDisplay(Data);
		const FString Label(What);
		if (!TestTrue(Label + TEXT(": drawn"), Display.bHasMesh)) { return; }
		TestTrue(Label + TEXT(": something selected"), Display.HighlightedTriangles > 0);
		TestEqual(Label + TEXT(": every unselected triangle is wireframe"), Display.WireframeTriangles, Display.ShownTriangles - Display.HighlightedTriangles);
		TestEqual(Label + TEXT(": the selected triangles are solid (slot 0)"), CountMaterialID(Display.DisplayMesh, PCGUtilsDataDisplay::VertexColorMaterialID), Display.HighlightedTriangles);
		TestEqual(Label + TEXT(": the rest use the wireframe slot"), CountMaterialID(Display.DisplayMesh, PCGUtilsDataDisplay::WireframeMaterialID), Display.WireframeTriangles);
		const UPCGDynamicMeshData* DisplayData = MakeDisplayData(Display);
		if (TestEqual(Label + TEXT(": two material slots"), DisplayData->GetMaterials().Num(), 2))
		{
			TestTrue(Label + TEXT(": slot 0 is the vertex-colour material"), DisplayData->GetMaterials()[0] == GetDisplayMaterial());
			TestTrue(Label + TEXT(": slot 1 is the engine wireframe in the display grey"), IsWireframeDisplayMaterial(DisplayData->GetMaterials()[1]));
		}
		AddInfo(Label + TEXT(": ") + Display.StatusLine);
	};

	// A topology Result (bound region-layer Selector).
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	const TArray<FPCGTaggedData> Result = BoundDisplayRun(Extrude, Box, BoundDisplayUp(), PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin);
	if (TestEqual(TEXT("Extrude: one Result"), Result.Num(), 1)) { Check(TEXT("Extrude Result"), Result[0].Data); }

	// A Selected output (bound rule).
	UPCGDynMeshEdgeSeamsSettings* Seams = NewObject<UPCGDynMeshEdgeSeamsSettings>();
	Seams->SelectedOutput.bEnabled = true; // off by default since 2026-12-10
	const TArray<FPCGTaggedData> Selected = BoundDisplayRun(Seams, Box, BoundDisplayUp(), PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
	if (TestEqual(TEXT("Set Sharp Edges: one Selected"), Selected.Num(), 1))
	{
		Check(TEXT("Set Sharp Edges Selected"), Selected[0].Data);
		TestEqual(TEXT("Selected: the box's top face (2 triangles)"), BuildDisplay(Selected[0].Data).HighlightedTriangles, 2);
	}
	return true;
}

// The engine Debug node (D on a node, or a Debug node) calls the registered visualisation for the data's class; for a
// bound Selector that is ours, which hands its display mesh (wireframe slot included) to the engine's DynMesh display.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBoundSelectorDebugNodeTest,
	"PCGUtils.DynMesh.Visualization.DebugNodeDrawsBoundSelector", PCGUtilsBoundSelectorDisplayTests::BoundDisplayTestFlags)
bool FPCGUtilsBoundSelectorDebugNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsBoundSelectorDisplayTests;
	const UPCGDynamicMeshData* Box = BoundDisplayBox();
	if (!TestNotNull(TEXT("The box realises"), Box)) { return false; }
	UPCGDynMeshEdgeSeamsSettings* Seams = NewObject<UPCGDynMeshEdgeSeamsSettings>();
	Seams->SelectedOutput.bEnabled = true; // off by default since 2026-12-10
	const TArray<FPCGTaggedData> Selected = BoundDisplayRun(Seams, Box, BoundDisplayUp(), PCGUtilsDynMeshProcessConstants::SelectedOutputPin);
	if (!TestEqual(TEXT("One Selected"), Selected.Num(), 1)) { return false; }

	FBoundDisplayWorld Fixture;
	AActor* Actor = Fixture.World->SpawnActor<AActor>();
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();
	UPCGComponent* PCG = NewObject<UPCGComponent>(Actor, TEXT("PCG"));

	UPCGDebugSettings* Debug = NewObject<UPCGDebugSettings>(GetTransientPackage());
	Debug->TargetActor = Actor;
	FPCGDataCollection Collection;
	FPCGTaggedData& Input = Collection.TaggedData.Emplace_GetRef();
	Input.Data = Selected[0].Data;
	Input.Pin = PCGPinConstants::DefaultInputLabel;
	Collection.TaggedData.Emplace_GetRef().Data = Debug;
	const FPCGElementPtr Element = Debug->GetElement();
	TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, PCG, nullptr)));
	Context->AsyncState.bIsRunningOnMainThread = true;
	Context->AsyncState.NumAvailableTasks = 1;
	bool bDone = false;
	for (int32 Attempt = 0; Attempt < 16 && !bDone; ++Attempt) { bDone = Element->Execute(Context.Get()); }
	TestTrue(TEXT("The Debug node finishes"), bDone);

	TArray<UDynamicMeshComponent*> Drawn;
	Actor->GetComponents<UDynamicMeshComponent>(Drawn);
	if (!TestEqual(TEXT("The Debug node draws one DynMesh component on the target actor"), Drawn.Num(), 1)) { return false; }
	UDynamicMeshComponent* Component = Drawn[0];
	TestEqual(TEXT("It draws the box (12 triangles)"), Component->GetMesh()->TriangleCount(), 12);
	if (TestEqual(TEXT("Two material slots"), Component->GetNumMaterials(), 2))
	{
		TestTrue(TEXT("Slot 0: vertex colours"), Component->GetMaterial(0) == PCGUtilsDynMeshDisplay::GetDisplayMaterial());
		TestTrue(TEXT("Slot 1: the engine wireframe for the unselected mesh"), IsWireframeDisplayMaterial(Component->GetMaterial(1)));
	}
	const FDynamicMesh3& Mesh = *Component->GetMesh();
	TestEqual(TEXT("10 unselected triangles drawn as wireframe"), CountMaterialID(Mesh, PCGUtilsDataDisplay::WireframeMaterialID), 10);
	TestEqual(TEXT("2 selected triangles drawn solid"), CountMaterialID(Mesh, PCGUtilsDataDisplay::VertexColorMaterialID), 2);
	return true;
}

#endif
