// Copyright Max Harris

// Builder parity: a chain of process nodes realised at the end must give the same mesh as realising first and running
// the same nodes on the mesh. Written for the designer's 2026-12-05 report ("PCGUtils Selector and Builder Overhaul",
// "Builder selection still broken"): Star -> Bevel Edges [By Normal] -> Delete Selection [By Normal] deleted a
// different set as a Builder than on the realised mesh.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/Attributes/PCGMaterial.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/PCGUtilsDynMeshOperandProcessBase.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshSelectionFactoryGroup.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Elements/Topology/PCGDynMeshPlanarCut.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UObject/UObjectIterator.h"

namespace PCGUtilsDynMeshBuilderParityTests
{
	using namespace PCGUtilsDynMeshBuilderParity;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const UPCGUtilsDynMeshBuilderFactoryData* StarBuilder()
	{
		// The designer's Builder | Star with its defaults (5 points), fitted into each seed's bounds.
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	}

	UPCGDynMeshNormalSelectionFactoryData* ByNormal(const FVector& Direction, double Dot,
		EPCGUtilsDynMeshDistanceComparison Compare = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = Compare;
		Factory->Comparison.DotConstant = Dot;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	UPCGDynMeshSelectionFactoryGroupData* Not(const UPCGUtilsDynMeshSelectionFactoryData* Child)
	{
		UPCGDynMeshSelectionFactoryGroupData* Factory = NewObject<UPCGDynMeshSelectionFactoryGroupData>();
		Factory->Mode = EPCGUtilsDynMeshSelectionFactoryGroupMode::Not;
		Factory->ChildFactories.Add(Child);
		return Factory;
	}

	FStep MakeStep(UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr,
		int32 ResultOfStep = INDEX_NONE)
	{
		FStep Step;
		Step.Settings = Settings;
		Step.Selector = Selector;
		Step.SelectorFromResultOfStep = ResultOfStep;
		return Step;
	}

	/** The Delete Selection selectors tried: the exact values are not visible in the designer's screenshots. */
	struct FDeleteVariant { const TCHAR* Name; TFunction<UPCGDynMeshNormalSelectionFactoryData*()> Make; };
	TArray<FDeleteVariant> DeleteVariants()
	{
		return {
			{ TEXT("not facing up (dot < 0.9)"), [] { return ByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshDistanceComparison::StrictlySmaller); } },
			{ TEXT("facing up (dot >= 0.9), inverted"), [] { return ByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, true); } },
			{ TEXT("facing up (dot >= 0.5), inverted"), [] { return ByNormal(FVector::UpVector, 0.5, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, true); } },
		};
	}

	/** Every process class that accepts a Builder on its main input with its default settings, by name. */
	TArray<UClass*> BuilderProcessClasses()
	{
		TArray<UClass*> Classes;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->IsChildOf(UPCGUtilsDynMeshProcessBaseSettings::StaticClass()) ||
				Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
				Class->GetName().StartsWith(TEXT("SKEL_")) || Class->GetName().StartsWith(TEXT("REINST_")))
			{
				continue;
			}
			if (GetDefault<UPCGUtilsDynMeshProcessBaseSettings>(Class)->SupportsDeferredBuilderProcessing())
			{
				Classes.Add(Class);
			}
		}
		Classes.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
		return Classes;
	}

	UPCGUtilsDynMeshProcessBaseSettings* MakeNode(UClass* Class)
	{
		return NewObject<UPCGUtilsDynMeshProcessBaseSettings>(GetTransientPackage(), Class);
	}

	FOptions SweepOptions()
	{
		FOptions Options;
		Options.SeedTransforms = { FTransform::Identity, FTransform(FRotator(0.0, 37.0, 0.0), FVector(300.0, -120.0, 40.0)) };
		return Options;
	}

	/** A node's `Space` setting (Mirror, Array, ...), if it has one of type EPCGUtilsDynMeshTransformSpace. */
	FEnumProperty* SpaceProperty(const UPCGSettings* Settings)
	{
		FEnumProperty* Property = Settings ? CastField<FEnumProperty>(Settings->GetClass()->FindPropertyByName(TEXT("Space"))) : nullptr;
		return Property && Property->GetEnum() == StaticEnum<EPCGUtilsDynMeshTransformSpace>() ? Property : nullptr;
	}

	/**
	 * Builder Local is the one setting documented to mean different things in the two modes: on a Builder it is the
	 * Builder's own frame (rotated and placed with the seed), on concrete data, which has no Builder frame, it falls back
	 * to DynMesh Local (the mesh's bounds centre, unrotated). Switches every such step to DynMesh Local, the frame both
	 * modes share, and returns how many it switched.
	 */
	int32 SwitchBuilderLocalToDynMeshLocal(const TArray<FStep>& Steps)
	{
		int32 Switched = 0;
		for (const FStep& Step : Steps)
		{
			if (FEnumProperty* Property = SpaceProperty(Step.Settings))
			{
				void* Value = Property->ContainerPtrToValuePtr<void>(Step.Settings);
				if (Property->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value) == static_cast<int64>(EPCGUtilsDynMeshTransformSpace::BuilderLocal))
				{
					Property->GetUnderlyingProperty()->SetIntPropertyValue(Value, static_cast<int64>(EPCGUtilsDynMeshTransformSpace::DynMeshLocal));
					++Switched;
				}
			}
		}
		return Switched;
	}

	/**
	 * Decimate (Geometry Script's QEM simplifier) breaks cost ties by element order, and a symmetric shape is full of
	 * ties; the two runs reach the same shape through different element IDs, so it may collapse different edges.
	 * Such a chain is held to the same counts (vertices, triangles, open edges) rather than the same triangles.
	 */
	bool EndsInOrderSensitiveNode(const TArray<FStep>& Steps)
	{
		return !Steps.IsEmpty() && Steps.Last().Settings && Steps.Last().Settings->GetClass()->GetName() == TEXT("PCGDynMeshDecimateSettings");
	}

	bool OnlyTriangleChoiceDiffers(const FReport& Report)
	{
		for (const FSeedResult& Seed : Report.Seeds)
		{
			for (const FString& Difference : Seed.Differences)
			{
				if (!Difference.Contains(TEXT("have no equal triangle")) && !Difference.Contains(TEXT("Result selects"))) { return false; }
			}
		}
		return true;
	}

	/** Runs a sweep chain and files it: matched, produced nothing, differs by Builder Local design, or differs. */
	struct FSweepTally
	{
		int32 Compared = 0;
		TArray<FString> Skipped, ByDesign, OrderSensitive, Differing;

		void Add(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const TArray<FStep>& Steps)
		{
			const FReport Report = Run(Leaf, Steps, SweepOptions());
			if (Report.BothEmpty()) { Skipped.Add(Report.Chain); return; }
			++Compared;
			if (Report.Matches()) { return; }
			if (EndsInOrderSensitiveNode(Steps) && OnlyTriangleChoiceDiffers(Report))
			{
				OrderSensitive.Add(Report.Chain + TEXT(": ") + Report.Summary());
				return;
			}
			if (SwitchBuilderLocalToDynMeshLocal(Steps) > 0)
			{
				const FReport Shared = Run(Leaf, Steps, SweepOptions());
				if (Shared.Matches())
				{
					ByDesign.Add(Report.Chain + TEXT(" (matches with Space = DynMesh Local): ") + Report.Summary());
					return;
				}
				Differing.Add(Report.Chain + TEXT(": ") + Report.Summary() + TEXT(" | still differs with Space = DynMesh Local: ") + Shared.Summary());
				return;
			}
			Differing.Add(Report.Chain + TEXT(": ") + Report.Summary());
		}
	};
}

