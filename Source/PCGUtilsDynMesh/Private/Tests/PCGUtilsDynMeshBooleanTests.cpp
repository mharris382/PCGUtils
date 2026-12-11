// Copyright Max Harris

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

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
#include "PCGUtilsCustomVersion.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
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
	// Mode only decides the pairing on nodes saved before 2026-12-09 (Pairing Mode (Legacy)); the current rules are
	// covered by PCGUtils.DynMesh.Boolean.Matching.*.
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->bLegacyPairing = true;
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
	// The duplicate cases take the current rules even on legacy nodes: one result per InA.
	TestEqual(TEXT("Legacy 1:N no longer duplicates InA"), Run(Settings, { A[0] }, B).Num(), 1);
	TestEqual(TEXT("Legacy N:1 Union: one result per InA"), Run(Settings, A, { B[0] }).Num(), 2);
	TestEqual(TEXT("Legacy mismatched counts (an error before) follow the current rules"), Run(Settings, A, { B[0], B[1], B[0] }).Num(), 2);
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

// --- Operand matching (2026-12-09): one result per InA; Union adds each InB to at most one InA. ---

namespace PCGUtilsDynMeshBooleanMatchingTests
{
	using namespace PCGUtilsDynMeshBooleanTests;

	constexpr EGeometryScriptBooleanOperation MatchingLastOp = EGeometryScriptBooleanOperation::NewPolyGroupOutside;

	/** A box carrying an int32 on the data itself (the @Data domain), as PCG's own nodes write one. */
	UPCGDynamicMeshData* MatchingBoxWithData(FName AttributeName, int32 Value, FVector Center)
	{
		UPCGDynamicMeshData* Data = Box(Center);
		FPCGMetadataDomain* Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		FPCGMetadataAttribute<int32>* Attribute = Domain->FindOrCreateAttribute<int32>(AttributeName, 0, false, false, true);
		Domain->AddEntry();
		Attribute->SetValue(PCGFirstEntryKey, Value);
		return Data;
	}

	int32 MatchingReadData(const UPCGData* Data, FName AttributeName)
	{
		const UPCGMetadata* Metadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataAttribute<int32>* Attribute = Metadata
			? Metadata->GetConstTypedAttribute<int32>(FPCGAttributeIdentifier(AttributeName, PCGMetadataDomainID::Data)) : nullptr;
		return Attribute ? Attribute->GetValueFromItemKey(PCGFirstEntryKey) : INDEX_NONE;
	}

	bool MatchingHasVertexAt(const UPCGData* Data, const FVector& P)
	{
		const auto* MeshData = Cast<UPCGDynamicMeshData>(Data);
		if (!MeshData) { return false; }
		for (const int32 VID : Mesh(MeshData).VertexIndicesItr())
		{
			if (Mesh(MeshData).GetVertex(VID).Equals(FVector3d(P), 0.01)) { return true; }
		}
		return false;
	}

	TArray<FPCGTaggedData> MatchingOnPin(const TArray<FPCGTaggedData>& Output, FName Pin)
	{
		return Output.FilterByPredicate([Pin](const FPCGTaggedData& D) { return D.Pin == Pin; });
	}

	/** How many of the outputs have a vertex at P. */
	int32 MatchingCountWithVertex(const TArray<FPCGTaggedData>& Outputs, const FVector& P)
	{
		int32 Count = 0;
		for (const FPCGTaggedData& Output : Outputs) { Count += MatchingHasVertexAt(Output.Data, P) ? 1 : 0; }
		return Count;
	}

