// Copyright Max Harris
//
// Named Selection Outputs (2026-12-08): pins only for enabled outputs, what each Boolean and Planar Cut output selects,
// tags, the legacy combined pin, and moving a legacy node to the named outputs. Builder parity and cache identity are
// in PCGUtils.DynMesh.BuilderParity.SelectionOutputs.Named*.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGDynMeshPlanarCut.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Factories/PCGUtilsDynMeshRoutedSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshSelectorOutputsTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGDynamicMeshData* NamedOutputsBox(FVector Center = FVector::ZeroVector, double Size = 100.0)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform(Center), Size, Size, Size, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	TArray<FPCGTaggedData> RunNamedOutputsNode(UPCGSettings* Settings, TArray<FPCGTaggedData> Inputs)
	{
		FPCGDataCollection Input;
		Input.TaggedData = MoveTemp(Inputs);
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData.TaggedData; }
		}
		return {};
	}

	TArray<FPCGTaggedData> RunBoolean(UPCGDynMeshBooleanSettings* Settings, const UPCGDynamicMeshData* A, const UPCGDynamicMeshData* B)
	{
		FPCGTaggedData InA; InA.Data = A; InA.Pin = TEXT("InA"); InA.Tags.Add(TEXT("MeshTag"));
		FPCGTaggedData InB; InB.Data = B; InB.Pin = TEXT("InB");
		return RunNamedOutputsNode(Settings, { InA, InB });
	}

	TArray<FPCGTaggedData> OnPin(const TArray<FPCGTaggedData>& Output, FName Pin)
	{
		return Output.FilterByPredicate([Pin](const FPCGTaggedData& Data) { return Data.Pin == Pin; });
	}

	TSet<int32> Select(const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGDynamicMeshData* Data, EGeometryElementType Type)
	{
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		const FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, *Data->GetDynamicMesh()->GetMeshPtr(), Domain);
		FGeometrySelection Selection;
		TSet<int32> IDs;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Evaluation, nullptr, Selection)) { return IDs; }
		if (Selection.IsEmpty()) { return IDs; }
		// Edge selections encode triangle-edge pairs, not edge IDs: decode the way consumers do.
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> Array;
		Script.ConvertToMeshIndexArray(*Data->GetDynamicMesh()->GetMeshPtr(), Array, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		IDs.Append(Array);
		return IDs;
	}

	const UPCGUtilsDynMeshSelectionFactoryData* Single(const TArray<FPCGTaggedData>& Output, FName Pin)
	{
		const TArray<FPCGTaggedData> Data = OnPin(Output, Pin);
		return Data.Num() == 1 ? Cast<UPCGUtilsDynMeshSelectionFactoryData>(Data[0].Data) : nullptr;
	}

	const UPCGUtilsDynMeshSelectionFactoryData* ByTag(const TArray<FPCGTaggedData>& Output, FName Pin, const TCHAR* Tag)
	{
		for (const FPCGTaggedData& Data : OnPin(Output, Pin))
		{
			if (Data.Tags.Contains(Tag)) { return Cast<UPCGUtilsDynMeshSelectionFactoryData>(Data.Data); }
		}
		return nullptr;
	}

	bool OnCubeSurface(const FVector& P, const FVector& Center, double Size)
	{
		const FVector Local = (P - Center).GetAbs();
		return FMath::IsNearlyEqual(Local.GetMax(), Size * 0.5, 1.e-3);
	}

	TArray<FName> SelectorPinLabels(const UPCGNode* Node)
	{
		TArray<FName> Labels;
		for (const UPCGPin* Pin : Node->GetOutputPins())
		{
			if (Pin && Pin->Properties.AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId())) { Labels.Add(Pin->Properties.Label); }
		}
		return Labels;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsNamedSelectorOutputPinsTest, "PCGUtils.DynMesh.SelectorOutputs.Pins", PCGUtilsDynMeshSelectorOutputsTests::Flags)
bool FPCGUtilsNamedSelectorOutputPinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorOutputsTests;
	UPCGNode* Node = NewObject<UPCGNode>();
	UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>(Node);
	Boolean->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	Node->SetSettingsInterface(Boolean);
	TestEqual(TEXT("A new Boolean has no Selector pins"), SelectorPinLabels(Node).Num(), 0);
	TestNull(TEXT("A new Boolean has no combined Selector pin"), Node->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin));
	TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
	Boolean->GetSelectorOutputs(Declared);
	TestEqual(TEXT("Boolean declares nine outputs"), Declared.Num(), 9);

	Boolean->SeamOutput.bEnabled = true;
	Boolean->OverlappingOutput.bEnabled = true;
	Node->SetSettingsInterface(Boolean);
	const TArray<FName> Labels = SelectorPinLabels(Node);
	TestEqual(TEXT("Two outputs enabled: two gold pins"), Labels.Num(), 2);
	TestTrue(TEXT("Overlapping pin, in declaration order"), Labels.IsValidIndex(0) && Labels[0] == FName(TEXT("Overlapping")));
	TestTrue(TEXT("Seam pin"), Labels.IsValidIndex(1) && Labels[1] == FName(TEXT("Seam")));
	if (const UPCGPin* Seam = Node->GetOutputPin(TEXT("Seam")))
	{
		TestTrue(TEXT("The pin's current type stays the bound Selector"), Seam->GetCurrentTypesID() == FPCGDataTypeIdentifier(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId()));
		TestTrue(TEXT("Named pins come after the main output"), Node->GetOutputPins().IndexOfByKey(Seam) > Node->GetOutputPins().IndexOfByKey(Node->GetOutputPin(TEXT("Out"))));
	}
	// Unavailable outputs add no pin even when enabled: a Trim keeps no InB faces, so no Seam.
	Boolean->BooleanOperation = EGeometryScriptBooleanOperation::TrimInside;
	Node->SetSettingsInterface(Boolean);
	TestNull(TEXT("Seam has no pin for a Trim"), Node->GetOutputPin(TEXT("Seam")));
	TestNotNull(TEXT("Overlapping keeps its pin for a Trim"), Node->GetOutputPin(TEXT("Overlapping")));
	Boolean->OverlappingOutput.bEnabled = false;
	Boolean->SeamOutput.bEnabled = false;
	Node->SetSettingsInterface(Boolean);
	TestEqual(TEXT("Disabling removes the pins"), SelectorPinLabels(Node).Num(), 0);

	// Separate Operand Contributions builds its own pins: the named pins still follow.
	Boolean->BooleanOperation = EGeometryScriptBooleanOperation::Union;
	Boolean->bSeparateOperandContributions = true;
	Boolean->InBFacesOutput.bEnabled = true;
	Node->SetSettingsInterface(Boolean);
	TestNotNull(TEXT("Separated mode: InB Faces pin"), Node->GetOutputPin(TEXT("InB Faces")));

	UPCGNode* CutNode = NewObject<UPCGNode>();
	UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>(CutNode);
	CutNode->SetSettingsInterface(Cut);
	// Since 2026-12-09 every process with a Selector input has the Selected output (on for new nodes); no named output
	// pin is on by default.
	TestTrue(TEXT("A new Planar Cut has no named Selector output pins, only Selected"),
		SelectorPinLabels(CutNode) == TArray<FName>({ PCGUtilsDynMeshProcessConstants::SelectedOutputPin }));
	Cut->FillOutput.bEnabled = true;
	Cut->Options.bFillHoles = false;
	CutNode->SetSettingsInterface(Cut);
	TestNull(TEXT("Fill has no pin without Fill Holes"), CutNode->GetOutputPin(TEXT("Fill")));
	Cut->Options.bFillHoles = true;
	CutNode->SetSettingsInterface(Cut);
	TestNotNull(TEXT("Fill has a pin with Fill Holes"), CutNode->GetOutputPin(TEXT("Fill")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsNamedSelectorOutputsBooleanTest, "PCGUtils.DynMesh.SelectorOutputs.Boolean", PCGUtilsDynMeshSelectorOutputsTests::Flags)
bool FPCGUtilsNamedSelectorOutputsBooleanTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorOutputsTests;
	const FVector BCenter(40, 15, 10);
	const double BSize = 80.0;
	const UPCGDynamicMeshData* A = NamedOutputsBox();
	const UPCGDynamicMeshData* B = NamedOutputsBox(BCenter, BSize);
	for (const EGeometryScriptBooleanOperation Operation : { EGeometryScriptBooleanOperation::Subtract, EGeometryScriptBooleanOperation::Union })
	{
		const FString Name = Operation == EGeometryScriptBooleanOperation::Subtract ? TEXT("box - box") : TEXT("box + box");
		UPCGDynMeshBooleanSettings* Named = NewObject<UPCGDynMeshBooleanSettings>();
		Named->BooleanOperation = Operation;
		TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
		Named->GetSelectorOutputs(Declared);
		for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared) { const_cast<FPCGUtilsDynMeshSelectorOutputSettings*>(Output.Settings)->bEnabled = true; }
		Named->SeamOutput.Tag = TEXT("MySeam");
		const TArray<FPCGTaggedData> Output = RunBoolean(Named, A, B);
		const TArray<FPCGTaggedData> Meshes = OnPin(Output, TEXT("Out"));
		if (!TestEqual(FString::Printf(TEXT("%s: one result"), *Name), Meshes.Num(), 1)) { continue; }
		const UPCGDynamicMeshData* Result = CastChecked<UPCGDynamicMeshData>(Meshes[0].Data);
		const FDynamicMesh3& Mesh = *Result->GetDynamicMesh()->GetMeshPtr();

		// One bound Selector per available output, on its own pin, bound to the result.
		for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output2 : Named->GetEnabledSelectorOutputs())
		{
			const TArray<FPCGTaggedData> OnThisPin = OnPin(Output, Output2.PinLabel);
			if (!TestEqual(FString::Printf(TEXT("%s: one Selector on %s"), *Name, *Output2.PinLabel.ToString()), OnThisPin.Num(), 1)) { continue; }
			const UPCGDynMeshRegionLayerSelectionFactoryData* Selector = Cast<UPCGDynMeshRegionLayerSelectionFactoryData>(OnThisPin[0].Data);
			if (!TestNotNull(TEXT("A region-layer (bound) Selector"), Selector)) { continue; }
			TestTrue(TEXT("Bound to the result"), Selector->BoundTargets.Contains(Result));
			TestEqual(TEXT("Names its output for the Summary"), Selector->OutputLabel, Output2.PinLabel);
			// Tags: only the output's own tag, never the mesh's.
			TestFalse(TEXT("No mesh tags on a named output"), OnThisPin[0].Tags.Contains(TEXT("MeshTag")));
			TestEqual(TEXT("Tags"), OnThisPin[0].Tags.Num(), Output2.GetTag().IsNone() ? 0 : 1);
		}
		TestTrue(TEXT("Seam carries its tag"), OnPin(Output, TEXT("Seam")).Num() == 1 && OnPin(Output, TEXT("Seam"))[0].Tags.Contains(TEXT("MySeam")));
		TestEqual(TEXT("New Groups has no pin for this operation"), OnPin(Output, TEXT("New Groups")).Num(), 0);

		const TSet<int32> InA = Select(Single(Output, TEXT("InA Faces")), Result, EGeometryElementType::Face);
		const TSet<int32> InB = Select(Single(Output, TEXT("InB Faces")), Result, EGeometryElementType::Face);
		const TSet<int32> Fill = Select(Single(Output, TEXT("Hole Fill")), Result, EGeometryElementType::Face);
		const TSet<int32> Split = Select(Single(Output, TEXT("Split Faces")), Result, EGeometryElementType::Face);
		const TSet<int32> Seam = Select(Single(Output, TEXT("Seam")), Result, EGeometryElementType::Edge);
		const TSet<int32> Rim = Select(Single(Output, TEXT("Overlapping")), Result, EGeometryElementType::Edge);
		const TSet<int32> Open = Select(Single(Output, TEXT("Open Cut Edges")), Result, EGeometryElementType::Edge);
		TestTrue(FString::Printf(TEXT("%s: InA and InB faces are disjoint and nonempty"), *Name), !InA.IsEmpty() && !InB.IsEmpty() && InA.Intersect(InB).IsEmpty());
		TestEqual(FString::Printf(TEXT("%s: InA + InB + Hole Fill = every face"), *Name), InA.Num() + InB.Num() + Fill.Num(), Mesh.TriangleCount());
		TestTrue(FString::Printf(TEXT("%s: closed boxes leave nothing open"), *Name), Open.IsEmpty() && Fill.IsEmpty());
		TestTrue(FString::Printf(TEXT("%s: split faces are InA faces"), *Name), !Split.IsEmpty() && Split.Difference(InA).IsEmpty());
		for (const int32 TriangleID : InB)
		{
			const FIndex3i Corners = Mesh.GetTriangle(TriangleID);
			bool bOnB = true;
			for (int32 C = 0; C < 3; ++C) { bOnB &= OnCubeSurface(Mesh.GetVertex(Corners[C]), BCenter, BSize); }
			if (!bOnB) { AddError(FString::Printf(TEXT("%s: InB face %d is not on InB's surface"), *Name, TriangleID)); break; }
		}
		TestTrue(FString::Printf(TEXT("%s: the seam is nonempty and part of the rim (InA meets only InB here)"), *Name), !Seam.IsEmpty() && Seam.Difference(Rim).IsEmpty() && Seam.Num() == Rim.Num());

		// Overlapping and Effected select exactly what the old snapshot Selectors did, in every domain.
		UPCGDynMeshBooleanSettings* Legacy = NewObject<UPCGDynMeshBooleanSettings>();
		Legacy->BooleanOperation = Operation;
		Legacy->bOutputSelectors = true;
		Legacy->bLegacySnapshotSelectors = true;
		const TArray<FPCGTaggedData> LegacyOutput = RunBoolean(Legacy, A, B);
		const UPCGDynamicMeshData* LegacyResult = CastChecked<UPCGDynamicMeshData>(OnPin(LegacyOutput, TEXT("Out"))[0].Data);
		TestEqual(FString::Printf(TEXT("%s: same geometry as the legacy node"), *Name), LegacyResult->GetDynamicMesh()->GetMeshPtr()->TriangleCount(), Mesh.TriangleCount());
		for (const bool bAdjacent : { false, true })
		{
			Named->bIncludeAdjacentVertices = bAdjacent;
			Legacy->bIncludeAdjacentVertices = bAdjacent;
			const TArray<FPCGTaggedData> NamedRun = bAdjacent ? RunBoolean(Named, A, B) : Output;
			const TArray<FPCGTaggedData> LegacyRun = bAdjacent ? RunBoolean(Legacy, A, B) : LegacyOutput;
			const UPCGDynamicMeshData* NamedMesh = CastChecked<UPCGDynamicMeshData>(OnPin(NamedRun, TEXT("Out"))[0].Data);
			const UPCGDynamicMeshData* LegacyMesh = CastChecked<UPCGDynamicMeshData>(OnPin(LegacyRun, TEXT("Out"))[0].Data);
			for (const TPair<const TCHAR*, const TCHAR*> Pair : { TPair<const TCHAR*, const TCHAR*>(TEXT("Overlapping"), TEXT("Overlapping")), TPair<const TCHAR*, const TCHAR*>(TEXT("Effected"), TEXT("Effected")) })
			{
				const UPCGUtilsDynMeshSelectionFactoryData* New = Single(NamedRun, Pair.Key);
				const UPCGUtilsDynMeshSelectionFactoryData* Old = ByTag(LegacyRun, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, Pair.Value);
				if (!TestNotNull(TEXT("Named output emitted"), New) || !TestNotNull(TEXT("Legacy snapshot emitted"), Old)) { continue; }
				for (const EGeometryElementType Type : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
				{
					// Same geometry, same element IDs: the tracked Boolean is deterministic.
					const TSet<int32> NewIDs = Select(New, NamedMesh, Type);
					const TSet<int32> OldIDs = Select(Old, LegacyMesh, Type);
					TestTrue(FString::Printf(TEXT("%s, adjacent %d: %s (domain %d) equals the snapshot (%d vs %d)"), *Name, int32(bAdjacent), Pair.Key, int32(Type), NewIDs.Num(), OldIDs.Num()),
						!NewIDs.IsEmpty() && NewIDs.Num() == OldIDs.Num() && NewIDs.Difference(OldIDs).IsEmpty());
				}
			}
		}
	}
	// New Groups: only for New PolyGroup operations, where it selects faces.
	{
		UPCGDynMeshBooleanSettings* Groups = NewObject<UPCGDynMeshBooleanSettings>();
		Groups->BooleanOperation = EGeometryScriptBooleanOperation::NewPolyGroupInside;
		Groups->NewGroupsOutput.bEnabled = true;
		const TArray<FPCGTaggedData> Output = RunBoolean(Groups, A, B);
		const TArray<FPCGTaggedData> Meshes = OnPin(Output, TEXT("Out"));
		if (TestEqual(TEXT("New PolyGroup: one result"), Meshes.Num(), 1))
		{
			TestFalse(TEXT("New Groups selects the new group's faces"), Select(Single(Output, TEXT("New Groups")), CastChecked<UPCGDynamicMeshData>(Meshes[0].Data), EGeometryElementType::Face).IsEmpty());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsNamedSelectorOutputsPlanarCutTest, "PCGUtils.DynMesh.SelectorOutputs.PlanarCut", PCGUtilsDynMeshSelectorOutputsTests::Flags)
bool FPCGUtilsNamedSelectorOutputsPlanarCutTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorOutputsTests;
	UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
	Cut->CutOutput.bEnabled = true;
	Cut->FillOutput.bEnabled = true;
	Cut->KeptFacesOutput.bEnabled = true;
	FPCGTaggedData In; In.Data = NamedOutputsBox(); In.Pin = PCGUtilsDynMeshProcessConstants::InputPin;
	const TArray<FPCGTaggedData> Output = RunNamedOutputsNode(Cut, { In });
	const TArray<FPCGTaggedData> Meshes = OnPin(Output, PCGUtilsDynMeshProcessConstants::OutputPin);
	if (!TestEqual(TEXT("One result"), Meshes.Num(), 1)) { return false; }
	const UPCGDynamicMeshData* Result = CastChecked<UPCGDynamicMeshData>(Meshes[0].Data);
	const FDynamicMesh3& Mesh = *Result->GetDynamicMesh()->GetMeshPtr();
	const TSet<int32> CutEdges = Select(Single(Output, TEXT("Cut")), Result, EGeometryElementType::Edge);
	const TSet<int32> Fill = Select(Single(Output, TEXT("Fill")), Result, EGeometryElementType::Face);
	const TSet<int32> Kept = Select(Single(Output, TEXT("Kept Faces")), Result, EGeometryElementType::Face);
	TestTrue(TEXT("The cut outline is nonempty and lies on the plane"), !CutEdges.IsEmpty());
	for (const int32 EdgeID : CutEdges)
	{
		const FIndex2i V = Mesh.GetEdgeV(EdgeID);
		if (!FMath::IsNearlyZero(Mesh.GetVertex(V.A).Z, 1.e-3) || !FMath::IsNearlyZero(Mesh.GetVertex(V.B).Z, 1.e-3)) { AddError(TEXT("A Cut edge is off the plane")); break; }
	}
	TestTrue(TEXT("Fill and Kept Faces partition the faces"), !Fill.IsEmpty() && Fill.Intersect(Kept).IsEmpty() && Fill.Num() + Kept.Num() == Mesh.TriangleCount());

	// The same as the old snapshot Selectors.
	UPCGDynMeshPlanarCutSettings* Legacy = NewObject<UPCGDynMeshPlanarCutSettings>();
	Legacy->bOutputSelectors = true;
	Legacy->bLegacySnapshotSelectors = true;
	const TArray<FPCGTaggedData> LegacyOutput = RunNamedOutputsNode(Legacy, { In });
	const UPCGDynamicMeshData* LegacyResult = CastChecked<UPCGDynamicMeshData>(OnPin(LegacyOutput, PCGUtilsDynMeshProcessConstants::OutputPin)[0].Data);
	for (const EGeometryElementType Type : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
	{
		const TSet<int32> NewCut = Select(Single(Output, TEXT("Cut")), Result, Type);
		const TSet<int32> OldCut = Select(ByTag(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, TEXT("Cut")), LegacyResult, Type);
		TestTrue(FString::Printf(TEXT("Cut (domain %d) equals the snapshot"), int32(Type)), NewCut.Num() == OldCut.Num() && NewCut.Difference(OldCut).IsEmpty());
		const TSet<int32> NewFill = Select(Single(Output, TEXT("Fill")), Result, Type);
		const TSet<int32> OldFill = Select(ByTag(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, TEXT("Fill")), LegacyResult, Type);
		TestTrue(FString::Printf(TEXT("Fill (domain %d) equals the snapshot"), int32(Type)), NewFill.Num() == OldFill.Num() && NewFill.Difference(OldFill).IsEmpty());
	}
	return true;
}

// The legacy combined pin keeps its meaning, and unticking it moves the node to the named outputs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsNamedSelectorOutputsLegacyTest, "PCGUtils.DynMesh.SelectorOutputs.Legacy", PCGUtilsDynMeshSelectorOutputsTests::Flags)
bool FPCGUtilsNamedSelectorOutputsLegacyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorOutputsTests;
	const UPCGDynamicMeshData* A = NamedOutputsBox();
	const UPCGDynamicMeshData* B = NamedOutputsBox(FVector(40, 15, 10), 80.0);
	UPCGNode* Node = NewObject<UPCGNode>();
	UPCGDynMeshBooleanSettings* Legacy = NewObject<UPCGDynMeshBooleanSettings>(Node);
	Legacy->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	Legacy->bOutputSelectors = true;
	Legacy->OverlappingSelectorTag = TEXT("Rim");
	Node->SetSettingsInterface(Legacy);
	const UPCGPin* Combined = Node->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
	if (TestNotNull(TEXT("The legacy combined pin is still there"), Combined))
	{
		TestTrue(TEXT("Layer-backed legacy pin is gold"), Combined->Properties.AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId()));
	}
	TestEqual(TEXT("A legacy node has only its combined gold pin, no named pins"), SelectorPinLabels(Node).Num(), 1);
	const TArray<FPCGTaggedData> LegacyOutput = RunBoolean(Legacy, A, B);
	TestEqual(TEXT("Two tagged Selectors on the combined pin"), OnPin(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin).Num(), 2);
	const UPCGUtilsDynMeshSelectionFactoryData* OldRim = ByTag(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, TEXT("Rim"));
	TestTrue(TEXT("Legacy Selectors inherit the mesh's tags, as before"), OnPin(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin)[0].Tags.Contains(TEXT("MeshTag")));

	// Enabling Split Faces must not widen the legacy Effected (value 5 is now written for that output).
	Legacy->SplitFacesOutput.bEnabled = true;
	const TArray<FPCGTaggedData> WithSplit = RunBoolean(Legacy, A, B);
	const UPCGDynamicMeshData* WithSplitMesh = CastChecked<UPCGDynamicMeshData>(OnPin(WithSplit, TEXT("Out"))[0].Data);
	const UPCGDynamicMeshData* LegacyMesh = CastChecked<UPCGDynamicMeshData>(OnPin(LegacyOutput, TEXT("Out"))[0].Data);
	TestEqual(TEXT("Split Faces output leaves legacy Effected unchanged"),
		Select(ByTag(WithSplit, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, TEXT("Effected")), WithSplitMesh, EGeometryElementType::Face).Num(),
		Select(ByTag(LegacyOutput, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin, TEXT("Effected")), LegacyMesh, EGeometryElementType::Face).Num());
	Legacy->SplitFacesOutput.bEnabled = false;