/** The sweeps run every node with default settings, so plenty of combinations are invalid and log why. */
class FPCGUtilsBuilderParitySweepTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsBuilderParitySweepTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityDesignerStarTest,
	"PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDelete", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityDesignerStarTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	for (const FDeleteVariant& Variant : DeleteVariants())
	{
		UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
		UPCGDeleteDynamicMeshSelectionSettings* Delete = NewObject<UPCGDeleteDynamicMeshSelectionSettings>();
		const FReport Report = Run(StarBuilder(), {
			MakeStep(Bevel, ByNormal(FVector::UpVector, 0.9)),
			MakeStep(Delete, Variant.Make()) });
		TestFalse(FString::Printf(TEXT("Delete %s: the chain produced a mesh"), Variant.Name), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Bevel [up] -> Delete [%s]: as a Builder = realised first (%s)"), Variant.Name, *Report.Summary()),
			Report.Matches());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityDesignerStarExtrudeTest,
	"PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDeleteExtrude", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityDesignerStarExtrudeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	for (const FDeleteVariant& Variant : DeleteVariants())
	{
		UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
		UPCGDeleteDynamicMeshSelectionSettings* Delete = NewObject<UPCGDeleteDynamicMeshSelectionSettings>();
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		const UPCGDynMeshNormalSelectionFactoryData* DeleteSelector = Variant.Make();
		const FReport Report = Run(StarBuilder(), {
			MakeStep(Bevel, ByNormal(FVector::UpVector, 0.9)),
			MakeStep(Delete, DeleteSelector),
			MakeStep(Extrude, Not(DeleteSelector)) });
		TestFalse(FString::Printf(TEXT("Delete %s then Extrude: the chain produced a mesh"), Variant.Name), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Bevel [up] -> Delete [%s] -> Extrude [NOT of it]: as a Builder = realised first (%s)"),
			Variant.Name, *Report.Summary()), Report.Matches());
	}
	return true;
}