	/** Copies A and applies each operand with the Geometry Script boolean, one after another. */
	UPCGDynamicMeshData* MatchingChained(const UPCGDynamicMeshData* A, TArray<UPCGDynamicMeshData*> Operands,
		EGeometryScriptBooleanOperation Operation, const FGeometryScriptMeshBooleanOptions& Options)
	{
		auto* Result = CastChecked<UPCGDynamicMeshData>(A->DuplicateData(nullptr));
		for (UPCGDynamicMeshData* Operand : Operands)
		{
			UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Result->GetMutableDynamicMesh(), FTransform::Identity,
				Operand->GetMutableDynamicMesh(), FTransform::Identity, Operation, Options);
		}
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanMatchingCountTest,
	"PCGUtils.DynMesh.Boolean.Matching.OneResultPerInA", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanMatchingCountTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanMatchingTests;
	struct FCase { int32 NumA; int32 NumB; };
	const FCase Cases[] = { {1, 1}, {1, 3}, {3, 1}, {3, 3}, {3, 2}, {2, 3} };
	for (int32 Op = 0; Op <= static_cast<int32>(MatchingLastOp); ++Op)
	{
		for (const FCase& Case : Cases)
		{
			auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
			Settings->BooleanOperation = static_cast<EGeometryScriptBooleanOperation>(Op);
			Settings->BooleanOperationOptions.bAllowEmptyResult = true;
			TArray<FPCGTaggedData> A, B;
			// InA[i] sits at x = 300 i; InB[j] overlaps InA[j % NumA] only, so a Union uses every InB.
			for (int32 I = 0; I < Case.NumA; ++I) { A.Add(Tagged(Box(FVector(300.0 * I, 0, 0)), *FString::Printf(TEXT("A%d"), I))); }
			for (int32 J = 0; J < Case.NumB; ++J) { B.Add(Tagged(Box(FVector(300.0 * (J % Case.NumA) + 40.0 + 3.0 * J, 15, 10), 80), *FString::Printf(TEXT("B%d"), J))); }
			const FString Label = FString::Printf(TEXT("%s %d:%d"), *UEnum::GetDisplayValueAsText(Settings->BooleanOperation).ToString(), Case.NumA, Case.NumB);
			const auto Output = Run(Settings, A, B);
			const auto Meshes = MatchingOnPin(Output, TEXT("Out"));
			TestEqual(Label + TEXT(": one result per InA"), Meshes.Num(), Case.NumA);
			for (int32 I = 0; I < Meshes.Num(); ++I)
			{
				TestTrue(Label + TEXT(": result i is InA[i], with its tag"), Meshes[I].Tags.Contains(FString::Printf(TEXT("A%d"), I)));
				TestNotNull(Label + TEXT(": results are DynMeshes"), Cast<UPCGDynamicMeshData>(Meshes[I].Data));
			}
			if (Settings->BooleanOperation == EGeometryScriptBooleanOperation::Union && Case.NumA == Case.NumB)
			{
				Settings->UnionMatching = EPCGDynMeshBooleanUnionMatching::ByIndex;
				TestEqual(Label + TEXT(" By Index: one result per InA"), MatchingOnPin(Run(Settings, A, B), TEXT("Out")).Num(), Case.NumA);
			}
		}
	}

