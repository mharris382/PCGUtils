// Copyright Max Harris

// Select | Bind and bound compositors (designer's request, 2026-12-07, "PCGUtils Selector and Builder Overhaul").
// A bound Selector must select exactly what its rule selects, for every consumer element type and on any mesh; AND / OR
// / NOT and the Selector decorators stay rules with rule inputs and become bound with a bound input.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Algo/AllOf.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshBindSelection.h"
#include "Elements/Selections/PCGDynMeshBoundsSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshExpandContractSelection.h"
#include "Elements/Selections/PCGDynMeshExpandToConnectedSelection.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshSelectionBoundaryFactory.h"
#include "Elements/Selections/PCGDynMeshSelectionFactoryGroup.h"
#include "Elements/Selections/PCGSelectionBoundaryEdges.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "HAL/PlatformTime.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBindSelectionTests
{
	using UE::Geometry::EGeometryElementType;
	using UE::Geometry::FDynamicMesh3;
	using UE::Geometry::FGeometrySelection;

	constexpr EAutomationTestFlags BindSelectionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const EGeometryElementType BindDomains[] = { EGeometryElementType::Vertex, EGeometryElementType::Edge, EGeometryElementType::Face };

	const TCHAR* BindDomainName(EGeometryElementType Type)
	{
		return Type == EGeometryElementType::Vertex ? TEXT("vertices") : Type == EGeometryElementType::Edge ? TEXT("edges") : TEXT("triangles");
	}

	const FDynamicMesh3& BindMeshOf(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	UPCGDynamicMeshData* MakeBindBox(int32 Steps = 2, const FVector& Offset = FVector::ZeroVector)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform(Offset), 100, 100, 100, Steps, Steps, Steps, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGDynamicMeshData* MakeBindCylinder()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendCylinder(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 50, 100, 8, 2, true, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	UPCGDynMeshNormalSelectionFactoryData* BindByNormal(const FVector& Direction, double Dot,
		EPCGUtilsDynMeshSelectorDomain Domain = EPCGUtilsDynMeshSelectorDomain::Auto, bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater;
		Factory->Comparison.bUnsignedComparison = false;
		Factory->Comparison.DotConstant = Dot;
		Factory->SelectionDomain = Domain;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	UPCGDynMeshBoundsSelectionFactoryData* BindInBox(const FBox& Box, bool bInvert = false)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(1, /*bInitializeValues=*/false);
		Points->AllocateProperties(EPCGPointNativeProperties::All);
		{
			FPCGPointValueRanges Ranges(Points, false);
			FPCGPoint Point{};
			Point.Transform = FTransform::Identity;
			Point.SetLocalBounds(Box);
			Ranges.SetFromPoint(0, Point);
		}
		UPCGDynMeshBoundsSelectionFactoryData* Factory = NewObject<UPCGDynMeshBoundsSelectionFactoryData>();
		Factory->PointData.Add(Points);
		Factory->bConvertPointsToLocalSpace = false;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	TArray<FPCGTaggedData> RunBindNode(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Pins)
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Pin : Pins)
		{
			FPCGTaggedData& Data = Input.TaggedData.Emplace_GetRef();
			Data.Pin = Pin.Key;
			Data.Data = Pin.Value;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16; ++Attempt)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	const UPCGUtilsDynMeshSelectionFactoryData* FirstSelector(const TArray<FPCGTaggedData>& Outputs)
	{
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (const UPCGUtilsDynMeshSelectionFactoryData* Selector = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Output.Data)) { return Selector; }
		}
		return nullptr;
	}

	const UPCGUtilsDynMeshSelectionFactoryData* RunBind(const UPCGData* Mesh, const UPCGUtilsDynMeshSelectionFactoryData* Selector)
	{
		return FirstSelector(RunBindNode(NewObject<UPCGDynMeshBindSelectionSettings>(),
			{ { PCGDynMeshBindSelectionConstants::MeshPin, Mesh }, { PCGDynMeshBindSelectionConstants::SelectorInputPin, Selector } }));
	}

	/** What a consumer of this element type selects: element IDs, edges once. */
	bool BindEvaluate(const UPCGUtilsDynMeshSelectionFactoryData* Selector, const UPCGDynamicMeshData* Mesh, EGeometryElementType Type, TSet<int32>& Out)
	{
		FPCGContext Context;
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = Type;
		FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Mesh, BindMeshOf(Mesh), Domain);
		FGeometrySelection Selection;
		if (!PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Selector, Evaluation, &Context, Selection)) { return false; }
		Out.Reset();
		if (Selection.IsEmpty()) { return true; }
		FGeometryScriptMeshSelection Script;
		Script.SetSelection(Selection);
		TArray<int32> IDs;
		Script.ConvertToMeshIndexArray(BindMeshOf(Mesh), IDs, PCGUtilsDynMeshSelectionDomains::ToScriptIndexType(Type));
		Out.Append(IDs);
		return true;
	}

	/** True when Bound selects exactly what Rule selects on Mesh in all three element types; records the difference. */
	bool SameSelection(FAutomationTestBase& Test, const FString& What, const UPCGUtilsDynMeshSelectionFactoryData* Bound,
		const UPCGUtilsDynMeshSelectionFactoryData* Rule, const UPCGDynamicMeshData* Mesh)
	{
		bool bAllSame = true;
		for (const EGeometryElementType Type : BindDomains)
		{
			TSet<int32> FromBound, FromRule;
			const bool bBoundOk = BindEvaluate(Bound, Mesh, Type, FromBound);
			const bool bRuleOk = BindEvaluate(Rule, Mesh, Type, FromRule);
			const bool bSame = bBoundOk == bRuleOk && FromBound.Num() == FromRule.Num() && FromBound.Includes(FromRule);
			Test.TestTrue(FString::Printf(TEXT("%s: %s consumer gets the same %d elements (bound %d)"), *What, BindDomainName(Type), FromRule.Num(), FromBound.Num()), bSame);
			bAllSame &= bSame;
		}
		return bAllSame;
	}

	bool IsBoundType(const UPCGData* Data)
	{
		return Data && Data->GetDataTypeId() == FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId();
	}

	bool IsRuleType(const UPCGData* Data)
	{
		return Data && Data->GetDataTypeId() == FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId() && !Data->IsA<UPCGDynMeshBoundSelectionFactoryData>();
	}

	/** One combining node, set up to emit a Selector: AND / OR / NOT, or a decorator in Selector mode. */
	struct FBindCompositor
	{
		FString Name;
		TFunction<UPCGSettings*()> Make;
		FName Pin;
		bool bSingleInput = false;
	};

	TArray<FBindCompositor> BindCompositors()
	{
		auto Group = [](EPCGUtilsDynMeshSelectionFactoryGroupMode Mode)
		{
			return [Mode]()
			{
				UPCGDynMeshSelectionFactoryGroupProviderSettings* Settings = NewObject<UPCGDynMeshSelectionFactoryGroupProviderSettings>();
				Settings->Mode = Mode;
				return static_cast<UPCGSettings*>(Settings);
			};
		};
		return {
			{ TEXT("AND"), Group(EPCGUtilsDynMeshSelectionFactoryGroupMode::And), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, false },
			{ TEXT("OR"), Group(EPCGUtilsDynMeshSelectionFactoryGroupMode::Or), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, false },
			{ TEXT("NOT"), Group(EPCGUtilsDynMeshSelectionFactoryGroupMode::Not), PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, true },
			{ TEXT("Expand"), []()
				{
					UPCGDynMeshExpandContractSelectionSettings* Settings = NewObject<UPCGDynMeshExpandContractSelectionSettings>();
					Settings->OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
					return static_cast<UPCGSettings*>(Settings);
				}, PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin, true },
			{ TEXT("Contract"), []()
				{
					UPCGDynMeshExpandContractSelectionSettings* Settings = NewObject<UPCGDynMeshExpandContractSelectionSettings>();
					Settings->OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
					Settings->bContract = true;
					return static_cast<UPCGSettings*>(Settings);
				}, PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin, true },
			{ TEXT("Select Connected"), []()
				{
					UPCGDynMeshExpandToConnectedSelectionSettings* Settings = NewObject<UPCGDynMeshExpandToConnectedSelectionSettings>();
					Settings->OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
					return static_cast<UPCGSettings*>(Settings);
				}, PCGDynMeshExpandToConnectedSelectionConstants::SeedFactoryInputPin, true },
			{ TEXT("Select Boundary"), []()
				{
					UPCGSelectionBoundaryEdgesSettings* Settings = NewObject<UPCGSelectionBoundaryEdgesSettings>();
					Settings->OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
					return static_cast<UPCGSettings*>(Settings);
				}, PCGDynMeshSelectionBoundaryFactoryConstants::RegionFactoryInputPin, true },
		};
	}

	const UPCGUtilsDynMeshSelectionFactoryData* RunCompositor(const FBindCompositor& Compositor, TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Inputs)
	{
		TArray<TPair<FName, const UPCGData*>> Pins;
		for (const UPCGUtilsDynMeshSelectionFactoryData* Input : Inputs) { Pins.Emplace(Compositor.Pin, Input); }
		return FirstSelector(RunBindNode(Compositor.Make(), Pins));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionSameAsRuleTest,
	"PCGUtils.DynMesh.BindSelection.SameAsRule", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionSameAsRuleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* Box = MakeBindBox();
	UPCGDynamicMeshData* Cylinder = MakeBindCylinder();

	struct FRuleCase { const TCHAR* Name; const UPCGUtilsDynMeshSelectionFactoryData* Rule; };
	const FRuleCase Rules[] = {
		{ TEXT("By Normal up"), BindByNormal(FVector::UpVector, 0.9) },
		{ TEXT("By Normal up, Selection Domain Edges"), BindByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshSelectorDomain::Edges) },
		{ TEXT("By Normal up, inverted"), BindByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshSelectorDomain::Auto, true) },
		{ TEXT("By Face Angle (edges only)"), NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>() },
	};
	for (const FRuleCase& Case : Rules)
	{
		const UPCGUtilsDynMeshSelectionFactoryData* Bound = RunBind(Box, Case.Rule);
		if (!TestNotNull(FString::Printf(TEXT("%s: Bind emits a Selector"), Case.Name), Bound)) { continue; }
		TestTrue(FString::Printf(TEXT("%s: the output is the bound type"), Case.Name), IsBoundType(Bound));
		TestTrue(FString::Printf(TEXT("%s: bound to the box"), Case.Name), PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Bound) == TArray<const UPCGData*>{ Box });
		SameSelection(*this, FString::Printf(TEXT("%s on the bound box"), Case.Name), Bound, Case.Rule, Box);
		// Used on another mesh it is still the rule (binding is for seeing, never a filter).
		SameSelection(*this, FString::Printf(TEXT("%s on a cylinder it is not bound to"), Case.Name), Bound, Case.Rule, Cylinder);
	}

	// A selection binds to its mesh; a Builder binds as itself; a bound Selector is re-bound, never nested.
	const UPCGUtilsDynMeshSelectionFactoryData* Rule = Rules[0].Rule;
	UPCGDynamicMeshSelectionData* Selection = NewObject<UPCGDynamicMeshSelectionData>();
	FGeometrySelection Empty;
	Empty.InitializeTypes(EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
	Selection->Initialize(Box, MoveTemp(Empty));
	TestTrue(TEXT("A DynMesh Selection binds to its mesh"),
		PCGUtilsDynMeshBoundSelectors::GetBoundTargets(RunBind(Selection, Rule)) == TArray<const UPCGData*>{ Box });
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	TestTrue(TEXT("A Builder binds as itself"),
		PCGUtilsDynMeshBoundSelectors::GetBoundTargets(RunBind(Builder, Rule)) == TArray<const UPCGData*>{ Builder });
	const UPCGDynMeshBoundSelectionFactoryData* Rebound = Cast<UPCGDynMeshBoundSelectionFactoryData>(RunBind(Cylinder, RunBind(Box, Rule)));
	if (TestNotNull(TEXT("Re-binding emits a bound Selector"), Rebound))
	{
		TestTrue(TEXT("Re-binding unwraps: the rule is held directly"), Rebound->Inner == Rule);
		TestTrue(TEXT("Re-binding moves it to the new mesh"), PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Rebound) == TArray<const UPCGData*>{ Cylinder });
	}

	// Several meshes and Selectors: one per pair, mesh-major, with both inputs' tags.
	UPCGDynMeshBindSelectionSettings* Settings = NewObject<UPCGDynMeshBindSelectionSettings>();
	FPCGDataCollection Input;
	auto Add = [&Input](FName Pin, const UPCGData* Data, const TCHAR* Tag)
	{
		FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
		Tagged.Pin = Pin;
		Tagged.Data = Data;
		Tagged.Tags.Add(Tag);
	};
	Add(PCGDynMeshBindSelectionConstants::MeshPin, Box, TEXT("BoxTag"));
	Add(PCGDynMeshBindSelectionConstants::MeshPin, Cylinder, TEXT("CylinderTag"));
	Add(PCGDynMeshBindSelectionConstants::SelectorInputPin, Rules[0].Rule, TEXT("UpTag"));
	Add(PCGDynMeshBindSelectionConstants::SelectorInputPin, Rules[3].Rule, TEXT("CreaseTag"));
	Input.TaggedData.Emplace_GetRef().Data = Settings;
	const FPCGElementPtr Element = Settings->GetElement();
	TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
	Context->AsyncState.bIsRunningOnMainThread = true;
	Context->AsyncState.NumAvailableTasks = 1;
	while (!Element->Execute(Context.Get())) {}
	const TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;
	if (TestEqual(TEXT("2 meshes x 2 Selectors give 4 bound Selectors"), Outputs.Num(), 4))
	{
		TestTrue(TEXT("First: box, By Normal, both tags"), Outputs[0].Tags.Contains(TEXT("BoxTag")) && Outputs[0].Tags.Contains(TEXT("UpTag")));
		TestTrue(TEXT("Second: box, By Face Angle"), Outputs[1].Tags.Contains(TEXT("BoxTag")) && Outputs[1].Tags.Contains(TEXT("CreaseTag")));
		TestTrue(TEXT("Third: cylinder, By Normal"), Outputs[2].Tags.Contains(TEXT("CylinderTag")) && Outputs[2].Tags.Contains(TEXT("UpTag")));
		TestTrue(TEXT("All on the Selector pin"), Algo::AllOf(Outputs, [](const FPCGTaggedData& Output) { return Output.Pin == PCGDynMeshBindSelectionConstants::SelectorOutputPin; }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionCompositorsTest,
	"PCGUtils.DynMesh.BindSelection.Compositors", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionCompositorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* Box = MakeBindBox();
	UPCGDynamicMeshData* Cylinder = MakeBindCylinder();
	const UPCGUtilsDynMeshSelectionFactoryData* Up = BindByNormal(FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* Upper = BindInBox(FBox(FVector(-200, -200, 10), FVector(200, 200, 200)));
	const UPCGUtilsDynMeshSelectionFactoryData* BoundUp = RunBind(Box, Up);
	const UPCGUtilsDynMeshSelectionFactoryData* BoundUpper = RunBind(Box, Upper);

	for (const FBindCompositor& Compositor : BindCompositors())
	{
		struct FVariant { const TCHAR* Name; TArray<const UPCGUtilsDynMeshSelectionFactoryData*> Inputs; bool bBound; };
		TArray<FVariant> Variants;
		if (Compositor.bSingleInput)
		{
			Variants = { { TEXT("rule"), { Up }, false }, { TEXT("bound"), { BoundUp }, true } };
		}
		else
		{
			Variants = {
				{ TEXT("rules"), { Up, Upper }, false },
				{ TEXT("bound"), { BoundUp, BoundUpper }, true },
				{ TEXT("bound + rule"), { BoundUp, Upper }, true },
				{ TEXT("rule + bound"), { Up, BoundUpper }, true } };
		}
		const UPCGUtilsDynMeshSelectionFactoryData* RuleOutput = RunCompositor(Compositor, Variants[0].Inputs);
		if (!TestNotNull(FString::Printf(TEXT("%s with rules emits a Selector"), *Compositor.Name), RuleOutput)) { continue; }
		TestTrue(FString::Printf(TEXT("%s with only rule inputs still emits a rule"), *Compositor.Name), IsRuleType(RuleOutput));
		for (int32 Index = 1; Index < Variants.Num(); ++Index)
		{
			const FVariant& Variant = Variants[Index];
			const UPCGUtilsDynMeshSelectionFactoryData* Output = RunCompositor(Compositor, Variant.Inputs);
			const FString What = FString::Printf(TEXT("%s (%s)"), *Compositor.Name, Variant.Name);
			if (!TestNotNull(FString::Printf(TEXT("%s emits a Selector"), *What), Output)) { continue; }
			TestTrue(FString::Printf(TEXT("%s emits a bound Selector"), *What), IsBoundType(Output));
			TestTrue(FString::Printf(TEXT("%s is bound to the box"), *What), PCGUtilsDynMeshBoundSelectors::GetBoundTargets(Output) == TArray<const UPCGData*>{ Box });
			SameSelection(*this, What + TEXT(" on the box"), Output, RuleOutput, Box);
			SameSelection(*this, What + TEXT(" on a cylinder"), Output, RuleOutput, Cylinder);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionMismatchTest,
	"PCGUtils.DynMesh.BindSelection.DifferentMeshesError", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionMismatchTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* BoxA = MakeBindBox();
	UPCGDynamicMeshData* BoxB = MakeBindBox(1, FVector(500, 0, 0));
	const UPCGUtilsDynMeshSelectionFactoryData* Up = BindByNormal(FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* Down = BindByNormal(-FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* OnA = RunBind(BoxA, Up);
	const UPCGUtilsDynMeshSelectionFactoryData* OnB = RunBind(BoxB, Down);

	// Input 1 is a rule (ignored by the check); inputs 0 and 2 are bound to different boxes.
	AddExpectedError(TEXT("AND: bound Selectors on pin 'Selectors' are bound to different meshes\\. Input 0 is bound to DynMesh .*; input 2 is bound to DynMesh "),
		EAutomationExpectedErrorFlags::Contains, 1);
	const FBindCompositor And = BindCompositors()[0];
	const UPCGUtilsDynMeshSelectionFactoryData* Output = RunCompositor(And, { OnA, Down, OnB });
	TestNull(TEXT("Bound inputs on different meshes: nothing is emitted (no silent choice)"), Output);

	// The same mesh through two Bind nodes is the same mesh.
	TestNotNull(TEXT("Two Binds of one mesh combine"), RunCompositor(And, { OnA, RunBind(BoxA, Down) }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionCacheIdentityTest,
	"PCGUtils.DynMesh.BindSelection.CacheIdentity", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionCacheIdentityTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* BoxA = MakeBindBox();
	UPCGDynamicMeshData* BoxB = MakeBindBox();
	const UPCGUtilsDynMeshSelectionFactoryData* Up = BindByNormal(FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* Wider = BindByNormal(FVector::UpVector, 0.5);
	const UPCGUtilsDynMeshSelectionFactoryData* UpInverted = BindByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshSelectorDomain::Auto, true);
	auto Crc = [](const UPCGData* Data) { return Data ? Data->GetOrComputeCrc(true).GetValue() : 0u; };

	const uint32 Base = Crc(RunBind(BoxA, Up));
	TestEqual(TEXT("Binding the same rule to the same mesh again gives the same identity"), Crc(RunBind(BoxA, Up)), Base);
	TestNotEqual(TEXT("Another mesh changes the identity"), Crc(RunBind(BoxB, Up)), Base);
	TestNotEqual(TEXT("Another threshold changes the identity"), Crc(RunBind(BoxA, Wider)), Base);
	TestNotEqual(TEXT("Invert on the rule changes the identity"), Crc(RunBind(BoxA, UpInverted)), Base);

	const FBindCompositor And = PCGUtilsDynMeshBindSelectionTests::BindCompositors()[0];
	const UPCGUtilsDynMeshSelectionFactoryData* Upper = BindInBox(FBox(FVector(-200, -200, 10), FVector(200, 200, 200)));
	const UPCGUtilsDynMeshSelectionFactoryData* UpperInverted = BindInBox(FBox(FVector(-200, -200, 10), FVector(200, 200, 200)), true);
	const uint32 Composed = Crc(RunCompositor(And, { RunBind(BoxA, Up), Upper }));
	TestEqual(TEXT("A bound AND rebuilt unchanged keeps its identity"), Crc(RunCompositor(And, { RunBind(BoxA, Up), Upper })), Composed);
	TestNotEqual(TEXT("A bound AND changes identity with its bound mesh"), Crc(RunCompositor(And, { RunBind(BoxB, Up), Upper })), Composed);
	TestNotEqual(TEXT("A bound AND changes identity with a rule input's setting"), Crc(RunCompositor(And, { RunBind(BoxA, Up), UpperInverted })), Composed);
	TestNotEqual(TEXT("A bound AND changes identity with a bound input's rule"), Crc(RunCompositor(And, { RunBind(BoxA, Wider), Upper })), Composed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionPinTypesTest,
	"PCGUtils.DynMesh.BindSelection.PinTypes", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionPinTypesTest::RunTest(const FString&)
{
	const FPCGDataTypeIdentifier BoundType(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier RuleType(FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	auto MakeNode = [](UPCGSettings* Settings)
	{
		UPCGNode* Node = NewObject<UPCGNode>();
		Settings->Rename(nullptr, Node);
		Node->SetSettingsInterface(Settings);
		return Node;
	};

	UPCGNode* Bind = MakeNode(NewObject<UPCGDynMeshBindSelectionSettings>());
	TestTrue(TEXT("Select | Bind's output is gold (bound)"), Bind->GetOutputPin(PCGDynMeshBindSelectionConstants::SelectorOutputPin)->GetCurrentTypesID() == BoundType);
	TArray<FName> InputLabels;
	for (const UPCGPin* Pin : Bind->GetInputPins()) { InputLabels.Add(Pin->Properties.Label); }
	TestTrue(FString::Printf(TEXT("Pins in role order: Mesh, then Selector (%s)"), *FString::JoinBy(InputLabels, TEXT(", "), [](FName N) { return N.ToString(); })), InputLabels.Num() >= 2 && InputLabels[0] == PCGDynMeshBindSelectionConstants::MeshPin &&
		InputLabels[1] == PCGDynMeshBindSelectionConstants::SelectorInputPin);

	UPCGNode* Rule = MakeNode(NewObject<UPCGDynMeshNormalSelectionFactoryProviderSettings>());
	UPCGNode* And = MakeNode(NewObject<UPCGDynMeshSelectionFactoryGroupProviderSettings>());
	UPCGPin* AndOut = And->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
	UPCGPin* AndIn = And->GetInputPin(PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin);
	TestTrue(TEXT("AND with nothing wired is a rule"), AndOut->GetCurrentTypesID() == RuleType);
	AndIn->AddEdgeTo(Rule->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin));
	TestTrue(TEXT("AND with a rule wired is a rule (yellow)"), AndOut->GetCurrentTypesID() == RuleType);
	AndIn->AddEdgeTo(Bind->GetOutputPin(PCGDynMeshBindSelectionConstants::SelectorOutputPin));
	TestTrue(TEXT("AND with a bound Selector wired is bound (gold)"), AndOut->GetCurrentTypesID() == BoundType);

	UPCGDynMeshExpandContractSelectionSettings* ExpandSettings = NewObject<UPCGDynMeshExpandContractSelectionSettings>();
	ExpandSettings->OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
	UPCGNode* Expand = MakeNode(ExpandSettings);
	UPCGPin* ExpandOut = Expand->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin);
	if (TestNotNull(TEXT("Expand in Selector mode has a Selector output"), ExpandOut))
	{
		Expand->GetInputPin(PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin)->AddEdgeTo(Rule->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin));
		TestTrue(TEXT("Expand of a rule is a rule"), ExpandOut->GetCurrentTypesID() == RuleType);
		// Through a chain: Bind -> Expand -> NOT.
		Expand->GetInputPin(PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin)->BreakAllEdges();
		Expand->GetInputPin(PCGDynMeshExpandContractSelectionConstants::SeedSelectorPin)->AddEdgeTo(Bind->GetOutputPin(PCGDynMeshBindSelectionConstants::SelectorOutputPin));
		TestTrue(TEXT("Expand of a bound Selector is bound"), ExpandOut->GetCurrentTypesID() == BoundType);
		UPCGDynMeshSelectionFactoryGroupProviderSettings* NotSettings = NewObject<UPCGDynMeshSelectionFactoryGroupProviderSettings>();
		NotSettings->Mode = EPCGUtilsDynMeshSelectionFactoryGroupMode::Not;
		UPCGNode* Not = MakeNode(NotSettings);
		Not->GetInputPin(PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin)->AddEdgeTo(ExpandOut);
		TestTrue(TEXT("NOT of Expand of a bound Selector is bound"), Not->GetOutputPin(PCGUtilsDynMeshSelectionFactoryConstants::OutputPin)->GetCurrentTypesID() == BoundType);
	}

	AndIn->BreakAllEdges();
	TestTrue(TEXT("Unwiring the bound Selector turns AND back into a rule"), AndOut->GetCurrentTypesID() == RuleType);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionRealizeUnchangedTest,
	"PCGUtils.DynMesh.BindSelection.RealizeSelectionUnchanged", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionRealizeUnchangedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* Box = MakeBindBox();
	const UPCGUtilsDynMeshSelectionFactoryData* Up = BindByNormal(FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* BoundUp = RunBind(Box, Up);
	for (const EPCGUtilsDynMeshSelectionElementType ElementType :
		{ EPCGUtilsDynMeshSelectionElementType::Vertex, EPCGUtilsDynMeshSelectionElementType::Edge, EPCGUtilsDynMeshSelectionElementType::Triangle })
	{
		auto Realize = [&](const UPCGUtilsDynMeshSelectionFactoryData* Selector) -> const UPCGDynamicMeshSelectionData*
		{
			UPCGBuildDynMeshSelectionSettings* Settings = NewObject<UPCGBuildDynMeshSelectionSettings>();
			Settings->ElementType = ElementType;
			for (const FPCGTaggedData& Output : RunBindNode(Settings, { { PCGDynamicMeshSelectionConstants::MeshInputPin, Box },
				{ PCGUtilsDynMeshSelectionFactoryConstants::FactoriesInputPin, Selector } }))
			{
				if (const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Output.Data)) { return Selection; }
			}
			return nullptr;
		};
		const UPCGDynamicMeshSelectionData* FromRule = Realize(Up);
		const UPCGDynamicMeshSelectionData* FromBound = Realize(BoundUp);
		const FString Type = StaticEnum<EPCGUtilsDynMeshSelectionElementType>()->GetNameStringByValue(static_cast<int64>(ElementType));
		if (TestNotNull(*FString::Printf(TEXT("Realize Selection (%s) with a rule"), *Type), FromRule) &&
			TestNotNull(*FString::Printf(TEXT("Realize Selection (%s) with a bound Selector"), *Type), FromBound))
		{
			TestTrue(*FString::Printf(TEXT("Realize Selection (%s): a bound Selector selects what its rule does"), *Type),
				FromRule->GetSelection().Selection.Num() > 0 &&
				FromRule->GetSelection().Selection.Num() == FromBound->GetSelection().Selection.Num() &&
				FromRule->GetSelection().Selection.Includes(FromBound->GetSelection().Selection));
		}
	}
	return true;
}

// A compositor chain over a 100k-triangle mesh: a consumer of the bound chain must not be slower than a consumer of the
// same chain built from rules (binding adds one forwarding call per Selector, nothing per element).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBindSelectionCostTest,
	"PCGUtils.DynMesh.Perf.BoundCompositorCost", PCGUtilsDynMeshBindSelectionTests::BindSelectionTestFlags)
bool FPCGUtilsBindSelectionCostTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBindSelectionTests;
	UPCGDynamicMeshData* Mesh = MakeBindBox(91);
	const int32 Triangles = BindMeshOf(Mesh).TriangleCount();
	TestTrue(FString::Printf(TEXT("The mesh has about 100k triangles (%d)"), Triangles), Triangles >= 95000);

	const UPCGUtilsDynMeshSelectionFactoryData* Up = BindByNormal(FVector::UpVector, 0.9);
	const UPCGUtilsDynMeshSelectionFactoryData* Upper = BindInBox(FBox(FVector(-200, -200, -20), FVector(200, 200, 200)));
	const TArray<FBindCompositor> Compositors = BindCompositors();
	const FBindCompositor& And = Compositors[0];
	const FBindCompositor& Expand = Compositors[3];
	const FBindCompositor& Or = Compositors[1];
	// OR(Expand(AND(Up, Upper)), Upper): three compositor levels.
	const UPCGUtilsDynMeshSelectionFactoryData* RuleChain = RunCompositor(Or, { RunCompositor(Expand, { RunCompositor(And, { Up, Upper }) }), Upper });
	const UPCGUtilsDynMeshSelectionFactoryData* BoundChain = RunCompositor(Or, { RunCompositor(Expand, { RunCompositor(And, { RunBind(Mesh, Up), Upper }) }), Upper });
	if (!TestNotNull(TEXT("Rule chain built"), RuleChain) || !TestNotNull(TEXT("Bound chain built"), BoundChain)) { return true; }
	TestTrue(TEXT("The bound chain is bound"), IsBoundType(BoundChain));

	auto Time = [&](const UPCGUtilsDynMeshSelectionFactoryData* Chain, int32& OutCount)
	{
		double Best = TNumericLimits<double>::Max();
		for (int32 Run = 0; Run < 5; ++Run)
		{
			TSet<int32> Selected;
			const double Start = FPlatformTime::Seconds();
			BindEvaluate(Chain, Mesh, EGeometryElementType::Face, Selected);
			Best = FMath::Min(Best, FPlatformTime::Seconds() - Start);
			OutCount = Selected.Num();
		}
		return Best * 1000.0;
	};
	int32 RuleCount = 0, BoundCount = 0;
	// Interleaved so machine load hits both the same way.
	const double RuleMs = Time(RuleChain, RuleCount);
	const double BoundMs = Time(BoundChain, BoundCount);
	const double RuleMsAgain = Time(RuleChain, RuleCount);
	const double RuleBest = FMath::Min(RuleMs, RuleMsAgain);
	AddInfo(FString::Printf(TEXT("PCGUtilsPerf.BoundCompositor: %d triangles, rule chain %.2f ms, bound chain %.2f ms, %d selected"), Triangles, RuleBest, BoundMs, BoundCount));
	TestEqual(TEXT("Both chains select the same triangles"), BoundCount, RuleCount);
	TestTrue(FString::Printf(TEXT("The bound chain costs the consumer no more than the rule chain, within noise (%.2f vs %.2f ms)"), BoundMs, RuleBest),
		BoundMs <= RuleBest * 1.25 + 2.0);
	return true;
}

#endif