// Cache identity of a whole Builder chain (follow-up to the 2026-12-05 cache fix, 55d0675). The full CRC is the
// configuration identity: equal for an unchanged rebuild, different when any node or Selector in the chain changes.
// The cheap CRC PCG keys downstream caches on carries each factory object's unique ID, so every re-execution is new.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityChainCrcTest,
	"PCGUtils.DynMesh.BuilderParity.ChainCacheIdentity", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityChainCrcTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
	UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
	UPCGDeleteDynamicMeshSelectionSettings* Delete = NewObject<UPCGDeleteDynamicMeshSelectionSettings>();
	UPCGDynMeshNormalSelectionFactoryData* BevelSelector = ByNormal(FVector::UpVector, 0.9);
	UPCGDynMeshNormalSelectionFactoryData* DeleteSelector = ByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, true);

	auto Build = [&]() -> const UPCGUtilsDynMeshBuilderFactoryData*
	{
		// Selector factories cache their CRC once computed; a changed Selector node emits a fresh object, so do that.
		UPCGDynMeshNormalSelectionFactoryData* FreshBevelSelector = DuplicateObject(BevelSelector, GetTransientPackage());
		UPCGDynMeshNormalSelectionFactoryData* FreshDeleteSelector = DuplicateObject(DeleteSelector, GetTransientPackage());
		return BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(Star->CreateFactory(nullptr)),
			{ MakeStep(Bevel, FreshBevelSelector), MakeStep(Delete, FreshDeleteSelector) });
	};
	auto Full = [](const UPCGUtilsDynMeshBuilderFactoryData* Chain) { return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0u; };

	// Part by part first, so a failure names the part whose identity is unstable.
	{
		const UPCGData* LeafA = Star->CreateFactory(nullptr);
		const UPCGData* LeafB = Star->CreateFactory(nullptr);
		TestEqual(TEXT("Leaf Builder: stable full CRC"), LeafB->GetOrComputeCrc(true).GetValue(), LeafA->GetOrComputeCrc(true).GetValue());
		const UPCGDynMeshNormalSelectionFactoryData* SelA = DuplicateObject(BevelSelector, GetTransientPackage());
		const UPCGDynMeshNormalSelectionFactoryData* SelB = DuplicateObject(BevelSelector, GetTransientPackage());
		TestEqual(TEXT("Selector: stable full CRC"), SelB->GetOrComputeCrc(true).GetValue(), SelA->GetOrComputeCrc(true).GetValue());
		const UPCGUtilsDynMeshBuilderFactoryData* OneA = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(LeafA), { MakeStep(Bevel, nullptr) });
		const UPCGUtilsDynMeshBuilderFactoryData* OneB = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(LeafA), { MakeStep(Bevel, nullptr) });
		TestEqual(TEXT("One decorator on the same leaf, no Selector: stable full CRC"), Full(OneB), Full(OneA));
		const UPCGUtilsDynMeshBuilderFactoryData* OneC = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(LeafB), { MakeStep(Bevel, nullptr) });
		TestEqual(TEXT("One decorator on an equal leaf, no Selector: stable full CRC"), Full(OneC), Full(OneA));
		const UPCGUtilsDynMeshBuilderFactoryData* SelOneA = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(LeafA), { MakeStep(Bevel, SelA) });
		const UPCGUtilsDynMeshBuilderFactoryData* SelOneB = BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(LeafA), { MakeStep(Bevel, SelB) });
		TestEqual(TEXT("One decorator with equal Selectors: stable full CRC"), Full(SelOneB), Full(SelOneA));
	}

	const UPCGUtilsDynMeshBuilderFactoryData* First = Build();
	const UPCGUtilsDynMeshBuilderFactoryData* Again = Build();
	if (!TestNotNull(TEXT("The chain builds"), First) || !TestNotNull(TEXT("The chain rebuilds"), Again)) { return false; }
	const uint32 Base = Full(First);
	TestEqual(TEXT("An unchanged rebuild has the same full CRC"), Full(Again), Base);
	{
		// Fresh objects: UPCGData::GetOrComputeCrc hands back a cached full CRC even when asked for the cheap one.
		const UPCGUtilsDynMeshBuilderFactoryData* CheapA = Build();
		const UPCGUtilsDynMeshBuilderFactoryData* CheapB = Build();
		TestNotEqual(TEXT("Each execution has its own cheap CRC (unique ID)"), CheapA->GetOrComputeCrc(false).GetValue(), CheapB->GetOrComputeCrc(false).GetValue());
	}

	struct FChange { const TCHAR* What; TFunction<void()> Apply; TFunction<void()> Undo; };
	const FChange Changes[] = {
		{ TEXT("Star points"), [&] { Star->Points = 6; }, [&] { Star->Points = 5; } },
		{ TEXT("Bevel distance"), [&] { Bevel->BevelDistance.Constant += 3.0; }, [&] { Bevel->BevelDistance.Constant -= 3.0; } },
		{ TEXT("Delete mode"), [&] { Delete->DeleteMode = EPCGDeleteDynamicMeshSelectionMode::Vertices; }, [&] { Delete->DeleteMode = EPCGDeleteDynamicMeshSelectionMode::Triangles; } },
		{ TEXT("Delete Output Selection Data (what it hands on)"), [&] { Delete->bOutputSelectionData = true; }, [&] { Delete->bOutputSelectionData = false; } },
		{ TEXT("Bevel Pass Selection On In Builders"), [&] { Bevel->bLegacyBuilderSelectionHandoff = true; }, [&] { Bevel->bLegacyBuilderSelectionHandoff = false; } },
		{ TEXT("Bevel Selector Invert"), [&] { BevelSelector->bInvertSelection = true; }, [&] { BevelSelector->bInvertSelection = false; } },
		{ TEXT("Delete Selector threshold"), [&] { DeleteSelector->Comparison.DotConstant = 0.5; }, [&] { DeleteSelector->Comparison.DotConstant = 0.9; } },
		{ TEXT("Delete Selector direction"), [&] { DeleteSelector->ReferenceDirection = FVector::ForwardVector; }, [&] { DeleteSelector->ReferenceDirection = FVector::UpVector; } },
	};
	for (const FChange& Change : Changes)
	{
		Change.Apply();
		TestNotEqual(FString::Printf(TEXT("Changing %s changes the chain's full CRC"), Change.What), Full(Build()), Base);
		Change.Undo();
	}
	TestEqual(TEXT("Back to the original settings: the original full CRC"), Full(Build()), Base);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParitySingleNodeSweepTest, FPCGUtilsBuilderParitySweepTestBase,
	"PCGUtils.DynMesh.BuilderParity.Sweep.SingleNode", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParitySingleNodeSweepTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	FSweepTally Tally;
	for (UClass* Class : BuilderProcessClasses())
	{
		for (int32 Variant = 0; Variant < 2; ++Variant)
		{
			Tally.Add(StarBuilder(), { MakeStep(MakeNode(Class), Variant == 0 ? nullptr : ByNormal(FVector::UpVector, 0.9)) });
		}
	}
	AddInfo(FString::Printf(TEXT("Single node: %d chains compared, %d produced nothing either way, %d differ only by Builder Local, %d only in Decimate tie order: %s"),
		Tally.Compared, Tally.Skipped.Num(), Tally.ByDesign.Num(), Tally.OrderSensitive.Num(), *FString::Join(Tally.Skipped, TEXT("; "))));
	for (const FString& Line : Tally.ByDesign) { AddInfo(TEXT("Builder Local frame (by design): ") + Line); }
	for (const FString& Line : Tally.OrderSensitive) { AddInfo(TEXT("Same counts, different collapses (Decimate tie order): ") + Line); }
	for (const FString& Line : Tally.Differing) { AddError(TEXT("Builder differs from realised first: ") + Line); }
	TestTrue(TEXT("Some chains were compared"), Tally.Compared > 0);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityAfterTopologySweepTest, FPCGUtilsBuilderParitySweepTestBase,
	"PCGUtils.DynMesh.BuilderParity.Sweep.AfterResultNode", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityAfterTopologySweepTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const TArray<UClass*> Classes = BuilderProcessClasses();

	// First nodes: everything that reports result faces, the topology nodes that discard the selection, and two
	// topology-preserving nodes restricted by a Selector (they used to hand that selection on inside a Builder).
	TArray<UClass*> FirstClasses;
	for (UClass* Class : Classes)
	{
		if (Class->IsChildOf(UPCGUtilsDynMeshTopologyProcessBaseSettings::StaticClass()) ||
			Class == UPCGDynMeshMirrorSettings::StaticClass() || Class == UPCGDynMeshPlanarCutSettings::StaticClass() ||
			Class == UPCGDynMeshBooleanSettings::StaticClass() || Class == UPCGTransformDynMeshSettings::StaticClass() ||
			Class == UPCGMaterialSettings::StaticClass())
		{
			FirstClasses.Add(Class);
		}
	}

	FSweepTally Tally;
	for (UClass* FirstClass : FirstClasses)
	{
		const bool bHasResult = FirstClass->IsChildOf(UPCGUtilsDynMeshTopologyProcessBaseSettings::StaticClass());
		for (UClass* SecondClass : Classes)
		{
			for (int32 Variant = 0; Variant < 3; ++Variant)
			{
				if (Variant == 2 && !bHasResult) { continue; }
				UPCGUtilsDynMeshProcessBaseSettings* First = MakeNode(FirstClass);
				if (bHasResult) { CastChecked<UPCGUtilsDynMeshTopologyProcessBaseSettings>(First)->bOutputResultSelector = true; }
				const FStep FirstStep = MakeStep(First, ByNormal(FVector::UpVector, 0.9));
				const FStep SecondStep = Variant == 0 ? MakeStep(MakeNode(SecondClass))
					: Variant == 1 ? MakeStep(MakeNode(SecondClass), ByNormal(FVector::UpVector, 0.9, EPCGUtilsDynMeshDistanceComparison::EqualOrGreater, true))
					: MakeStep(MakeNode(SecondClass), nullptr, /*ResultOfStep=*/0);
				Tally.Add(StarBuilder(), { FirstStep, SecondStep });
			}
		}
	}
	AddInfo(FString::Printf(TEXT("After a first node: %d chains compared, %d produced nothing either way, %d differ only by Builder Local, %d only in Decimate tie order."),
		Tally.Compared, Tally.Skipped.Num(), Tally.ByDesign.Num(), Tally.OrderSensitive.Num()));
	for (const FString& Line : Tally.Skipped) { AddInfo(TEXT("Produced nothing either way: ") + Line); }
	for (const FString& Line : Tally.ByDesign) { AddInfo(TEXT("Builder Local frame (by design): ") + Line); }
	for (const FString& Line : Tally.OrderSensitive) { AddInfo(TEXT("Same counts, different collapses (Decimate tie order): ") + Line); }
	for (const FString& Line : Tally.Differing) { AddError(TEXT("Builder differs from realised first: ") + Line); }
	TestTrue(TEXT("Some chains were compared"), Tally.Compared > 0);
	return true;
}


