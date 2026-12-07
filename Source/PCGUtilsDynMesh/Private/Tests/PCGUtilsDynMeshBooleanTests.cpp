// Copyright Max Harris

#include "Misc/AutomationTest.h"

// These tests cover the snapshot Selection Outputs (element IDs routed by mesh identity), which since 2026-12-07 only
// nodes saved before then with Output Selectors on keep (Snapshot Selection Outputs (Legacy)). New nodes use the
// layer-backed Selectors, covered by PCGUtils.DynMesh.BuilderParity.SelectionOutputs.*.
#include "Factories/PCGUtilsDynMeshRoutedSelectionFactory.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGBasePointData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Conversion/PCGDynamicMeshSelectionToPoints.h"
#include "Factories/PCGUtilsDynMeshOperandProcessBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshProcessBuilderFactory.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBooleanTests
{
	UPCGDynamicMeshData* Box(FVector Center = FVector::ZeroVector, double Size = 100.0)
	{
		auto* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform(Center), Size, Size, Size, 0, 0, 0,
			EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGPrimitiveBuilderFactoryData* BoxBuilder(double Size)
	{
		auto* Primitive = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Primitive->DimensionX = Primitive->DimensionY = Primitive->DimensionZ = Size;
		Primitive->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		auto* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Primitive;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	FPCGTaggedData Tagged(const UPCGData* Data, const TCHAR* Tag)
	{
		FPCGTaggedData Result;
		Result.Data = Data;
		Result.Tags.Add(Tag);
		return Result;
	}

	TArray<FPCGTaggedData> Run(UPCGDynMeshBooleanSettings* Settings,
		TArray<FPCGTaggedData> A, TArray<FPCGTaggedData> B)
	{
		FPCGDataCollection Input;
		for (FPCGTaggedData& Data : A) { Data.Pin = TEXT("InA"); Input.TaggedData.Add(Data); }
		for (FPCGTaggedData& Data : B) { Data.Pin = TEXT("InB"); Input.TaggedData.Add(Data); }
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

	const UE::Geometry::FDynamicMesh3& Mesh(const UPCGDynamicMeshData* Data)
	{
		return *Data->GetDynamicMesh()->GetMeshPtr();
	}

	/** True when P is on the surface of an axis-aligned cube. */
	bool OnBoxSurface(const FVector& P, const FVector& Center, double Size)
	{
		const FVector Local = (P - Center).GetAbs();
		const double Half = Size * 0.5;
		return Local.GetMax() <= Half + 1.e-3 && Local.GetMax() >= Half - 1.e-3;
	}

	bool SameMesh(const UPCGDynamicMeshData* A, const UPCGDynamicMeshData* B)
	{
		const auto& MA = Mesh(A);
		const auto& MB = Mesh(B);
		if (MA.VertexCount() != MB.VertexCount() || MA.TriangleCount() != MB.TriangleCount()) { return false; }
		for (int32 ID : MA.VertexIndicesItr())
		{
			if (!MB.IsVertex(ID) || !MA.GetVertex(ID).Equals(MB.GetVertex(ID), 0.001)) { return false; }
		}
		for (int32 ID : MA.TriangleIndicesItr())
		{
			if (!MB.IsTriangle(ID) || MA.GetTriangle(ID) != MB.GetTriangle(ID) ||
				MA.GetTriangleGroup(ID) != MB.GetTriangleGroup(ID)) { return false; }
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanPassthroughTest,
	"PCGUtils.DynMesh.Boolean.MissingOperandPassthrough", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanPassthroughTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	const UPCGData* Sources[] = { Box(), BoxBuilder(100.0) };
	for (const UPCGData* Source : Sources)
	{
		for (int32 Op = 0; Op <= static_cast<int32>(EGeometryScriptBooleanOperation::NewPolyGroupOutside); ++Op)
		{
			Settings->BooleanOperation = static_cast<EGeometryScriptBooleanOperation>(Op);
			for (int32 Mode = 0; Mode < 3; ++Mode)
			{
				Settings->Mode = static_cast<EPCGBooleanOperationMode>(Mode);
				Settings->TagInheritanceMode = EPCGBooleanOperationTagInheritanceMode::B;
				Settings->bSelfUnionOperand = Settings->bAssignOperandPolygroup = true;
				const auto Output = Run(Settings, { Tagged(Source, TEXT("Primary")), Tagged(Source, TEXT("Second")) }, {});
				TestEqual(TEXT("Missing operand emits every primary"), Output.Num(), 2);
				if (Output.Num() != 2) { return false; }
				TestTrue(TEXT("Passthrough retains object identity"), Output[0].Data == Source && Output[1].Data == Source);
				TestTrue(TEXT("Passthrough retains tags even in B-only tag mode"), Output[0].Tags.Contains(TEXT("Primary")));
				TestEqual(TEXT("Passthrough uses Out pin"), Output[0].Pin, FName(TEXT("Out")));
			}
		}
	}
	TestEqual(TEXT("No primary produces no output"), Run(Settings, {}, { Tagged(Box(), TEXT("Operand")) }).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanVanillaTest,
	"PCGUtils.DynMesh.Boolean.VanillaParityAndOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanVanillaTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	auto* A = Box();
	auto* B = Box(FVector(40.0, 15.0, 10.0), 80.0);
	auto* ACopy = CastChecked<UPCGDynamicMeshData>(A->DuplicateData(nullptr));
	auto* BCopy = CastChecked<UPCGDynamicMeshData>(B->DuplicateData(nullptr));
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->BooleanOperationOptions.bAllowEmptyResult = true;
	for (int32 Op = 0; Op <= static_cast<int32>(EGeometryScriptBooleanOperation::NewPolyGroupOutside); ++Op)
	{
		Settings->BooleanOperation = static_cast<EGeometryScriptBooleanOperation>(Op);
		auto* Expected = CastChecked<UPCGDynamicMeshData>(A->DuplicateData(nullptr));
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Expected->GetMutableDynamicMesh(), FTransform::Identity,
			B->GetMutableDynamicMesh(), FTransform::Identity, Settings->BooleanOperation, Settings->BooleanOperationOptions);
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		if (!TestEqual(TEXT("Boolean emits one result"), Output.Num(), 1)) { return false; }
		const auto* Actual = CastChecked<UPCGDynamicMeshData>(Output[0].Data);
		TestTrue(TEXT("Geometry matches vanilla Geometry Script"), SameMesh(Expected, Actual));
		TestTrue(TEXT("Output has both tags"), Output[0].Tags.Contains(TEXT("A")) && Output[0].Tags.Contains(TEXT("B")));
		TestTrue(TEXT("Output owns a new mesh"), Actual != A);
	}
	TestTrue(TEXT("Primary unchanged"), SameMesh(A, ACopy));
	TestTrue(TEXT("Operand unchanged"), SameMesh(B, BCopy));
	// Present-but-empty is distinct from no data: intersection must run and can return empty.
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Intersection;
	const auto EmptyOutput = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(NewObject<UPCGDynamicMeshData>(), TEXT("B")) });
	if (!TestEqual(TEXT("Empty operand still executes"), EmptyOutput.Num(), 1)) { return false; }
	TestEqual(TEXT("Intersection with empty mesh is empty"), Mesh(CastChecked<UPCGDynamicMeshData>(EmptyOutput[0].Data)).TriangleCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanPairingTest,
	"PCGUtils.DynMesh.Boolean.PairingAndTags", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanPairingTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Union;
	const TArray<FPCGTaggedData> A { Tagged(Box(), TEXT("A1")), Tagged(Box(FVector(10, 0, 0)), TEXT("A2")) };
	const TArray<FPCGTaggedData> B { Tagged(Box(FVector(25, 0, 0)), TEXT("B1")), Tagged(Box(FVector(50, 0, 0)), TEXT("B2")) };
	for (int32 Mode = 0; Mode < 3; ++Mode)
	{
		Settings->Mode = static_cast<EPCGBooleanOperationMode>(Mode);
		for (int32 TagMode = 0; TagMode < 3; ++TagMode)
		{
			Settings->TagInheritanceMode = static_cast<EPCGBooleanOperationTagInheritanceMode>(TagMode);
			const auto Output = Run(Settings, A, B);
			if (!TestEqual(TEXT("Correct output count"), Output.Num(), Mode == 2 ? 4 : 2)) { return false; }
			for (int32 Index = 0; Index < Output.Num(); ++Index)
			{
				const int32 AI = Mode == 2 ? Index / 2 : Index;
				const int32 BI = Mode == 1 ? 1 : Index % 2;
				TestEqual(TEXT("Primary tag inheritance"), Output[Index].Tags.Contains(A[AI].Tags.Array()[0]), TagMode != 2);
				TestEqual(TEXT("Operand tag inheritance"), Output[Index].Tags.Contains(B[BI].Tags.Array()[0]), TagMode != 1);
				if (Mode == 1 && TagMode == 0) { TestTrue(TEXT("Sequential Both includes earlier operands"), Output[Index].Tags.Contains(TEXT("B1"))); }
			}
		}
	}
	Settings->Mode = EPCGBooleanOperationMode::EachAWithEachB;
	TestEqual(TEXT("1:N broadcast"), Run(Settings, { A[0] }, B).Num(), 2);
	TestEqual(TEXT("N:1 broadcast"), Run(Settings, A, { B[0] }).Num(), 2);
	AddExpectedError(TEXT("Pairwise DynMesh operations require"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("Mismatched pair counts rejected"), Run(Settings, A, { B[0], B[1], B[0] }).Num(), 0);
	AddExpectedError(TEXT("Selections and mixed types are not supported"), EAutomationExpectedErrorFlags::Contains, 2);
	TestEqual(TEXT("Mixed modes rejected"), Run(Settings, A, { Tagged(BoxBuilder(100), TEXT("B")) }).Num(), 0);
	auto* Selection = NewObject<UPCGDynamicMeshSelectionData>();
	UE::Geometry::FGeometrySelection EmptySelection;
	EmptySelection.InitializeTypes(UE::Geometry::EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
	Selection->Initialize(CastChecked<UPCGDynamicMeshData>(A[0].Data), MoveTemp(EmptySelection));
	TestEqual(TEXT("Selections rejected even with no operand"), Run(Settings, { Tagged(Selection, TEXT("S")) }, {}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanGroupsTest,
	"PCGUtils.DynMesh.Boolean.OperandGroupsAndSelfUnion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanGroupsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	auto* A = Box();
	auto* B = Box(FVector(35, 10, 5), 80);
	A->GetMutableDynamicMesh()->EditMesh([](UE::Geometry::FDynamicMesh3& M)
	{
		M.EnableTriangleGroups(0);
		for (int32 TID : M.TriangleIndicesItr()) { M.SetTriangleGroup(TID, 17); }
	});
	// Two overlapping solids in one operand exercise self-union, not just its no-op path.
	UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(B->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
		FTransform(FVector(55, 20, 10)), 60, 60, 60, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
	auto* BeforeB = CastChecked<UPCGDynamicMeshData>(B->DuplicateData(nullptr));
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->bAssignOperandPolygroup = Settings->bSelfUnionOperand = true;
	for (auto Op : { EGeometryScriptBooleanOperation::Union, EGeometryScriptBooleanOperation::Subtract })
	{
		Settings->BooleanOperation = Op;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		if (!TestEqual(TEXT("Boolean with operand preparation emits"), Output.Num(), 1)) { return false; }
		const auto& Result = Mesh(CastChecked<UPCGDynamicMeshData>(Output[0].Data));
		TSet<int32> Groups;
		for (int32 TID : Result.TriangleIndicesItr()) { Groups.Add(Result.GetTriangleGroup(TID)); }
		TestEqual(TEXT("One primary group and one operand group"), Groups.Num(), 2);
		TestTrue(TEXT("Original primary group survives"), Groups.Contains(17));
		Groups.Remove(17);
		if (Groups.Num() == 1) { TestTrue(TEXT("Operand group is fresh"), Groups.Array()[0] > 17); }
		TestTrue(TEXT("Operand geometry and groups remain unchanged"), SameMesh(B, BeforeB));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanDeferredTest,
	"PCGUtils.DynMesh.Boolean.DeferredParityPerSeed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanDeferredTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	auto* A = BoxBuilder(100);
	auto* B = BoxBuilder(60);
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	Settings->bAssignOperandPolygroup = Settings->bSelfUnionOperand = true;
	const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
	if (!TestEqual(TEXT("Binary process emits one Builder"), Output.Num(), 1)) { return false; }
	const auto* Deferred = Cast<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>(Output[0].Data);
	if (!TestNotNull(TEXT("Output is a binary Builder"), Deferred)) { return false; }
	const auto Runtime = Deferred->CreateOperation(nullptr);
	if (!TestTrue(TEXT("Deferred expression prepares"), Runtime.IsValid())) { return false; }
	for (int32 Seed = 0; Seed < 2; ++Seed)
	{
		FPCGUtilsDynMeshBuildContext BuildContext;
		BuildContext.SeedTransform = FTransform(FRotator(0, 15, 0), FVector(1000 * Seed, 50 * Seed, 0));
		BuildContext.SeedLocalBounds = FBox(FVector(-50), FVector(50));
		FPCGUtilsDynMeshBuildResult BuiltA, BuiltB, Actual;
		if (!A->CreateOperation(nullptr)->Build(BuildContext, BuiltA) || !B->CreateOperation(nullptr)->Build(BuildContext, BuiltB)) { return false; }
		const auto Expected = Run(Settings, { Tagged(BuiltA.MeshData, TEXT("A")) }, { Tagged(BuiltB.MeshData, TEXT("B")) });
		if (!TestEqual(TEXT("Immediate counterpart emitted"), Expected.Num(), 1) ||
			!TestTrue(TEXT("Deferred boolean evaluates"), Runtime->Build(BuildContext, Actual))) { return false; }
		TestTrue(TEXT("Deferred matches immediate for this seed"), SameMesh(Actual.MeshData, CastChecked<UPCGDynamicMeshData>(Expected[0].Data)));
		TestFalse(TEXT("Binary result has no active selection"), Actual.HasSelection());
		TestTrue(TEXT("Primary Builder frame survives"), Actual.bHasBuilderFrame && Actual.BuilderFrame.Equals(BuiltA.BuilderFrame));
	}
	// Settings may disappear/change before materialization: the existing expression must retain Subtract.
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Union;
	FPCGUtilsDynMeshBuildContext Seed;
	Seed.SeedLocalBounds = FBox(FVector(-50), FVector(50));
	FPCGUtilsDynMeshBuildResult Captured;
	if (!Runtime->Build(Seed, Captured)) { return false; }
	TestTrue(TEXT("Captured difference retains an inner cavity after settings change"), Mesh(Captured.MeshData).TriangleCount() > 12);
	auto* Reversed = NewObject<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>();
	Reversed->PrimaryBuilder = B;
	Reversed->OperandBuilder = A;
	Reversed->OperationConfigCrc = Deferred->OperationConfigCrc;
	Reversed->Operation = Deferred->Operation;
	Reversed->AddDataDependency(A);
	Reversed->AddDataDependency(B);
	TestTrue(TEXT("Ordered operands affect CRC"), Deferred->GetOrComputeCrc(true).GetValue() != Reversed->GetOrComputeCrc(true).GetValue());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanPinsTest,
	"PCGUtils.DynMesh.Boolean.UnifiedPins", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanPinsTest::RunTest(const FString&)
{
	const FPCGDataTypeIdentifier MeshType(EPCGDataType::DynamicMesh);
	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier SelectionType(UPCGDynamicMeshSelectionData::StaticClass());
	for (bool bBuilder : { false, true })
	{
		for (FName Anchor : { FName(TEXT("InA")), FName(TEXT("InB")), FName(TEXT("Out")) })
		{
			auto* Node = NewObject<UPCGNode>();
			auto* Settings = NewObject<UPCGDynMeshBooleanSettings>(Node);
			Node->SetSettingsInterface(Settings);
			TestNull(TEXT("No Selector pin"), Node->GetInputPin(TEXT("Selector")));
			TestNull(TEXT("No selection output override pin"), Node->GetInputPin(TEXT("bOutputSelectionData")));
			TestTrue(TEXT("Primary is required"), Node->GetInputPin(TEXT("InA"))->Properties.IsRequiredPin());
			TestFalse(TEXT("Operand is optional"), Node->GetInputPin(TEXT("InB"))->Properties.IsRequiredPin());
			auto* AnchorNode = NewObject<UPCGNode>();
			// A trivial node's disconnected pin is a concrete type anchor, in either direction.
			AnchorNode->SetSettingsInterface(AnchorNode->GetSettings());
			UPCGPin* FixedPin = Anchor == TEXT("Out")
				? AnchorNode->GetInputPin(PCGPinConstants::DefaultInputLabel)
				: AnchorNode->GetOutputPin(PCGPinConstants::DefaultOutputLabel);
			FixedPin->Properties.AllowedTypes = bBuilder ? BuilderType : MeshType;
			UPCGPin* ConnectedPin = Anchor == TEXT("Out") ? Node->GetOutputPin(Anchor) : Node->GetInputPin(Anchor);
			ConnectedPin->AddEdgeTo(FixedPin);
			Node->SetSettingsInterface(Settings);
			for (UPCGPin* Pin : { Node->GetInputPin(TEXT("InA")), Node->GetInputPin(TEXT("InB")), Node->GetOutputPin(TEXT("Out")) })
			{
				TestTrue(TEXT("All geometry pins share anchored type"), Pin->GetCurrentTypesID() == (bBuilder ? BuilderType : MeshType));
				TestFalse(TEXT("Geometry pins never accept selections"), Pin->Properties.AllowedTypes.Intersects(SelectionType));
				TestTrue(TEXT("Allowed types enforce homogeneous connections"), Pin->Properties.AllowedTypes == (bBuilder ? BuilderType : MeshType));
			}
			ConnectedPin->BreakAllEdges();
			Node->SetSettingsInterface(Settings);
			TestTrue(TEXT("Disconnect restores mesh choice"), Node->GetInputPin(TEXT("InA"))->Properties.AllowedTypes.Intersects(MeshType));
			TestTrue(TEXT("Disconnect restores Builder choice"), Node->GetInputPin(TEXT("InA"))->Properties.AllowedTypes.Intersects(BuilderType));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanSeparateContributionsTest,
	"PCGUtils.DynMesh.Boolean.SeparateOperandContributions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanSeparateContributionsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;

	// Pin structure: separated mode replaces the single Out with Out A / Out B and drops Builder support.
	{
		auto* Node = NewObject<UPCGNode>();
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>(Node);
		Settings->bSeparateOperandContributions = true;
		Node->SetSettingsInterface(Settings);
		TestNull(TEXT("Separated mode drops the combined Out pin"), Node->GetOutputPin(TEXT("Out")));
		TestNotNull(TEXT("Separated mode adds Out A"), Node->GetOutputPin(TEXT("Out A")));
		TestNotNull(TEXT("Separated mode adds Out B"), Node->GetOutputPin(TEXT("Out B")));
		const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
		TestFalse(TEXT("Separated mode rejects Builder inputs"),
			Node->GetInputPin(TEXT("InA"))->Properties.AllowedTypes.Intersects(BuilderType));
	}

	auto TriangleCount = [](const FPCGTaggedData& Data)
	{
		return Mesh(CastChecked<UPCGDynamicMeshData>(Data.Data)).TriangleCount();
	};
	auto ByPin = [](const TArray<FPCGTaggedData>& Output, const TCHAR* Pin)
	{
		return Output.FilterByPredicate([Pin](const FPCGTaggedData& D) { return D.Pin == FName(Pin); });
	};

	// Union / Intersection / Subtract: Out A and Out B partition the whole boolean result exactly once.
	for (auto Op : { EGeometryScriptBooleanOperation::Union, EGeometryScriptBooleanOperation::Intersection,
		EGeometryScriptBooleanOperation::Subtract })
	{
		auto* A = Box();
		auto* B = Box(FVector(40.0, 15.0, 10.0), 80.0);
		// Distinct pre-existing PolyGroups on both operands must not influence the provenance partition.
		A->GetMutableDynamicMesh()->EditMesh([](UE::Geometry::FDynamicMesh3& M)
		{
			M.EnableTriangleGroups(0);
			for (int32 TID : M.TriangleIndicesItr()) { M.SetTriangleGroup(TID, 3); }
		});
		B->GetMutableDynamicMesh()->EditMesh([](UE::Geometry::FDynamicMesh3& M)
		{
			M.EnableTriangleGroups(0);
			for (int32 TID : M.TriangleIndicesItr()) { M.SetTriangleGroup(TID, 9); }
		});

		auto* Combined = NewObject<UPCGDynMeshBooleanSettings>();
		Combined->BooleanOperation = Op;
		Combined->BooleanOperationOptions.bAllowEmptyResult = true;
		const auto CombinedOut = Run(Combined, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		if (!TestEqual(TEXT("Combined mode emits one result"), CombinedOut.Num(), 1)) { return false; }
		const int32 CombinedTris = TriangleCount(CombinedOut[0]);

		auto* Separated = NewObject<UPCGDynMeshBooleanSettings>();
		Separated->BooleanOperation = Op;
		Separated->BooleanOperationOptions.bAllowEmptyResult = true;
		Separated->bSeparateOperandContributions = true;
		const auto SeparatedOut = Run(Separated, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });

		const auto OutA = ByPin(SeparatedOut, TEXT("Out A"));
		const auto OutB = ByPin(SeparatedOut, TEXT("Out B"));
		if (!TestEqual(TEXT("Exactly one Out A"), OutA.Num(), 1)) { return false; }
		const int32 ATris = TriangleCount(OutA[0]);
		const int32 BTris = OutB.Num() == 1 ? TriangleCount(OutB[0]) : 0;

		TestEqual(FString::Printf(TEXT("Out A + Out B partitions the whole result (%s)"), *UEnum::GetValueAsString(Op)),
			ATris + BTris, CombinedTris);
		TestTrue(TEXT("Out A carries geometry"), ATris > 0);
		if (Op != EGeometryScriptBooleanOperation::Subtract)
		{
			TestTrue(TEXT("Out B carries geometry for a combining op with overlap"), BTris > 0);
		}
	}

	// Single-mesh operations: the result is entirely InA-derived, so Out B is empty.
	{
		auto* A = Box();
		auto* B = Box(FVector(35, 10, 5), 80);
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::TrimInside;
		Settings->bSeparateOperandContributions = true;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		TestEqual(TEXT("Trim emits only Out A"), ByPin(Output, TEXT("Out A")).Num(), 1);
		TestEqual(TEXT("Trim emits no Out B"), ByPin(Output, TEXT("Out B")).Num(), 0);
	}

	// Missing operand: InA passes through on Out A, nothing on Out B.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		Settings->bSeparateOperandContributions = true;
		auto* A = Box();
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, {});
		if (!TestEqual(TEXT("Missing operand emits one output"), Output.Num(), 1)) { return false; }
		TestEqual(TEXT("Missing operand output is on Out A"), Output[0].Pin, FName(TEXT("Out A")));
		TestTrue(TEXT("Missing operand passes InA through by reference"), Output[0].Data == A);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanResultSelectorsTest,
	"PCGUtils.DynMesh.Boolean.ResultSelectors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanResultSelectorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	using namespace UE::Geometry;
	const FName SelectorPin = PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
	auto ByPin = [](const TArray<FPCGTaggedData>& Output, FName Pin)
	{ return Output.FilterByPredicate([Pin](const auto& D) { return D.Pin == Pin; }); };
	auto Evaluate = [this](const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGDynamicMeshData* Data, EGeometryElementType Type)
	{
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Data, Mesh(Data), Domain);
		FGeometrySelection Selection;
		TestTrue(TEXT("Result selector evaluates in requested domain"), PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Evaluation, nullptr, Selection));
		return Selection;
	};
	// Structural opt-in, one correctly typed pin even when concrete output typing is disabled globally.
	{
		auto* Node = NewObject<UPCGNode>();
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>(Node);
		Node->SetSettingsInterface(Settings);
		TestNull(TEXT("Selectors are off by default"), Node->GetOutputPin(SelectorPin));
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Node->SetSettingsInterface(Settings);
		const UPCGPin* Pin = Node->GetOutputPin(SelectorPin);
		if (!TestNotNull(TEXT("One optional selector output"), Pin)) { return false; }
		TestTrue(TEXT("Output retains selector type"), Pin->GetCurrentTypesID() == FPCGDataTypeIdentifier(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId()));
		// Until 2026-12-07 Selection Outputs refused Builders; they now work in Builder chains (layer-backed Selectors).
		TestTrue(TEXT("Selector output accepts deferred Builders"), Settings->SupportsDeferredBuilderProcessing());
		TestTrue(TEXT("Primary accepts deferred Builders"), Node->GetInputPin(TEXT("InA"))->Properties.AllowedTypes.Intersects(FPCGDataTypeIdentifier(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId())));
	}
	auto* A = Box();
	auto* B = Box(FVector(40, 15, 10), 80);
	for (int32 Op = 0; Op <= static_cast<int32>(EGeometryScriptBooleanOperation::NewPolyGroupOutside); ++Op)
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Settings->BooleanOperation = static_cast<EGeometryScriptBooleanOperation>(Op);
		Settings->BooleanOperationOptions.bAllowEmptyResult = true;
		Settings->BooleanOperationOptions.bFillHoles = false;
		Settings->OverlappingSelectorTag = TEXT("Rim");
		Settings->EffectedSelectorTag = TEXT("Changed");
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		const auto Meshes = ByPin(Output, TEXT("Out"));
		const auto Selectors = ByPin(Output, SelectorPin);
		// A Trim that fills nothing adds nothing: Effected would repeat Overlapping, so it is not output.
		const bool bTrim = Settings->BooleanOperation == EGeometryScriptBooleanOperation::TrimInside || Settings->BooleanOperation == EGeometryScriptBooleanOperation::TrimOutside;
		TestEqual(TEXT("Effected is offered only when the operation adds geometry"), Settings->ShowEffectedSelector(), !bTrim);
		if (!TestEqual(TEXT("One result mesh"), Meshes.Num(), 1) || !TestEqual(TEXT("Relevant categories share one pin"), Selectors.Num(), bTrim ? 1 : 2)) { return false; }
		const auto* Result = CastChecked<UPCGDynamicMeshData>(Meshes[0].Data);
		UPCGDynamicMeshData* Expected = CastChecked<UPCGDynamicMeshData>(A->DuplicateData(nullptr));
		UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Expected->GetMutableDynamicMesh(), FTransform::Identity,
			B->GetMutableDynamicMesh(), FTransform::Identity, Settings->BooleanOperation, Settings->BooleanOperationOptions);
		TestTrue(TEXT("Tracking preserves Geometry Script geometry and groups"), SameMesh(Expected, Result));
		TSet<int32> RimVertices, EffectedVertices;
		for (const auto& TaggedSelector : Selectors)
		{
			const auto* Selector = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(TaggedSelector.Data);
			TestTrue(TEXT("Selector inherits final mesh tags"), TaggedSelector.Tags.Contains(TEXT("A")) && TaggedSelector.Tags.Contains(TEXT("B")));
			TestTrue(TEXT("Editable category tag is used"), TaggedSelector.Tags.Contains(Selector->bOverlapping ? TEXT("Rim") : TEXT("Changed")));
			for (auto Domain : { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face })
			{
				const auto Selection = Evaluate(Selector, Result, Domain);
				TestTrue(*FString::Printf(TEXT("Operation %d has a nonempty result region in domain %d"), Op, int32(Domain)), !Selection.IsEmpty());
			}
			(Selector->bOverlapping ? RimVertices : EffectedVertices) = Selector->VertexIDs;
			const auto* Copy = CastChecked<UPCGDynamicMeshData>(Result->DuplicateData(nullptr));
			TestEqual(TEXT("Selector also applies to geometry-identical copies"), Evaluate(Selector, Copy, EGeometryElementType::Vertex).Selection.Num(), Selector->VertexIDs.Num());
			TestTrue(TEXT("An unrelated mesh is an empty match"), Evaluate(Selector, Box(FVector(1000, 0, 0)), EGeometryElementType::Vertex).IsEmpty());
			TestTrue(TEXT("Selector CRC is available"), Selector->GetOrComputeCrc(true).IsValid());
		}
		if (!bTrim) { for (int32 VID : RimVertices) { TestTrue(TEXT("Effected contains the complete rim"), EffectedVertices.Contains(VID)); } }
		// The rim is where the two boxes meet. The edges the Boolean inserts to re-triangulate a cut face run from
		// the rim to that face's old corners, which are on one box only.
		for (int32 VID : RimVertices)
		{
			const FVector P = Mesh(Result).GetVertex(VID);
			TestTrue(*FString::Printf(TEXT("Operation %d: rim vertices lie on both operands' surfaces"), Op),
				OnBoxSurface(P, FVector::ZeroVector, 100.0) && OnBoxSurface(P, FVector(40, 15, 10), 80.0));
		}
		const bool bMerges = Op == int32(EGeometryScriptBooleanOperation::Union) || Op == int32(EGeometryScriptBooleanOperation::Intersection) || Op == int32(EGeometryScriptBooleanOperation::Subtract);
		if (bMerges)
		{
			for (int32 VID : EffectedVertices)
			{
				TestTrue(*FString::Printf(TEXT("Operation %d: effected geometry is what InB contributed"), Op),
					OnBoxSurface(Mesh(Result).GetVertex(VID), FVector(40, 15, 10), 80.0));
			}
			// Opt back in to the faces of InA that were only re-triangulated.
			Settings->bIncludeSplitFaces = true;
			bool bFoundSplitFaceCorner = false;
			for (const auto& D : ByPin(Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) }), SelectorPin))
			{
				const auto* S = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(D.Data);
				for (int32 VID : S->VertexIDs)
				{
					const bool bOnB = OnBoxSurface(Mesh(S->ReferenceMesh).GetVertex(VID), FVector(40, 15, 10), 80.0);
					if (S->bOverlapping) { TestTrue(TEXT("Include Split Faces never widens the rim"), bOnB); }
					else { bFoundSplitFaceCorner |= !bOnB; }
				}
			}
			// The intersection of these two boxes has no corner off InB's surface to find.
			if (Op != int32(EGeometryScriptBooleanOperation::Intersection))
			{
				TestTrue(*FString::Printf(TEXT("Operation %d: Include Split Faces adds InA's re-triangulated faces"), Op), bFoundSplitFaceCorner);
			}
		}
	}
	// A contained cutter creates cavity faces without an intersection rim. Effected AND NOT Overlapping
	// must still select those cavity vertices, while excluding the untouched exterior.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(Box(FVector::ZeroVector, 40), TEXT("B")) });
		const auto Selectors = ByPin(Output, SelectorPin);
		if (!TestEqual(TEXT("Cavity emits both categories"), Selectors.Num(), 2)) { return false; }
		for (const auto& D : Selectors)
		{
			const auto* S = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(D.Data);
			if (S->bOverlapping) { TestEqual(TEXT("Contained cavity has no intersection rim"), S->EdgeIDs.Num(), 0); }
			else
			{
				TestEqual(TEXT("Only the eight cutter vertices are effected"), S->VertexIDs.Num(), 8);
				for (int32 VID : S->VertexIDs)
				{ TestTrue(TEXT("Effected vertices lie inside the cavity"), Mesh(S->ReferenceMesh).GetVertex(VID).GetAbsMax() < 21.0); }
			}
		}
	}
	// Verify the intended graph: Boolean mesh + tagged rim Selector directly into Bevel Edges.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		auto* Cutter = Box(FVector(40, 15, 11), 80);
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(Cutter, TEXT("B")) });
		const auto Meshes = ByPin(Output, TEXT("Out"));
		const auto Selectors = ByPin(Output, SelectorPin);
		if (Meshes.Num() != 1 || Selectors.Num() != 2) { return false; }
		const auto* Result = CastChecked<UPCGDynamicMeshData>(Meshes[0].Data);
		const UPCGDynMeshBooleanSelectionFactoryData* Rim = nullptr;
		for (const auto& D : Selectors)
		{
			const auto* S = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(D.Data);
			if (S->bOverlapping) { Rim = S; }
		}
		if (!TestNotNull(TEXT("Overlapping selector exists for bevel"), Rim)) { return false; }
		for (int32 EID : Rim->EdgeIDs)
		{
			const auto V = Mesh(Result).GetEdgeV(EID);
			const FVector3d Mid = (Mesh(Result).GetVertex(V.A) + Mesh(Result).GetVertex(V.B)) * 0.5;
			const FVector3d ToolMid = Mid - FVector3d(40, 15, 11);
			auto OnBoxSurface = [](const FVector3d& P, double HalfSize)
			{
				return FMath::IsNearlyEqual(FMath::Abs(P.X), HalfSize, 1.e-5) ||
					FMath::IsNearlyEqual(FMath::Abs(P.Y), HalfSize, 1.e-5) ||
					FMath::IsNearlyEqual(FMath::Abs(P.Z), HalfSize, 1.e-5);
			};
			TestTrue(TEXT("Every rim edge is on both source surfaces, excluding cavity diagonals"), OnBoxSurface(Mid, 50) && OnBoxSurface(ToolMid, 40));
		}
		auto* Bevel = NewObject<UPCGBevelEdgesSettings>();
		Bevel->bRequireSelection = true;
		Bevel->bOutputSelectionData = true;
		Bevel->BevelDistance.Constant = 1.0;
		FPCGDataCollection Input;
		auto& MeshInput = Input.TaggedData.Emplace_GetRef(Meshes[0]); MeshInput.Pin = TEXT("Mesh");
		auto& SelectorInput = Input.TaggedData.Emplace_GetRef(); SelectorInput.Data = Rim; SelectorInput.Pin = TEXT("Selector");
		Input.TaggedData.Emplace_GetRef().Data = Bevel;
		const auto Element = Bevel->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration) { if (Element->Execute(Context.Get())) { break; } }
		const auto BeveledOutputs = Context->OutputData.GetInputsByPin(TEXT("Out"));
		if (!TestEqual(TEXT("Bevel consumes the Boolean selector"), BeveledOutputs.Num(), 1)) { return false; }
		const auto* Beveled = Cast<UPCGDynamicMeshSelectionData>(BeveledOutputs[0].Data);
		if (!TestNotNull(TEXT("Bevel produces its result face selection"), Beveled)) { return false; }
		TestTrue(TEXT("The intersection rim produces actual bevel faces"), !Beveled->GetSelection().IsEmpty());
		TestTrue(TEXT("Bevel adds geometry to the Boolean result"), Mesh(Beveled->GetSourceMeshData()).TriangleCount() > Mesh(Result).TriangleCount());
	}
	// No operand and a rejected empty Boolean both emit empty categories, avoiding an implicit select-all.
	for (bool bMissing : { true, false })
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Intersection;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, bMissing ? TArray<FPCGTaggedData>() : TArray<FPCGTaggedData>{ Tagged(Box(FVector(1000, 0, 0)), TEXT("B")) });
		const auto Selectors = ByPin(Output, SelectorPin);
		if (!TestEqual(TEXT("No-op emits both empty categories"), Selectors.Num(), 2)) { return false; }
		for (const auto& D : Selectors) { TestTrue(TEXT("No-op selector is empty"), Evaluate(CastChecked<UPCGUtilsDynMeshSelectionFactoryData>(D.Data), A, EGeometryElementType::Vertex).IsEmpty()); }
	}
	// Sequential cutters on opposite sides keep both rims in the one final selector per category.
	for (bool bOnlyEffected : { false, true })
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
		Settings->bOverlappingSelector = !bOnlyEffected;
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		Settings->Mode = EPCGBooleanOperationMode::EachAWithEachBSequentially;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(Box(FVector(45, 0, 0), 30), TEXT("B1")), Tagged(Box(FVector(-45, 0, 0), 30), TEXT("B2")) });
		const auto Selectors = ByPin(Output, SelectorPin);
		if (!TestEqual(TEXT("Sequential operands combine each category"), Selectors.Num(), bOnlyEffected ? 1 : 2)) { return false; }
		for (const auto& D : Selectors)
		{
			const auto* S = CastChecked<UPCGDynMeshBooleanSelectionFactoryData>(D.Data);
			bool bLeft = false, bRight = false;
			for (int32 EID : S->RimEdgeIDs)
			{
				const auto EV = Mesh(S->ReferenceMesh).GetEdgeV(EID);
				const double X = Mesh(S->ReferenceMesh).GetVertex(EV.A).X;
				bLeft |= X < -49; bRight |= X > 49;
			}
			TestTrue(TEXT("Final selector retains both cutters' rims"), bLeft && bRight);
		}
	}
	// Contribution compaction must remap selectors separately for both final meshes.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->bOutputSelectors = Settings->bSeparateOperandContributions = true; Settings->bLegacySnapshotSelectors = true;
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
		const auto Selectors = ByPin(Output, SelectorPin);
		TestEqual(TEXT("All partitions share one selector per category"), Selectors.Num(), 2);
		for (const auto& D : Selectors)
		{
			const auto* S = CastChecked<UPCGUtilsDynMeshRoutedSelectionFactoryData>(D.Data);
			TestEqual(TEXT("Both partitions are routed"), S->Routes.Num(), 2);
			for (const auto& Route : S->Routes)
			{
				TestTrue(TEXT("Partition selector is nonempty and valid after compaction"), !Evaluate(S, Route.Mesh, EGeometryElementType::Edge).IsEmpty());
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanAdjacentVerticesTest,
	"PCGUtils.DynMesh.Boolean.OptionalAdjacentVertices", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanAdjacentVerticesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanTests;
	using namespace UE::Geometry;
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	TestFalse(TEXT("Adjacent vertices are excluded by default"), Settings->bIncludeAdjacentVertices);
	Settings->bOutputSelectors = true; Settings->bLegacySnapshotSelectors = true;
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	auto* A = Box();
	auto* B = Box(FVector(40, 15, 11), 80);
	auto RunNode = [this](UPCGSettings* NodeSettings, FPCGDataCollection Input)
	{
		Input.TaggedData.Emplace_GetRef().Data = NodeSettings;
		const auto Element = NodeSettings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		AddError(TEXT("Selection preview node did not finish"));
		return FPCGDataCollection();
	};
	auto PreviewPoints = [&RunNode, this](const UPCGDynMeshBooleanSelectionFactoryData* Selector,
		EPCGUtilsDynMeshSelectionElementType Domain)
	{
		auto* Realize = NewObject<UPCGBuildDynMeshSelectionSettings>();
		Realize->ElementType = Domain;
		FPCGDataCollection Input;
		auto& MeshInput = Input.TaggedData.Emplace_GetRef(); MeshInput.Data = Selector->ReferenceMesh; MeshInput.Pin = TEXT("Mesh");
		auto& SelectorInput = Input.TaggedData.Emplace_GetRef(); SelectorInput.Data = Selector; SelectorInput.Pin = TEXT("Selectors");
		const auto Selections = RunNode(Realize, MoveTemp(Input));
		FPCGDataCollection PointsInput;
		for (const auto& Selection : Selections.TaggedData)
		{
			if (Cast<UPCGDynamicMeshSelectionData>(Selection.Data))
			{ auto& D = PointsInput.TaggedData.Emplace_GetRef(Selection); D.Pin = TEXT("Selection"); }
		}
		auto* ToPoints = NewObject<UPCGDynamicMeshSelectionToPointsSettings>();
		ToPoints->bOutputToWorldSpace = false;
		const auto Points = RunNode(ToPoints, MoveTemp(PointsInput));
		const auto Outputs = Points.GetInputsByPin(TEXT("Points"));
		if (!TestEqual(TEXT("Overlap preview emits one point dataset"), Outputs.Num(), 1)) { return -1; }
		const auto* PointData = Cast<UPCGBasePointData>(Outputs[0].Data);
		return PointData ? PointData->GetNumPoints() : -1;
	};
	for (bool bSeparate : { false, true })
	{
		Settings->bSeparateOperandContributions = bSeparate;
		TArray<const UPCGDynMeshBooleanSelectionFactoryData*> Narrow, Broad;
		TArray<const UPCGDynMeshBooleanSelectionFactoryData*> NarrowEffected, BroadEffected;
		for (bool bInclude : { false, true })
		{
			Settings->bIncludeAdjacentVertices = bInclude;
			const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(B, TEXT("B")) });
			auto Collect = [&](const UPCGDynMeshBooleanSelectionFactoryData* S)
			{
				if (!S) { return; }
				if (S->bOverlapping) { (bInclude ? Broad : Narrow).Add(S); }
				else { (bInclude ? BroadEffected : NarrowEffected).Add(S); }
			};
			for (const auto& D : Output)
			{
				Collect(Cast<UPCGDynMeshBooleanSelectionFactoryData>(D.Data));
				if (const auto* Routed = Cast<UPCGUtilsDynMeshRoutedSelectionFactoryData>(D.Data))
				{
					for (const auto& Route : Routed->Routes) { Collect(Cast<UPCGDynMeshBooleanSelectionFactoryData>(Route.Selector)); }
				}
			}
		}
		if (!TestEqual(TEXT("Every partition has an overlap selector"), Narrow.Num(), bSeparate ? 2 : 1) ||
			!TestEqual(TEXT("Option preserves selector count"), Narrow.Num(), Broad.Num()) ||
			!TestEqual(TEXT("Option preserves effected selector count"), NarrowEffected.Num(), BroadEffected.Num())) { return false; }
		for (int32 Index = 0; Index < Narrow.Num(); ++Index)
		{
			const auto* N = Narrow[Index]; const auto* W = Broad[Index];
			TestTrue(TEXT("Option preserves Boolean geometry"), SameMesh(N->ReferenceMesh, W->ReferenceMesh));
			TSet<int32> ExactVertices, AdjacentVertices;
			for (int32 EID : N->RimEdgeIDs)
			{
				const FIndex2i EV = Mesh(N->ReferenceMesh).GetEdgeV(EID);
				ExactVertices.Add(EV.A); ExactVertices.Add(EV.B);
			}
			for (int32 TID : N->TriangleIDs)
			{
				const FIndex3i TV = Mesh(N->ReferenceMesh).GetTriangle(TID);
				for (int32 C = 0; C < 3; ++C) { AdjacentVertices.Add(TV[C]); }
			}
			TestTrue(TEXT("Default selects only vertices on the actual rim"), N->VertexIDs.Difference(ExactVertices).IsEmpty() && ExactVertices.Difference(N->VertexIDs).IsEmpty());
			TestTrue(TEXT("Opt-in includes the incident triangle corners"), W->VertexIDs.Difference(AdjacentVertices).IsEmpty() && AdjacentVertices.Difference(W->VertexIDs).IsEmpty());
			TestTrue(TEXT("Fixture contains off-rim triangle corners like the reported preview"), W->VertexIDs.Num() > N->VertexIDs.Num());
			TestTrue(TEXT("Bevel edge membership never expands"), N->EdgeIDs.Difference(W->EdgeIDs).IsEmpty() && W->EdgeIDs.Difference(N->EdgeIDs).IsEmpty());
			TestTrue(TEXT("Effected vertex membership is unchanged"), NarrowEffected[Index]->VertexIDs.Difference(BroadEffected[Index]->VertexIDs).IsEmpty() && BroadEffected[Index]->VertexIDs.Difference(NarrowEffected[Index]->VertexIDs).IsEmpty());
			TestEqual(TEXT("Vertex realization keeps the narrow point preview"), PreviewPoints(N, EPCGUtilsDynMeshSelectionElementType::Vertex), N->VertexIDs.Num());
			TestEqual(TEXT("Vertex realization honors the adjacent-vertex option"), PreviewPoints(W, EPCGUtilsDynMeshSelectionElementType::Vertex), W->VertexIDs.Num());
			TestEqual(TEXT("Triangle realization reproduces the reported extra points"), PreviewPoints(N, EPCGUtilsDynMeshSelectionElementType::Triangle), W->VertexIDs.Num());
		}
	}
	return true;
}

#endif
