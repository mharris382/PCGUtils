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
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshSelectionFactoryGroup.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Elements/Topology/PCGDynMeshPlanarCut.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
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

	FStep MakeStep(UPCGUtilsDynMeshProcessBaseSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr,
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
	FEnumProperty* SpaceProperty(const UPCGUtilsDynMeshProcessBaseSettings* Settings)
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

#endif