// Realize Selection on a Builder (slice 1, 2026-12-06): Star -> Realize Selection [up] in each element type -> every
// node that takes a Builder. Same classification as the other sweeps (Builder Local frame, Decimate tie order).
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityAfterRealizeSelectionSweepTest, FPCGUtilsBuilderParitySweepTestBase,
	"PCGUtils.DynMesh.BuilderParity.Sweep.AfterRealizeSelection", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityAfterRealizeSelectionSweepTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	FSweepTally Tally, Operand;
	for (UClass* Class : BuilderProcessClasses())
	{
		// Boolean and Planar Boolean refuse DynMesh Selection data when realised ("Selections and mixed types are not
		// supported"); since 2026-12-07 their Builder path refuses an active selection with the same error, so both
		// runs produce nothing and the chains count as matching. They get an operand (a Box), since with nothing on the
		// operand pin a Builder passes through untouched (object identity is kept) and is not checked. Tallied apart.
		const bool bOperand = Class->IsChildOf(UPCGUtilsDynMeshOperandProcessBaseSettings::StaticClass());
		for (const EPCGUtilsDynMeshSelectionElementType ElementType :
			{ EPCGUtilsDynMeshSelectionElementType::Triangle, EPCGUtilsDynMeshSelectionElementType::Edge, EPCGUtilsDynMeshSelectionElementType::Vertex })
		{
			UPCGBuildDynMeshSelectionSettings* Realize = NewObject<UPCGBuildDynMeshSelectionSettings>();
			Realize->ElementType = ElementType;
			FStep Second = MakeStep(MakeNode(Class));
			if (bOperand)
			{
				FPCGTaggedData& OperandInput = Second.ExtraBuilderInputs.Emplace_GetRef();
				OperandInput.Data = Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
				OperandInput.Pin = PCGUtilsDynMeshOperandProcessConstants::OperandPin;
			}
			(bOperand ? Operand : Tally).Add(StarBuilder(), { MakeStep(Realize, ByNormal(FVector::UpVector, 0.9)), Second });
		}
	}
	AddInfo(FString::Printf(TEXT("After Realize Selection: %d chains compared, %d produced nothing either way, %d differ only by Builder Local, %d only in Decimate tie order."),
		Tally.Compared, Tally.Skipped.Num(), Tally.ByDesign.Num(), Tally.OrderSensitive.Num()));
	for (const FString& Line : Tally.Skipped) { AddInfo(TEXT("Produced nothing either way: ") + Line); }
	for (const FString& Line : Tally.ByDesign) { AddInfo(TEXT("Builder Local frame (by design): ") + Line); }
	for (const FString& Line : Tally.OrderSensitive) { AddInfo(TEXT("Same counts, different collapses (Decimate tie order): ") + Line); }
	for (const FString& Line : Tally.Differing) { AddError(TEXT("Builder differs from realised first: ") + Line); }
	AddInfo(FString::Printf(TEXT("Operand nodes after Realize Selection: %d chains, %d refused both ways."),
		Operand.Compared + Operand.Skipped.Num(), Operand.Skipped.Num()));
	for (const FString& Line : Operand.Differing) { AddError(TEXT("Operand node: Builder differs from realised first: ") + Line); }
	TestTrue(TEXT("Some chains were compared"), Tally.Compared > 0);
	TestTrue(TEXT("Operand nodes were run"), Operand.Compared + Operand.Skipped.Num() > 0);
	return true;
}