#if WITH_EDITOR
	// Untick Combined Selector Pin (Legacy): the regions become named outputs with the same tags.
	Legacy->bLegacySnapshotSelectors = true;
	Legacy->bOutputSelectors = false;
	FProperty* Property = FindFProperty<FProperty>(UPCGDynMeshBooleanSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UPCGDynMeshBooleanSettings, bOutputSelectors));
	FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
	Legacy->PostEditChangeProperty(Event);
	TestTrue(TEXT("Overlapping enabled with the legacy tag"), Legacy->OverlappingOutput.bEnabled && Legacy->OverlappingOutput.Tag == FName(TEXT("Rim")));
	TestTrue(TEXT("Effected enabled with the legacy tag"), Legacy->EffectedOutput.bEnabled && Legacy->EffectedOutput.Tag == FName(TEXT("Effected")));
	TestFalse(TEXT("The snapshot flag is cleared"), Legacy->bLegacySnapshotSelectors);
	Node->SetSettingsInterface(Legacy);
	TestNull(TEXT("The combined pin is gone"), Node->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin));
	TestNotNull(TEXT("Overlapping pin"), Node->GetOutputPin(TEXT("Overlapping")));
	TestNotNull(TEXT("Effected pin"), Node->GetOutputPin(TEXT("Effected")));
	const TArray<FPCGTaggedData> Moved = RunBoolean(Legacy, A, B);
	const UPCGDynamicMeshData* MovedMesh = CastChecked<UPCGDynamicMeshData>(OnPin(Moved, TEXT("Out"))[0].Data);
	const TArray<FPCGTaggedData> RimData = OnPin(Moved, TEXT("Overlapping"));
	if (TestEqual(TEXT("One Overlapping Selector"), RimData.Num(), 1))
	{
		TestTrue(TEXT("It carries the old tag"), RimData[0].Tags.Contains(TEXT("Rim")));
		for (const EGeometryElementType Type : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
		{
			const TSet<int32> New = Select(Cast<UPCGUtilsDynMeshSelectionFactoryData>(RimData[0].Data), MovedMesh, Type);
			const TSet<int32> Old = Select(OldRim, LegacyMesh, Type);
			TestTrue(FString::Printf(TEXT("Moved Overlapping (domain %d) selects what the combined pin did"), int32(Type)), New.Num() == Old.Num() && New.Difference(Old).IsEmpty());
		}
	}

	UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
	Cut->bOutputSelectors = true;
	Cut->CutSelectorTag = TEXT("Outline");
	Cut->bOutputSelectors = false;
	FPropertyChangedEvent CutEvent(FindFProperty<FProperty>(UPCGDynMeshPlanarCutSettings::StaticClass(), GET_MEMBER_NAME_CHECKED(UPCGDynMeshPlanarCutSettings, bOutputSelectors)), EPropertyChangeType::ValueSet);
	Cut->PostEditChangeProperty(CutEvent);
	TestTrue(TEXT("Planar Cut: Cut enabled with the legacy tag"), Cut->CutOutput.bEnabled && Cut->CutOutput.Tag == FName(TEXT("Outline")));
	TestTrue(TEXT("Planar Cut: Fill enabled with the legacy tag"), Cut->FillOutput.bEnabled && Cut->FillOutput.Tag == FName(TEXT("Fill")));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsLayerRuleTest, "PCGUtils.DynMesh.SelectorOutputs.LayerRule", PCGUtilsDynMeshSelectorOutputsTests::Flags)
bool FPCGUtilsLayerRuleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshSelectorOutputsTests;
	// A 2x1 strip of quads: faces 0,1 value 1; faces 2,3 value 2. One interface edge (the shared diagonal-free middle).
	FDynamicMesh3 Mesh;
	Mesh.EnableAttributes();
	const int32 V[6] = { Mesh.AppendVertex(FVector3d(0, 0, 0)), Mesh.AppendVertex(FVector3d(1, 0, 0)), Mesh.AppendVertex(FVector3d(2, 0, 0)),
		Mesh.AppendVertex(FVector3d(0, 1, 0)), Mesh.AppendVertex(FVector3d(1, 1, 0)), Mesh.AppendVertex(FVector3d(2, 1, 0)) };
	const int32 T[4] = { Mesh.AppendTriangle(V[0], V[1], V[4]), Mesh.AppendTriangle(V[0], V[4], V[3]), Mesh.AppendTriangle(V[1], V[2], V[5]), Mesh.AppendTriangle(V[1], V[5], V[4]) };
	PCGUtilsDynMeshLayerRules::StampLayer(Mesh, TEXT("Regions"), [&T](int32 TriangleID) { return TriangleID == T[0] || TriangleID == T[1] ? 1 : 2; });
	const FDynamicMeshPolygroupAttribute* Layer = Mesh.Attributes()->GetPolygroupLayer(0);
	const FPCGUtilsDynMeshLayerRule Interface = FPCGUtilsDynMeshLayerRule().AddInterface({ 1 }, { 2 });
	TestEqual(TEXT("Interface: natively edges"), Interface.GetNaturalElementType(), EGeometryElementType::Edge);
	const TSet<int32> Edges = Interface.Evaluate(Mesh, Layer, EGeometryElementType::Edge);
	TestEqual(TEXT("Interface: the one edge between the two regions"), Edges.Num(), 1);
	TestEqual(TEXT("Interface, Vertex domain: its two ends"), Interface.Evaluate(Mesh, Layer, EGeometryElementType::Vertex).Num(), 2);
	TestEqual(TEXT("Interface, Face domain: the faces either side"), Interface.Evaluate(Mesh, Layer, EGeometryElementType::Face).Num(), 2);
	FPCGUtilsDynMeshLayerRule NoFaces;
	NoFaces.AddInterface({ 1 }, {}, /*bFacesInFaceDomain=*/false);
	TestEqual(TEXT("bFacesInFaceDomain off: nothing in the Face domain"), NoFaces.Evaluate(Mesh, Layer, EGeometryElementType::Face).Num(), 0);
	FPCGUtilsDynMeshLayerRule Adjacent = Interface;
	Adjacent.bAdjacentCornersInVertexDomain = true;
	TestEqual(TEXT("Adjacent corners: both faces' corners"), Adjacent.Evaluate(Mesh, Layer, EGeometryElementType::Vertex).Num(), 4);
	const FPCGUtilsDynMeshLayerRule Faces = FPCGUtilsDynMeshLayerRule().AddFaces({ 1 });
	TestEqual(TEXT("Faces: natively faces"), Faces.GetNaturalElementType(), EGeometryElementType::Face);
	TestEqual(TEXT("Faces {1}"), Faces.Evaluate(Mesh, Layer, EGeometryElementType::Face).Num(), 2);
	TestEqual(TEXT("Open edges of region 2"), FPCGUtilsDynMeshLayerRule().AddOpenEdges({ 2 }).Evaluate(Mesh, Layer, EGeometryElementType::Edge).Num(), 3);
	TestEqual(TEXT("No layer: an empty match"), Faces.Evaluate(Mesh, nullptr, EGeometryElementType::Face).Num(), 0);
	TestTrue(TEXT("Describe names the terms"), Interface.Describe().Contains(TEXT("edges 1 / 2")));
	return true;
}

#endif