	// Builders: every operation but Union folds too, one Builder per InA.
	for (auto Op : { EGeometryScriptBooleanOperation::Subtract, EGeometryScriptBooleanOperation::Intersection })
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = Op;
		const auto OneToMany = Run(Settings, { Tagged(BoxBuilder(100), TEXT("A")) }, { Tagged(BoxBuilder(60), TEXT("B1")), Tagged(BoxBuilder(40), TEXT("B2")) });
		if (TestEqual(TEXT("Builders 1:2: one Builder"), OneToMany.Num(), 1))
		{
			const auto* Outer = Cast<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>(OneToMany[0].Data);
			TestTrue(TEXT("Builders 1:2 fold: the second operand wraps the first application"),
				Outer && Outer->bContinuesFold && Cast<UPCGUtilsDynMeshOperandProcessBuilderFactoryData>(Outer->PrimaryBuilder.Get()) != nullptr);
		}
		TestEqual(TEXT("Builders 2:1: one Builder per InA"),
			Run(Settings, { Tagged(BoxBuilder(100), TEXT("A1")), Tagged(BoxBuilder(90), TEXT("A2")) }, { Tagged(BoxBuilder(60), TEXT("B")) }).Num(), 2);
	}
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Union;
		TestEqual(TEXT("Builders, Union into one InA: every InB, one Builder"),
			Run(Settings, { Tagged(BoxBuilder(100), TEXT("A")) }, { Tagged(BoxBuilder(60), TEXT("B1")), Tagged(BoxBuilder(40), TEXT("B2")) }).Num(), 1);
		AddExpectedError(TEXT("Union Matching First Overlapping compares mesh bounds, which Builders do not have before they are realised, and InA holds 2 Builders."),
			EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestEqual(TEXT("Builders, Union First Overlapping into two InA: an error, no output"),
			Run(Settings, { Tagged(BoxBuilder(100), TEXT("A1")), Tagged(BoxBuilder(90), TEXT("A2")) }, { Tagged(BoxBuilder(60), TEXT("B")) }).Num(), 0);
		Settings->UnionMatching = EPCGDynMeshBooleanUnionMatching::ByIndex;
		TestEqual(TEXT("Builders, Union By Index 2:2: one Builder per InA"),
			Run(Settings, { Tagged(BoxBuilder(100), TEXT("A1")), Tagged(BoxBuilder(90), TEXT("A2")) }, { Tagged(BoxBuilder(60), TEXT("B1")), Tagged(BoxBuilder(50), TEXT("B2")) }).Num(), 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanMatchingFoldTest,
	"PCGUtils.DynMesh.Boolean.Matching.EveryOperandFoldsInOrder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanMatchingFoldTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanMatchingTests;
	auto* A = Box();
	TArray<UPCGDynamicMeshData*> Cutters = { Box(FVector(45, 0, 0), 30), Box(FVector(-45, 0, 0), 30), Box(FVector(0, 0, 45), 30) };
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->BooleanOperationOptions.bAllowEmptyResult = true;
	TArray<FPCGTaggedData> B;
	for (int32 J = 0; J < Cutters.Num(); ++J) { B.Add(Tagged(Cutters[J], *FString::Printf(TEXT("B%d"), J))); }

	for (auto Op : { EGeometryScriptBooleanOperation::Subtract, EGeometryScriptBooleanOperation::TrimInside, EGeometryScriptBooleanOperation::NewPolyGroupInside })
	{
		Settings->BooleanOperation = Op;
		const auto Output = Run(Settings, { Tagged(A, TEXT("A")) }, B);
		if (!TestEqual(TEXT("1 InA, 3 InB: one result"), Output.Num(), 1)) { return false; }
		const auto* Expected = MatchingChained(A, Cutters, Op, Settings->BooleanOperationOptions);
		TestTrue(*FString::Printf(TEXT("%s with 3 InB equals the three applied one after another"), *UEnum::GetDisplayValueAsText(Op).ToString()),
			SameMesh(Expected, CastChecked<UPCGDynamicMeshData>(Output[0].Data)));
		TestTrue(TEXT("The result carries InA's and every InB's tags (Tag Inheritance Both)"),
			Output[0].Tags.Contains(TEXT("A")) && Output[0].Tags.Contains(TEXT("B0")) && Output[0].Tags.Contains(TEXT("B1")) && Output[0].Tags.Contains(TEXT("B2")));
	}

	// Intersection is A and B1 and B2: what is inside A and every InB. Two overlapping boxes keep their common part.
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Intersection;
	TArray<UPCGDynamicMeshData*> Overlapping = { Box(FVector(30, 5, 5), 100), Box(FVector(-30, -5, -5), 100) };
	const auto Intersected = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(Overlapping[0], TEXT("B0")), Tagged(Overlapping[1], TEXT("B1")) });
	if (!TestEqual(TEXT("Intersection 1:2: one result"), Intersected.Num(), 1)) { return false; }
	const auto* Result = CastChecked<UPCGDynamicMeshData>(Intersected[0].Data);
	TestTrue(TEXT("Intersection 1:2 equals A and B1, then and B2"), SameMesh(MatchingChained(A, Overlapping, Settings->BooleanOperation, Settings->BooleanOperationOptions), Result));
	const UE::Geometry::FAxisAlignedBox3d Bounds = Mesh(Result).GetBounds();
	TestTrue(TEXT("Intersection keeps only what is inside every InB (x from -20 to 20)"),
		FMath::IsNearlyEqual(Bounds.Min.X, -20.0, 0.01) && FMath::IsNearlyEqual(Bounds.Max.X, 20.0, 0.01));

	// N:1 keeps "each InA with that InB" for non-additive operations.
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	auto* A2 = Box(FVector(0, 0, 0), 110);
	const auto Many = Run(Settings, { Tagged(A, TEXT("A1")), Tagged(A2, TEXT("A2")) }, { Tagged(Cutters[0], TEXT("B")) });
	if (TestEqual(TEXT("Subtract 2:1: two results"), Many.Num(), 2))
	{
		TestTrue(TEXT("Subtract 2:1: InA[0] minus B"), SameMesh(MatchingChained(A, { Cutters[0] }, Settings->BooleanOperation, Settings->BooleanOperationOptions), CastChecked<UPCGDynamicMeshData>(Many[0].Data)));
		TestTrue(TEXT("Subtract 2:1: InA[1] minus B"), SameMesh(MatchingChained(A2, { Cutters[0] }, Settings->BooleanOperation, Settings->BooleanOperationOptions), CastChecked<UPCGDynamicMeshData>(Many[1].Data)));
	}

	// An InB whose bounds miss InA is skipped for Subtract, Trim Inside and New PolyGroup Inside: the result equals
	// InA with the overlapping InB alone applied, not re-triangulated by the far one.
	auto* Far = Box(FVector(500, 0, 0), 30);
	for (auto Op : { EGeometryScriptBooleanOperation::Subtract, EGeometryScriptBooleanOperation::TrimInside, EGeometryScriptBooleanOperation::NewPolyGroupInside })
	{
		Settings->BooleanOperation = Op;
		const auto Skipped = Run(Settings, { Tagged(A, TEXT("A")) }, { Tagged(Cutters[0], TEXT("B0")), Tagged(Far, TEXT("Far")) });
		if (TestEqual(TEXT("Disjoint InB: one result"), Skipped.Num(), 1))
		{
			TestTrue(*FString::Printf(TEXT("%s: a disjoint InB leaves InA as the overlapping InB alone made it"), *UEnum::GetDisplayValueAsText(Op).ToString()),
				SameMesh(MatchingChained(A, { Cutters[0] }, Op, Settings->BooleanOperationOptions), CastChecked<UPCGDynamicMeshData>(Skipped[0].Data)));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanMatchingUnionTest,
	"PCGUtils.DynMesh.Boolean.Matching.UnionAddsEachOperandOnce", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanMatchingUnionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanMatchingTests;
	auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
	Settings->BooleanOperation = EGeometryScriptBooleanOperation::Union;
	TestTrue(TEXT("Union Matching defaults to First Overlapping"), Settings->UnionMatching == EPCGDynMeshBooleanUnionMatching::FirstOverlapping);
	TestFalse(TEXT("Union Into Every Overlapping InA is off by default"), Settings->bUnionIntoEveryOverlappingInput);
	TestTrue(TEXT("Union Matching is shown for Union"), Settings->ShowUnionMatching());
	TestFalse(TEXT("Mode is hidden on a new node"), Settings->ShowPairingMode());

	// InA[0] spans x -50..50, InA[1] x 250..350. B0 (x -80..0) overlaps InA[0], B1 (x 300..380) overlaps InA[1], B2
	// (x 40..260) overlaps both.
	const TArray<FPCGTaggedData> A = { Tagged(Box(FVector(0, 0, 0)), TEXT("A0")), Tagged(Box(FVector(300, 0, 0)), TEXT("A1")) };
	const TArray<FPCGTaggedData> B = { Tagged(Box(FVector(-40, 15, 5), 80), TEXT("B0")), Tagged(Box(FVector(340, 15, 5), 80), TEXT("B1")),
		Tagged(Box(FVector(150, 0, 0), 220), TEXT("B2")) };
	// A corner of each InB outside every InA and every other InB, so a union keeps it: it marks where that InB went.
	const FVector Marker[] = { FVector(-80, 55, 45), FVector(380, 55, 45), FVector(260, 110, 110) };

	const auto First = MatchingOnPin(Run(Settings, A, B), TEXT("Out"));
	if (!TestEqual(TEXT("First Overlapping: one result per InA"), First.Num(), 2)) { return false; }
	for (int32 J = 0; J < 3; ++J)
	{
		TestEqual(*FString::Printf(TEXT("First Overlapping: B%d's geometry is in exactly one result"), J), MatchingCountWithVertex(First, Marker[J]), 1);
	}
	TestTrue(TEXT("B0 went to InA[0]"), MatchingHasVertexAt(First[0].Data, Marker[0]));
	TestTrue(TEXT("B1 went to InA[1]"), MatchingHasVertexAt(First[1].Data, Marker[1]));
	TestTrue(TEXT("B2 overlaps both and went to the first, InA[0]"), MatchingHasVertexAt(First[0].Data, Marker[2]));
	TestTrue(TEXT("Tags: InA[1] took B1 only"), First[1].Tags.Contains(TEXT("B1")) && !First[1].Tags.Contains(TEXT("B2")) && !First[1].Tags.Contains(TEXT("B0")));
	const UE::Geometry::FAxisAlignedBox3d SecondBounds = Mesh(CastChecked<UPCGDynamicMeshData>(First[1].Data)).GetBounds();
	TestTrue(TEXT("InA[1]'s result is InA[1] and B1 only (x 250..380)"),
		FMath::IsNearlyEqual(SecondBounds.Min.X, 250.0, 0.01) && FMath::IsNearlyEqual(SecondBounds.Max.X, 380.0, 0.01));

	// Union Into Every Overlapping InA: B2 goes into both; B0 and B1 still into one each.
	Settings->bUnionIntoEveryOverlappingInput = true;
	const auto Every = MatchingOnPin(Run(Settings, A, B), TEXT("Out"));
	if (TestEqual(TEXT("Every Overlapping: one result per InA"), Every.Num(), 2))
	{
		TestEqual(TEXT("Every Overlapping: B2 is in both results"), MatchingCountWithVertex(Every, Marker[2]), 2);
		TestEqual(TEXT("Every Overlapping: B0 is in one"), MatchingCountWithVertex(Every, Marker[0]), 1);
	}

	// Where every InB overlaps every InA, Every Overlapping reproduces the old add-to-every-InA fold (legacy Sequentially).
	{
		const TArray<FPCGTaggedData> CloseA = { Tagged(Box(FVector(0, 0, 0)), TEXT("A0")), Tagged(Box(FVector(60, 0, 0)), TEXT("A1")) };
		const TArray<FPCGTaggedData> CloseB = { Tagged(Box(FVector(30, 0, 40), 60), TEXT("B0")), Tagged(Box(FVector(30, 0, -40), 60), TEXT("B1")) };
		const auto Current = MatchingOnPin(Run(Settings, CloseA, CloseB), TEXT("Out"));
		auto* Legacy = NewObject<UPCGDynMeshBooleanSettings>();
		Legacy->BooleanOperation = EGeometryScriptBooleanOperation::Union;
		Legacy->bLegacyPairing = true;
		Legacy->Mode = EPCGBooleanOperationMode::EachAWithEachBSequentially;
		const auto Old = MatchingOnPin(Run(Legacy, CloseA, CloseB), TEXT("Out"));
		if (TestEqual(TEXT("Additive-to-all: same result count"), Current.Num(), Old.Num()) && Current.Num() == 2)
		{
			for (int32 I = 0; I < 2; ++I)
			{
				TestTrue(*FString::Printf(TEXT("Additive-to-all: result %d matches the legacy Sequentially fold"), I),
					SameMesh(CastChecked<UPCGDynamicMeshData>(Old[I].Data), CastChecked<UPCGDynamicMeshData>(Current[I].Data)));
			}
		}
	}
	Settings->bUnionIntoEveryOverlappingInput = false;

	// An InB that overlaps no InA: one warning with the count and indices; the InA it would not reach passes through.
	{
		const TArray<FPCGTaggedData> FarB = { Tagged(Box(FVector(-40, 15, 5), 80), TEXT("B0")), Tagged(Box(FVector(2000, 0, 0)), TEXT("B1")),
			Tagged(Box(FVector(-2000, 0, 0)), TEXT("B2")) };
		AddExpectedMessage(TEXT("Union Matching First Overlapping: 2 of 3 InB meshes overlap no InA mesh's bounds and were not unioned into any result (InB indices: 1, 2)."),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, /*bIsRegex=*/false);
		const auto Output = MatchingOnPin(Run(Settings, A, FarB), TEXT("Out"));
		if (TestEqual(TEXT("Unused InB: still one result per InA"), Output.Num(), 2))
		{
			TestEqual(TEXT("Unused InB: B1's geometry is in no result"), MatchingCountWithVertex(Output, FVector(2050, 50, 50)), 0);
			TestTrue(TEXT("An InA no InB applies to passes through by reference"), Output[1].Data == A[1].Data);
		}
	}

	// One InA: every InB is unioned into it, a disjoint one included (a valid append), with no warning.
	{
		const auto Single = MatchingOnPin(Run(Settings, { A[0] }, { B[0], Tagged(Box(FVector(2000, 0, 0)), TEXT("Far")) }), TEXT("Out"));
		if (TestEqual(TEXT("One InA: one result"), Single.Num(), 1))
		{
			TestTrue(TEXT("One InA: the overlapping InB is unioned"), MatchingHasVertexAt(Single[0].Data, Marker[0]));
			TestTrue(TEXT("One InA: the disjoint InB is appended"), MatchingHasVertexAt(Single[0].Data, FVector(2050, 50, 50)));
		}
	}

	// By Index: InA[i] with InB[i]; counts must match (one InA takes every InB, as above).
	Settings->UnionMatching = EPCGDynMeshBooleanUnionMatching::ByIndex;
	{
		// Swapped so By Index pairs each InA with the InB that does NOT overlap it: B1 (x 300..380) into InA[0].
		const auto Output = MatchingOnPin(Run(Settings, A, { B[1], B[0] }), TEXT("Out"));
		if (TestEqual(TEXT("By Index 2:2: two results"), Output.Num(), 2))
		{
			TestTrue(TEXT("By Index: InA[0] took InB[0] (B1)"), MatchingHasVertexAt(Output[0].Data, Marker[1]) && !MatchingHasVertexAt(Output[0].Data, Marker[0]));
			TestTrue(TEXT("By Index: InA[1] took InB[1] (B0)"), MatchingHasVertexAt(Output[1].Data, Marker[0]) && !MatchingHasVertexAt(Output[1].Data, Marker[1]));
		}
		TestEqual(TEXT("By Index with one InA: every InB, one result"), MatchingOnPin(Run(Settings, { A[0] }, B), TEXT("Out")).Num(), 1);
		AddExpectedError(TEXT("Union Matching By Index pairs InA[i] with InB[i], so InA and InB must hold the same number of meshes: InA has 2, InB has 3."),
			EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestEqual(TEXT("By Index 2:3: an error, no output"), Run(Settings, A, B).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanMatchingDataTest,
	"PCGUtils.DynMesh.Boolean.Matching.ResultsKeepInADataAndSelectors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanMatchingDataTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanMatchingTests;
	const FName Attribute = TEXT("HoleIndex");
	const TArray<FPCGTaggedData> A = { Tagged(MatchingBoxWithData(Attribute, 7, FVector(0, 0, 0)), TEXT("A0")),
		Tagged(MatchingBoxWithData(Attribute, 8, FVector(300, 0, 0)), TEXT("A1")) };
	const TArray<FPCGTaggedData> B = { Tagged(Box(FVector(40, 15, 5), 80), TEXT("B0")), Tagged(Box(FVector(-40, 15, 5), 80), TEXT("B1")) };
	for (auto Op : { EGeometryScriptBooleanOperation::Subtract, EGeometryScriptBooleanOperation::Union })
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = Op;
		Settings->TagInheritanceMode = EPCGBooleanOperationTagInheritanceMode::A;
		// For Union both InB overlap InA[0] only, so InA[1] gets none and passes through.
		const auto Output = MatchingOnPin(Run(Settings, A, B), TEXT("Out"));
		const FString Name = UEnum::GetDisplayValueAsText(Op).ToString();
		if (!TestEqual(Name + TEXT(": one result per InA"), Output.Num(), 2)) { return false; }
		TestEqual(Name + TEXT(": result 0 keeps InA[0]'s @Data attribute"), MatchingReadData(Output[0].Data, Attribute), 7);
		TestEqual(Name + TEXT(": result 1 keeps InA[1]'s @Data attribute"), MatchingReadData(Output[1].Data, Attribute), 8);
		TestTrue(Name + TEXT(": results keep InA's tags only (Tag Inheritance A)"),
			Output[0].Tags.Num() == 1 && Output[0].Tags.Contains(TEXT("A0")) && Output[1].Tags.Num() == 1 && Output[1].Tags.Contains(TEXT("A1")));
	}

	// Named Selection Outputs: one Selector datum per enabled output, whatever the number of results.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
		Settings->OverlappingOutput.bEnabled = true;
		const auto Output = Run(Settings, A, B);
		TestEqual(TEXT("Named outputs: two results"), MatchingOnPin(Output, TEXT("Out")).Num(), 2);
		TestEqual(TEXT("Named outputs: one Overlapping Selector"), MatchingOnPin(Output, TEXT("Overlapping")).Num(), 1);
	}

	// Legacy snapshot Selectors: an InA the Union matching gave no InB still gets (empty) Selectors, routed with the others.
	{
		auto* Settings = NewObject<UPCGDynMeshBooleanSettings>();
		Settings->BooleanOperation = EGeometryScriptBooleanOperation::Union;
		Settings->bOutputSelectors = true;
		Settings->bLegacySnapshotSelectors = true;
		const auto Output = Run(Settings, A, { B[0] });
		const auto Selectors = MatchingOnPin(Output, PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
		TestEqual(TEXT("Snapshot: two results"), MatchingOnPin(Output, TEXT("Out")).Num(), 2);
		if (TestEqual(TEXT("Snapshot: one Selector per category"), Selectors.Num(), 2))
		{
			for (const FPCGTaggedData& Selector : Selectors)
			{
				const auto* Routed = Cast<UPCGUtilsDynMeshRoutedSelectionFactoryData>(Selector.Data);
				TestTrue(TEXT("Snapshot: each category routes to both results"), Routed && Routed->Routes.Num() == 2);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshBooleanMatchingLegacyTest,
	"PCGUtils.DynMesh.Boolean.Matching.SavedNodesKeepTheirPairing", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshBooleanMatchingLegacyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBooleanMatchingTests;
	auto LoadAs = [](const UPCGDynMeshBooleanSettings* Source, int32 SavedVersion)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive WriteProxy(Writer, false);
		const_cast<UPCGDynMeshBooleanSettings*>(Source)->Serialize(WriteProxy);
		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Reader.SetCustomVersion(FPCGUtilsCustomVersion::GUID, SavedVersion, TEXT("PCGUtilsCustomVersion"));
		FObjectAndNameAsStringProxyArchive ReadProxy(Reader, false);
		UPCGDynMeshBooleanSettings* Loaded = NewObject<UPCGDynMeshBooleanSettings>(GetTransientPackage());
		Loaded->Serialize(ReadProxy);
		return Loaded;
	};
	UPCGDynMeshBooleanSettings* Fresh = NewObject<UPCGDynMeshBooleanSettings>();
	TestFalse(TEXT("A new node uses the current rules"), Fresh->bLegacyPairing);
	const UPCGDynMeshBooleanSettings* Old = LoadAs(Fresh, FPCGUtilsCustomVersion::BooleanOperandMatching - 1);
	TestTrue(TEXT("A node saved before the change loads with Pairing Mode (Legacy)"), Old->bLegacyPairing);
	TestTrue(TEXT("... and shows Mode"), Old->ShowPairingMode());
	TestFalse(TEXT("... and hides Union Matching"), Old->ShowUnionMatching());
	TestFalse(TEXT("A node saved after the change does not"), LoadAs(Fresh, FPCGUtilsCustomVersion::LatestVersion)->bLegacyPairing);
	UPCGDynMeshBooleanSettings* Unticked = NewObject<UPCGDynMeshBooleanSettings>();
	Unticked->bLegacyPairing = false;
	TestFalse(TEXT("Unticking the legacy pairing sticks"), LoadAs(Unticked, FPCGUtilsCustomVersion::LatestVersion)->bLegacyPairing);

	// Legacy Each A With Each B on 2:2 keeps pairing by index; the current rules apply every InB to every InA.
	auto* A0 = Box(FVector(0, 0, 0));
	auto* A1 = Box(FVector(10, 0, 0));
	auto* B0 = Box(FVector(48, 0, 0), 30);
	auto* B1 = Box(FVector(-38, 0, 0), 30);
	const TArray<FPCGTaggedData> A = { Tagged(A0, TEXT("A0")), Tagged(A1, TEXT("A1")) };
	const TArray<FPCGTaggedData> B = { Tagged(B0, TEXT("B0")), Tagged(B1, TEXT("B1")) };
	auto* Legacy = NewObject<UPCGDynMeshBooleanSettings>();
	Legacy->bLegacyPairing = true;
	Legacy->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	const FGeometryScriptMeshBooleanOptions Options = Legacy->BooleanOperationOptions;
	const auto ByIndex = Run(Legacy, A, B);
	if (TestEqual(TEXT("Legacy 2:2: two results"), ByIndex.Num(), 2))
	{
		TestTrue(TEXT("Legacy 2:2: InA[0] - InB[0]"), SameMesh(MatchingChained(A0, { B0 }, Legacy->BooleanOperation, Options), CastChecked<UPCGDynamicMeshData>(ByIndex[0].Data)));
		TestTrue(TEXT("Legacy 2:2: InA[1] - InB[1]"), SameMesh(MatchingChained(A1, { B1 }, Legacy->BooleanOperation, Options), CastChecked<UPCGDynamicMeshData>(ByIndex[1].Data)));
	}
	auto* Current = NewObject<UPCGDynMeshBooleanSettings>();
	Current->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	const auto Folded = Run(Current, A, B);
	if (TestEqual(TEXT("Current 2:2: two results"), Folded.Num(), 2))
	{
		TestTrue(TEXT("Current 2:2: InA[0] - InB[0] - InB[1]"), SameMesh(MatchingChained(A0, { B0, B1 }, Current->BooleanOperation, Options), CastChecked<UPCGDynamicMeshData>(Folded[0].Data)));
	}
	TestEqual(TEXT("Legacy 1:2 (the duplicate bug): one result"), Run(Legacy, { A[0] }, B).Num(), 1);
	Legacy->Mode = EPCGBooleanOperationMode::EachAWithEveryB;
	TestEqual(TEXT("Legacy Each A With Every B keeps one result per pair"), Run(Legacy, A, B).Num(), 4);
	return true;
}

#endif