// Selection Outputs in Builder chains (2026-12-07): Planar Cut's Cut/Fill and Boolean's Overlapping/Effected used to
// refuse Builders (the node skipped them and emitted nothing). They now write a region layer on the mesh and the
// Selectors read it, so in a Builder chain they select the same elements as on the realised mesh, and still do after a
// later Transform. Compared in the Vertex, Edge and Face domains by position.
namespace PCGUtilsDynMeshBuilderParityTests
{
	UPCGTransformDynMeshSettings* MoveAndTurn()
	{
		UPCGTransformDynMeshSettings* Transform = NewObject<UPCGTransformDynMeshSettings>();
		Transform->Transform = FTransform(FRotator(20.0, 35.0, 0.0), FVector(40.0, -25.0, 60.0));
		return Transform;
	}

	FStep FromSelectorOutput(UPCGSettings* Settings, int32 Step, const TCHAR* Tag)
	{
		FStep Result = MakeStep(Settings, nullptr, Step);
		Result.SelectorSourcePin = PCGUtilsDynMeshSelectionFactoryConstants::OutputPin;
		Result.SelectorSourceTag = Tag;
		return Result;
	}

	/** A smaller box above the middle of each seed, as a Builder: overlaps the Star without sharing its faces. */
	const UPCGUtilsDynMeshBuilderFactoryData* OperandBox()
	{
		UPCGTransformDynMeshSettings* Shrink = NewObject<UPCGTransformDynMeshSettings>();
		Shrink->Space = EPCGUtilsDynMeshTransformSpace::DynMeshLocal;
		Shrink->Transform = FTransform(FRotator(0.0, 20.0, 0.0), FVector(15.0, 5.0, 25.0), FVector(0.55));
		return BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr)),
			{ MakeStep(Shrink) });
	}

	UPCGDynMeshBooleanSettings* BooleanWithSelectors(EGeometryScriptBooleanOperation Operation)
	{
		UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>();
		Boolean->BooleanOperation = Operation;
		Boolean->bOutputSelectors = true;
		return Boolean;
	}

	FStep BooleanStep(UPCGDynMeshBooleanSettings* Boolean, const UPCGUtilsDynMeshBuilderFactoryData* Operand)
	{
		FStep Step = MakeStep(Boolean);
		FPCGTaggedData& OperandInput = Step.ExtraBuilderInputs.Emplace_GetRef();
		OperandInput.Data = Operand;
		OperandInput.Pin = PCGUtilsDynMeshOperandProcessConstants::OperandPin;
		return Step;
	}

	int32 SelectedOnEverySeed(const FReport& Report, const FString& Key)
	{
		int32 Least = MAX_int32;
		for (const FSeedResult& Seed : Report.Seeds)
		{
			const int32* Count = Seed.SelectedCounts.Find(Key);
			Least = FMath::Min(Least, Count ? *Count : 0);
		}
		return Report.Seeds.IsEmpty() ? 0 : Least;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityPlanarCutOutputsTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.PlanarCut", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityPlanarCutOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	FOptions Options;
	Options.CompareSelectorOutputTags = { TEXT("Cut"), TEXT("Fill") };
	auto MakeCut = []
	{
		UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
		Cut->bOutputSelectors = true;
		// Through the middle of each seed's mesh, wherever the seed is.
		Cut->TransformMode = EPCGUtilsPlaneTransformMode::BoundsRelative;
		return Cut;
	};

	for (const bool bFill : { true, false })
	{
		const TCHAR* Variant = bFill ? TEXT("Fill Holes on") : TEXT("Fill Holes off (open cut)");
		{
			UPCGDynMeshPlanarCutSettings* Cut = MakeCut();
			Cut->Options.bFillHoles = bFill;
			const TArray<FStep> Steps = { MakeStep(Cut) };
			if (!TestNotNull(FString::Printf(TEXT("%s: Planar Cut with Selection Outputs emits a Builder"), Variant), BuildChain(StarBuilder(), Steps))) { continue; }
			const FReport Report = Run(StarBuilder(), Steps, Options);
			TestTrue(FString::Printf(TEXT("%s: Star -> Planar Cut: Selection Outputs match (%s)"), Variant, *Report.Summary()), Report.Matches());
			TestTrue(FString::Printf(TEXT("%s: Cut selects edges on every seed"), Variant), SelectedOnEverySeed(Report, TEXT("step 1 Cut Edge")) > 0);
			if (bFill) { TestTrue(TEXT("Fill selects faces on every seed"), SelectedOnEverySeed(Report, TEXT("step 1 Fill Face")) > 0); }
		}
		{
			UPCGDynMeshPlanarCutSettings* Cut = MakeCut();
			Cut->Options.bFillHoles = bFill;
			const FReport Report = Run(StarBuilder(), { MakeStep(Cut), MakeStep(MoveAndTurn()) }, Options);
			TestTrue(FString::Printf(TEXT("%s: Star -> Planar Cut -> Transform: Selection Outputs still match (%s)"), Variant, *Report.Summary()), Report.Matches());
			TestTrue(FString::Printf(TEXT("%s: Cut still selects edges after the Transform"), Variant), SelectedOnEverySeed(Report, TEXT("step 1 Cut Edge")) > 0);
		}
	}
	{
		// Used downstream: extrude the cap the cut filled, then transform.
		const FReport Report = Run(StarBuilder(), { MakeStep(MakeCut()), FromSelectorOutput(NewObject<UPCGDynMeshExtrudeSettings>(), 0, TEXT("Fill")),
			MakeStep(MoveAndTurn()) }, Options);
		TestFalse(TEXT("Planar Cut -> Extrude [Fill]: produced a mesh"), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Planar Cut -> Extrude [Fill] -> Transform: as a Builder = realised first (%s)"), *Report.Summary()), Report.Matches());
	}
	{
		const FReport Report = Run(StarBuilder(), { MakeStep(MakeCut()), FromSelectorOutput(NewObject<UPCGBevelEdgesSettings>(), 0, TEXT("Cut")) }, Options);
		TestTrue(FString::Printf(TEXT("Star -> Planar Cut -> Bevel Edges [Cut]: as a Builder = realised first (%s)"), *Report.Summary()), Report.Matches());
	}
	for (const bool bFill : { true, false })
	{
		// What changes for a node that is unticked from the legacy row: a legacy node keeps snapshot Selectors on the
		// realised mesh, and its Builder path uses the layer, so this compares the old Selectors with the new ones.
		UPCGDynMeshPlanarCutSettings* Legacy = MakeCut();
		Legacy->Options.bFillHoles = bFill;
		Legacy->bLegacySnapshotSelectors = true;
		const FReport Report = Run(StarBuilder(), { MakeStep(Legacy) }, Options);
		TestTrue(FString::Printf(TEXT("Fill Holes %s: layer Selectors select what the snapshot Selectors did (%s)"), bFill ? TEXT("on") : TEXT("off"),
			*Report.Summary()), Report.Matches());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityBooleanOutputsTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.Boolean", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityBooleanOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Operand = OperandBox();
	if (!TestNotNull(TEXT("The operand Builder builds"), Operand)) { return false; }
	FOptions Options;
	Options.CompareSelectorOutputTags = { TEXT("Overlapping"), TEXT("Effected") };
	for (const EGeometryScriptBooleanOperation Operation : { EGeometryScriptBooleanOperation::Union, EGeometryScriptBooleanOperation::Subtract,
		EGeometryScriptBooleanOperation::Intersection })
	{
		const FString Name = StaticEnum<EGeometryScriptBooleanOperation>()->GetNameStringByValue(static_cast<int64>(Operation));
		{
			const TArray<FStep> Steps = { BooleanStep(BooleanWithSelectors(Operation), Operand) };
			if (!TestNotNull(FString::Printf(TEXT("%s: Boolean with Selection Outputs emits a Builder"), *Name), BuildChain(StarBuilder(), Steps))) { continue; }
			const FReport Report = Run(StarBuilder(), Steps, Options);
			TestFalse(FString::Printf(TEXT("%s: produced a mesh"), *Name), Report.BothEmpty());
			TestTrue(FString::Printf(TEXT("%s: Star -> Boolean: Selection Outputs match (%s)"), *Name, *Report.Summary()), Report.Matches());
			TestTrue(FString::Printf(TEXT("%s: Overlapping selects rim edges on every seed"), *Name), SelectedOnEverySeed(Report, TEXT("step 1 Overlapping Edge")) > 0);
			TestTrue(FString::Printf(TEXT("%s: Effected selects faces on every seed"), *Name), SelectedOnEverySeed(Report, TEXT("step 1 Effected Face")) > 0);
		}
		{
			const FReport Report = Run(StarBuilder(), { BooleanStep(BooleanWithSelectors(Operation), Operand), MakeStep(MoveAndTurn()) }, Options);
			TestTrue(FString::Printf(TEXT("%s: Star -> Boolean -> Transform: Selection Outputs still match (%s)"), *Name, *Report.Summary()), Report.Matches());
			TestTrue(FString::Printf(TEXT("%s: Overlapping still selects after the Transform"), *Name), SelectedOnEverySeed(Report, TEXT("step 1 Overlapping Edge")) > 0);
		}
		{
			const FReport Report = Run(StarBuilder(), { BooleanStep(BooleanWithSelectors(Operation), Operand),
				FromSelectorOutput(NewObject<UPCGBevelEdgesSettings>(), 0, TEXT("Overlapping")) }, Options);
			TestTrue(FString::Printf(TEXT("%s: Star -> Boolean -> Bevel Edges [Overlapping]: as a Builder = realised first (%s)"), *Name, *Report.Summary()),
				Report.Matches());
		}
		{
			// Legacy node: snapshot Selectors realised, layer Selectors in the Builder. Old against new.
			UPCGDynMeshBooleanSettings* Legacy = BooleanWithSelectors(Operation);
			Legacy->bLegacySnapshotSelectors = true;
			const FReport Report = Run(StarBuilder(), { BooleanStep(Legacy, Operand) }, Options);
			TestTrue(FString::Printf(TEXT("%s: layer Selectors select what the snapshot Selectors did (%s)"), *Name, *Report.Summary()), Report.Matches());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParitySelectionOutputsContractTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.Contract", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParitySelectionOutputsContractTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	// New nodes: the Selector pin is the bound (gold) type and the Selectors are region-layer Selectors.
	UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
	Cut->bOutputSelectors = true;
	const TArray<FPCGPinProperties> CutPins = Cut->AllOutputPinProperties();
	const FPCGPinProperties* SelectorPin = CutPins.FindByPredicate([](const FPCGPinProperties& Pin)
		{ return Pin.Label == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin; });
	if (TestNotNull(TEXT("Planar Cut has a Selector pin"), SelectorPin))
	{
		TestTrue(TEXT("Planar Cut's Selector pin is the bound Selector type"),
			SelectorPin->AllowedTypes == FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo::AsId());
	}
	const UPCGUtilsDynMeshBuilderFactoryData* WithAuto = BuildChain(StarBuilder(), { MakeStep(Cut) });
	const UPCGUtilsDynMeshBuilderFactoryData* WithAutoAgain = BuildChain(StarBuilder(), { MakeStep(Cut) });
	UPCGDynMeshPlanarCutSettings* OtherCut = DuplicateObject(Cut, GetTransientPackage());
	const UPCGUtilsDynMeshBuilderFactoryData* OtherNode = BuildChain(StarBuilder(), { MakeStep(OtherCut) });
	Cut->SelectionLayerName = TEXT("MyCut");
	const UPCGUtilsDynMeshBuilderFactoryData* Named = BuildChain(StarBuilder(), { MakeStep(Cut) });
	if (TestNotNull(TEXT("Chains build"), WithAuto) && TestNotNull(TEXT("Chains build"), OtherNode) && TestNotNull(TEXT("Chains build"), Named))
	{
		const uint32 Base = WithAuto->GetOrComputeCrc(true).GetValue();
		TestEqual(TEXT("An unchanged rebuild has the same full CRC"), WithAutoAgain->GetOrComputeCrc(true).GetValue(), Base);
		TestNotEqual(TEXT("Another Planar Cut node writes another layer: different full CRC"), OtherNode->GetOrComputeCrc(true).GetValue(), Base);
		TestNotEqual(TEXT("Naming the layer changes the full CRC"), Named->GetOrComputeCrc(true).GetValue(), Base);
	}
	TestEqual(TEXT("Selection Layer Name is used when set"), Cut->GetSelectionLayerName(), FName(TEXT("MyCut")));
	TestTrue(TEXT("The automatic name is per node"), OtherCut->GetSelectionLayerName() != Cut->GetSelectionLayerName() &&
		OtherCut->GetSelectionLayerName().ToString().StartsWith(TEXT("PCGUtils.PlanarCut.")));

	// Legacy (saved before 2026-12-07 with Output Selectors on): snapshot Selectors on DynMeshes, plain Selector pin.
	UPCGDynMeshBooleanSettings* Legacy = BooleanWithSelectors(EGeometryScriptBooleanOperation::Union);
	Legacy->bLegacySnapshotSelectors = true;
	const TArray<FPCGPinProperties> LegacyPins = Legacy->AllOutputPinProperties();
	const FPCGPinProperties* LegacyPin = LegacyPins.FindByPredicate([](const FPCGPinProperties& Pin)
		{ return Pin.Label == PCGUtilsDynMeshSelectionFactoryConstants::OutputPin; });
	if (TestNotNull(TEXT("Legacy Boolean has a Selector pin"), LegacyPin))
	{
		TestTrue(TEXT("Legacy Boolean's Selector pin keeps the plain Selector type"),
			LegacyPin->AllowedTypes == FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId());
	}
	// Legacy nodes still accept Builders and give them the layer Selectors, which match the realised layer Selectors.
	const UPCGUtilsDynMeshBuilderFactoryData* Operand = OperandBox();
	TestNotNull(TEXT("A legacy Boolean with Selection Outputs accepts Builders"), BuildChain(StarBuilder(), { BooleanStep(Legacy, Operand) }));
	return true;
}

// Select | Bind and bound compositors in Builder chains (2026-12-07). A bound Selector selects exactly what its rule
// does, so a chain wired with Selectors bound to the leaf Builder must (1) still give the same mesh as the realised
// wiring and (2) give the same mesh as the same chain wired with the plain rules.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityBoundSelectorsTest,
	"PCGUtils.DynMesh.BuilderParity.BoundSelectors", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityBoundSelectorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Star = StarBuilder();
	const UPCGData* Targets[] = { Star };
	for (const FDeleteVariant& Variant : DeleteVariants())
	{
		const UPCGDynMeshNormalSelectionFactoryData* Up = ByNormal(FVector::UpVector, 0.9);
		const UPCGDynMeshNormalSelectionFactoryData* DeleteRule = Variant.Make();
		// Bind on the Builder, and a bound NOT (a compositor with a bound input) for the Extrude.
		const UPCGUtilsDynMeshSelectionFactoryData* BoundUp = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, Up, Targets, TEXT("Bind"));
		const UPCGUtilsDynMeshSelectionFactoryData* BoundDelete = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, DeleteRule, Targets, TEXT("Bind"));
		UPCGDynMeshSelectionFactoryGroupData* NotOfBound = Not(BoundDelete);
		const UPCGUtilsDynMeshSelectionFactoryData* BoundNot = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, NotOfBound, Targets, TEXT("NOT"));

		auto Chain = [](const UPCGUtilsDynMeshSelectionFactoryData* BevelSelector, const UPCGUtilsDynMeshSelectionFactoryData* DeleteSelector,
			const UPCGUtilsDynMeshSelectionFactoryData* ExtrudeSelector)
		{
			return TArray<FStep>{
				MakeStep(NewObject<UPCGBevelEdgesSettings>(), BevelSelector),
				MakeStep(NewObject<UPCGDeleteDynamicMeshSelectionSettings>(), DeleteSelector),
				MakeStep(NewObject<UPCGDynMeshExtrudeSettings>(), ExtrudeSelector) };
		};
		const FReport Bound = Run(Star, Chain(BoundUp, BoundDelete, BoundNot));
		const FReport Rules = Run(Star, Chain(Up, DeleteRule, Not(DeleteRule)));
		TestFalse(FString::Printf(TEXT("Bound chain (%s) produced a mesh"), Variant.Name), Bound.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Bevel [bound up] -> Delete [bound %s] -> Extrude [bound NOT]: as a Builder = realised first (%s)"),
			Variant.Name, *Bound.Summary()), Bound.Matches());
		if (TestEqual(FString::Printf(TEXT("Bound and rule chains (%s) ran the same seeds"), Variant.Name), Bound.Seeds.Num(), Rules.Seeds.Num()))
		{
			for (int32 Seed = 0; Seed < Bound.Seeds.Num(); ++Seed)
			{
				TestEqual(FString::Printf(TEXT("Seed %d (%s): the bound chain gives the rule chain's triangle count"), Seed, Variant.Name),
					Bound.Seeds[Seed].BuilderTriangles, Rules.Seeds[Seed].BuilderTriangles);
				TestEqual(FString::Printf(TEXT("Seed %d (%s): realised, too"), Seed, Variant.Name),
					Bound.Seeds[Seed].ImmediateTriangles, Rules.Seeds[Seed].ImmediateTriangles);
			}
		}
	}
	return true;
}

#endif
