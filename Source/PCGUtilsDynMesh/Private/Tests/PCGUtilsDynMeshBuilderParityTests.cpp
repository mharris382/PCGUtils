// Copyright Max Harris

// Builder parity: a chain of process nodes realised at the end must give the same mesh as realising first and running
// the same nodes on the mesh. Written for the designer's 2026-12-05 report ("PCGUtils Selector and Builder Overhaul",
// "Builder selection still broken"): Star -> Bevel Edges [By Normal] -> Delete Selection [By Normal] deleted a
// different set as a Builder than on the realised mesh.

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/Attributes/PCGMaterial.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/PCGUtilsDynMeshOperandProcessBase.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGDynMeshPolyGroupEdgesSelection.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"
#include "Elements/Topology/PCGDynMeshBoolean.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshInset.h"
#include "Curves/CurveFloat.h"
#include "Elements/Topology/PCGDynMeshMirror.h"
#include "Elements/Topology/PCGDynMeshPlanarCut.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"
#include "UObject/UObjectIterator.h"
#include "Components/SceneComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Conversion/PCGDynMeshToPoints.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Deform/PCGDynMeshApplyPointsByVertexID.h"
#include "GameFramework/Actor.h"
#include "Metadata/PCGMetadata.h"
#include "Misc/ScopeExit.h"
#include "PCGComponent.h"
#include "PCGPin.h"
#include "Tests/AutomationCommon.h"
#include "UDynamicMesh.h"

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
		EPCGUtilsComparison Compare = EPCGUtilsComparison::EqualOrGreater, bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = Direction;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = Compare;
		Factory->Comparison.DotConstant = Dot;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	/**
	 * The complement of a By Normal selector without Select | NOT (which moved to PCGUtilsSelectors on 2026-12-09, out of
	 * this module's reach): the same rule with Invert flipped. Invert is the complement in the consumer's domain, as
	 * NOT is (PCGUtils.DynMesh.SelectorSemantics.LogicTruthTables checks NOT(!A) == A).
	 */
	UPCGDynMeshNormalSelectionFactoryData* Inverted(const UPCGDynMeshNormalSelectionFactoryData* Rule)
	{
		UPCGDynMeshNormalSelectionFactoryData* Copy = DuplicateObject(Rule, GetTransientPackage());
		Copy->bInvertSelection = !Rule->bInvertSelection;
		return Copy;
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
			{ TEXT("not facing up (dot < 0.9)"), [] { return ByNormal(FVector::UpVector, 0.9, EPCGUtilsComparison::StrictlySmaller); } },
			{ TEXT("facing up (dot >= 0.9), inverted"), [] { return ByNormal(FVector::UpVector, 0.9, EPCGUtilsComparison::EqualOrGreater, true); } },
			{ TEXT("facing up (dot >= 0.5), inverted"), [] { return ByNormal(FVector::UpVector, 0.5, EPCGUtilsComparison::EqualOrGreater, true); } },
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

	/**
	 * The same tie order can also decide where a constrained collapse gets stuck: with the Star's per-column PolyGroups
	 * (2026-12-07) one turned seed of Realize Selection -> Decimate stops one collapse apart (26 vs 25 triangles).
	 * Accepted only for Decimate, only when each seed's triangle counts are within one collapse (2 triangles).
	 */
	bool WithinOneCollapse(const FReport& Report)
	{
		for (const FSeedResult& Seed : Report.Seeds)
		{
			if (FMath::Abs(Seed.BuilderTriangles - Seed.ImmediateTriangles) > 2) { return false; }
			for (const FString& Difference : Seed.Differences)
			{
				if (!Difference.Contains(TEXT("have no equal triangle")) && !Difference.Contains(TEXT("Result selects")) &&
					!Difference.Contains(TEXT("count")) && !Difference.Contains(TEXT("open edges")))
				{
					return false;
				}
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
			if (EndsInOrderSensitiveNode(Steps) && (OnlyTriangleChoiceDiffers(Report) || WithinOneCollapse(Report)))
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

// PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDeleteExtrude and .BoundSelectors use Select | NOT, which moved to
// PCGUtilsSelectors on 2026-12-09; they live in PCGUtilsSelectors/Private/Tests/PCGUtilsSelectorsDynMeshBuilderParityTests.cpp.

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
	UPCGDynMeshNormalSelectionFactoryData* DeleteSelector = ByNormal(FVector::UpVector, 0.9, EPCGUtilsComparison::EqualOrGreater, true);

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
					: Variant == 1 ? MakeStep(MakeNode(SecondClass), ByNormal(FVector::UpVector, 0.9, EPCGUtilsComparison::EqualOrGreater, true))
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

// Named Selection Outputs (2026-12-08): every output of Boolean and Planar Cut on its own pin, as a Builder = realised
// first, also after a later Transform and when a later node uses it as its Selector.
namespace PCGUtilsDynMeshBuilderParityTests
{
	/** Enables every declared output and tags each with its ID, so the harness can find it on its pin. */
	void EnableAllNamedOutputs(UPCGUtilsDynMeshProcessBaseSettings* Settings)
	{
		TArray<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared;
		Settings->GetSelectorOutputs(Declared);
		for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Declared)
		{
			FPCGUtilsDynMeshSelectorOutputSettings* Mutable = const_cast<FPCGUtilsDynMeshSelectorOutputSettings*>(Output.Settings);
			Mutable->bEnabled = true;
			Mutable->Tag = Output.Id;
		}
	}

	FStep FromNamedOutput(UPCGSettings* Settings, int32 Step, FName Pin, const TCHAR* Tag)
	{
		FStep Result = MakeStep(Settings, nullptr, Step);
		Result.SelectorSourcePin = Pin;
		Result.SelectorSourceTag = Tag;
		return Result;
	}

	/** Runs Steps once per enabled output of Node (Steps[NodeStep]), comparing that output's pin. */
	template<typename TestT>
	void CheckEveryNamedOutput(TestT& Test, const FString& Name, UPCGUtilsDynMeshProcessBaseSettings* Node, const TArray<FStep>& Steps,
		TConstArrayView<const TCHAR*> MustSelect, const TCHAR* MustSelectDomain = nullptr)
	{
		for (const FPCGUtilsDynMeshSelectorOutputDeclaration& Output : Node->GetEnabledSelectorOutputs())
		{
			FOptions Options;
			Options.SelectorOutputPin = Output.PinLabel;
			Options.CompareSelectorOutputTags = { Output.Id.ToString() };
			const FReport Report = Run(StarBuilder(), Steps, Options);
			Test.TestFalse(FString::Printf(TEXT("%s [%s]: produced a mesh"), *Name, *Output.PinLabel.ToString()), Report.BothEmpty());
			Test.TestTrue(FString::Printf(TEXT("%s [%s]: as a Builder = realised first (%s)"), *Name, *Output.PinLabel.ToString(), *Report.Summary()), Report.Matches());
			if (MustSelect.Contains(Output.Id.ToString()))
			{
				const FString Domain = Output.GetElementType() == UE::Geometry::EGeometryElementType::Edge ? TEXT("Edge") : TEXT("Face");
				Test.TestTrue(FString::Printf(TEXT("%s [%s]: selects on every seed"), *Name, *Output.PinLabel.ToString()),
					SelectedOnEverySeed(Report, FString::Printf(TEXT("step 1 %s %s"), *Output.Id.ToString(), *Domain)) > 0);
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityNamedBooleanOutputsTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.NamedBoolean", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityNamedBooleanOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Operand = OperandBox();
	if (!TestNotNull(TEXT("The operand Builder builds"), Operand)) { return false; }
	for (const EGeometryScriptBooleanOperation Operation : { EGeometryScriptBooleanOperation::Union, EGeometryScriptBooleanOperation::Subtract,
		EGeometryScriptBooleanOperation::NewPolyGroupInside })
	{
		const FString Name = StaticEnum<EGeometryScriptBooleanOperation>()->GetNameStringByValue(static_cast<int64>(Operation));
		UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>();
		Boolean->BooleanOperation = Operation;
		EnableAllNamedOutputs(Boolean);
		const bool bNewGroups = Operation == EGeometryScriptBooleanOperation::NewPolyGroupInside;
		const TArray<const TCHAR*> MustSelect = bNewGroups ? TArray<const TCHAR*>{ TEXT("Overlapping"), TEXT("NewGroups"), TEXT("InAFaces") }
			: TArray<const TCHAR*>{ TEXT("Overlapping"), TEXT("Effected"), TEXT("InAFaces"), TEXT("InBFaces"), TEXT("Seam") };
		if (!TestNotNull(FString::Printf(TEXT("%s: Boolean with every named output emits a Builder"), *Name), BuildChain(StarBuilder(), { BooleanStep(Boolean, Operand) }))) { continue; }
		CheckEveryNamedOutput(*this, FString::Printf(TEXT("Star -> Boolean %s"), *Name), Boolean, { BooleanStep(Boolean, Operand) }, MustSelect);
		CheckEveryNamedOutput(*this, FString::Printf(TEXT("Star -> Boolean %s -> Transform"), *Name), Boolean, { BooleanStep(Boolean, Operand), MakeStep(MoveAndTurn()) }, MustSelect);
		if (!bNewGroups)
		{
			const FReport Bevel = Run(StarBuilder(), { BooleanStep(Boolean, Operand), FromNamedOutput(NewObject<UPCGBevelEdgesSettings>(), 0, TEXT("Seam"), TEXT("Seam")) });
			TestTrue(FString::Printf(TEXT("%s: Star -> Boolean -> Bevel Edges [Seam pin]: as a Builder = realised first (%s)"), *Name, *Bevel.Summary()), Bevel.Matches());
			const FReport Extrude = Run(StarBuilder(), { BooleanStep(Boolean, Operand), FromNamedOutput(NewObject<UPCGDynMeshExtrudeSettings>(), 0, TEXT("InB Faces"), TEXT("InBFaces")),
				MakeStep(MoveAndTurn()) });
			TestTrue(FString::Printf(TEXT("%s: Star -> Boolean -> Extrude [InB Faces pin] -> Transform: as a Builder = realised first (%s)"), *Name, *Extrude.Summary()), Extrude.Matches());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityNamedPlanarCutOutputsTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.NamedPlanarCut", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityNamedPlanarCutOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	for (const bool bFill : { true, false })
	{
		UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
		Cut->TransformMode = EPCGUtilsPlaneTransformMode::BoundsRelative;
		Cut->Options.bFillHoles = bFill;
		EnableAllNamedOutputs(Cut);
		const FString Name = bFill ? TEXT("Star -> Planar Cut (Fill Holes on)") : TEXT("Star -> Planar Cut (Fill Holes off)");
		TestEqual(FString::Printf(TEXT("%s: Fill has a pin only with Fill Holes on"), *Name), Cut->GetEnabledSelectorOutputs().Num(), bFill ? 3 : 2);
		const TArray<const TCHAR*> MustSelect = bFill ? TArray<const TCHAR*>{ TEXT("Cut"), TEXT("Fill"), TEXT("KeptFaces") } : TArray<const TCHAR*>{ TEXT("Cut"), TEXT("KeptFaces") };
		CheckEveryNamedOutput(*this, Name, Cut, { MakeStep(Cut) }, MustSelect);
		CheckEveryNamedOutput(*this, Name + TEXT(" -> Transform"), Cut, { MakeStep(Cut), MakeStep(MoveAndTurn()) }, MustSelect);
		const FReport Bevel = Run(StarBuilder(), { MakeStep(Cut), FromNamedOutput(NewObject<UPCGBevelEdgesSettings>(), 0, TEXT("Cut"), TEXT("Cut")) });
		TestTrue(FString::Printf(TEXT("%s -> Bevel Edges [Cut pin]: as a Builder = realised first (%s)"), *Name, *Bevel.Summary()), Bevel.Matches());
	}
	return true;
}

// Cache identity: a Builder chain's full CRC changes with each output toggle, each tag and the layer name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityNamedOutputsCrcTest,
	"PCGUtils.DynMesh.BuilderParity.SelectionOutputs.NamedCrc", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityNamedOutputsCrcTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Operand = OperandBox();
	UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>();
	Boolean->BooleanOperation = EGeometryScriptBooleanOperation::Subtract;
	auto Crc = [&]() -> uint32
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(StarBuilder(), { BooleanStep(Boolean, Operand) });
		return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0;
	};
	const uint32 None = Crc();
	TestEqual(TEXT("An unchanged rebuild has the same CRC"), Crc(), None);
	Boolean->OverlappingOutput.bEnabled = true;
	const uint32 Overlapping = Crc();
	TestNotEqual(TEXT("Enabling Overlapping changes the CRC"), Overlapping, None);
	Boolean->SeamOutput.bEnabled = true;
	const uint32 WithSeam = Crc();
	TestNotEqual(TEXT("Enabling Seam as well changes the CRC"), WithSeam, Overlapping);
	Boolean->SeamOutput.Tag = TEXT("MySeam");
	const uint32 Tagged = Crc();
	TestNotEqual(TEXT("Tagging Seam changes the CRC"), Tagged, WithSeam);
	Boolean->SelectionLayerName = TEXT("MyLayer");
	const uint32 Named = Crc();
	TestNotEqual(TEXT("Naming the layer changes the CRC"), Named, Tagged);
	Boolean->bIncludeAdjacentVertices = true;
	TestNotEqual(TEXT("Include Adjacent Vertices (a rule option) changes the CRC"), Crc(), Named);
	UPCGDynMeshBooleanSettings* OtherNode = DuplicateObject(Boolean, GetTransientPackage());
	Boolean->SelectionLayerName = NAME_None;
	OtherNode->SelectionLayerName = NAME_None;
	const uint32 Auto = Crc();
	const UPCGUtilsDynMeshBuilderFactoryData* OtherChain = BuildChain(StarBuilder(), { BooleanStep(OtherNode, Operand) });
	if (TestNotNull(TEXT("Other node's chain builds"), OtherChain))
	{
		TestNotEqual(TEXT("Another node writes another automatic layer: different CRC"), OtherChain->GetOrComputeCrc(true).GetValue(), Auto);
	}
	return true;
}

// Select | PolyGroup Edges in Builder chains (2026-12-07): the groups a Builder chain builds are the realised mesh's
// groups, so bevelling the quad edges matches; also bound to the leaf, and after an Extrude whose new side strips
// keep their own groups (Output Result Selector on, so the result layer is written without merging default groups).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityPolyGroupEdgesTest,
	"PCGUtils.DynMesh.BuilderParity.PolyGroupEdges", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityPolyGroupEdgesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Star = StarBuilder();
	const UPCGData* Targets[] = { Star };
	const UPCGDynMeshPolyGroupEdgesSelectionFactoryData* Edges = NewObject<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>();
	const UPCGUtilsDynMeshSelectionFactoryData* BoundEdges = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, Edges, Targets, TEXT("Bind"));

	{
		const FReport Report = Run(Star, { MakeStep(NewObject<UPCGBevelEdgesSettings>(), Edges) });
		TestFalse(TEXT("Star -> Bevel [PolyGroup Edges] produced a mesh"), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Bevel [PolyGroup Edges]: as a Builder = realised first (%s)"), *Report.Summary()), Report.Matches());
	}
	{
		const FReport Bound = Run(Star, { MakeStep(NewObject<UPCGBevelEdgesSettings>(), BoundEdges) });
		const FReport Rule = Run(Star, { MakeStep(NewObject<UPCGBevelEdgesSettings>(), Edges) });
		TestTrue(FString::Printf(TEXT("Star -> Bevel [bound PolyGroup Edges]: as a Builder = realised first (%s)"), *Bound.Summary()), Bound.Matches());
		if (TestEqual(TEXT("Bound and rule chains ran the same seeds"), Bound.Seeds.Num(), Rule.Seeds.Num()))
		{
			for (int32 Seed = 0; Seed < Bound.Seeds.Num(); ++Seed)
			{
				TestEqual(FString::Printf(TEXT("Seed %d: the bound Selector bevels what the rule bevels"), Seed), Bound.Seeds[Seed].BuilderTriangles, Rule.Seeds[Seed].BuilderTriangles);
			}
		}
	}
	{
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		Extrude->bOutputResultSelector = true;
		Extrude->ResultRegion = EPCGUtilsDynMeshFaceRegionResult::Border;
		const FReport Report = Run(Star, {
			MakeStep(Extrude, ByNormal(FVector::UpVector, 0.9)),
			MakeStep(NewObject<UPCGBevelEdgesSettings>(), Edges) });
		TestFalse(TEXT("Star -> Extrude [up] -> Bevel [PolyGroup Edges] produced a mesh"), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Extrude [up] -> Bevel [PolyGroup Edges]: as a Builder = realised first (%s)"), *Report.Summary()), Report.Matches());
	}
	{
		// The border of the extrude's result region, read from its named layer: the cap's rim in both runs.
		UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
		Extrude->bOutputResultSelector = true;
		Extrude->ResultPolygroupName = TEXT("ParityCap");
		UPCGDynMeshPolyGroupEdgesSelectionFactoryData* CapRim = NewObject<UPCGDynMeshPolyGroupEdgesSelectionFactoryData>();
		CapRim->GroupLayerName = TEXT("ParityCap");
		CapRim->Filter = EPCGUtilsDynMeshPolyGroupEdgeFilter::BetweenGroups;
		CapRim->GroupA = 0;
		CapRim->GroupB = 1;
		const FReport Report = Run(Star, {
			MakeStep(Extrude, ByNormal(FVector::UpVector, 0.9)),
			MakeStep(NewObject<UPCGBevelEdgesSettings>(), CapRim) });
		TestFalse(TEXT("Star -> Extrude -> Bevel [cap rim from the result layer] produced a mesh"), Report.BothEmpty());
		TestTrue(FString::Printf(TEXT("Star -> Extrude -> Bevel [cap rim from the result layer]: as a Builder = realised first (%s)"), *Report.Summary()), Report.Matches());
	}
	return true;
}


// ─────────────────────────────────────────────────────────────────────────────
// Realize without points, Builder points round trip (2026-12-08)
// ─────────────────────────────────────────────────────────────────────────────

namespace PCGUtilsDynMeshBuilderNoSeedsTests
{
	using namespace PCGUtilsDynMeshBuilderParity;
	using namespace UE::Geometry;

	/** Moved, turned on every axis and uniformly scaled: World placement is then exact (see CoordinateSpaces.md D52). */
	const FTransform ActorTransform(FRotator(17.0, 63.0, -21.0), FVector(240.0, -130.0, 75.0), FVector(1.5));

	AActor* SpawnActorAt(UWorld* World, const FTransform& Transform)
	{
		AActor* Result = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Result);
		Result->SetRootComponent(Root);
		Root->RegisterComponent();
		Result->SetActorTransform(Transform);
		return Result;
	}

	/** A 200 x 100 x 50 Box with its default fitting (Uniform Scale To Fit) and its pivot at the base. */
	const UPCGUtilsDynMeshBuilderFactoryData* BoxBuilder(const FVector& Offset = FVector::ZeroVector)
	{
		UPCGBoxBuilderSettings* Box = NewObject<UPCGBoxBuilderSettings>();
		Box->DimensionX = 200.0f;
		Box->DimensionY = 100.0f;
		Box->DimensionZ = 50.0f;
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Base;
		Box->Fitting.LocalTransform.SetTranslation(Offset);
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(Box->CreateFactory(nullptr));
	}

	FPCGTaggedData OnPin(const UPCGData* Data, FName Pin, const TCHAR* Tag = nullptr)
	{
		FPCGTaggedData Tagged;
		Tagged.Data = Data;
		Tagged.Pin = Pin;
		if (Tag) { Tagged.Tags.Add(Tag); }
		return Tagged;
	}

	const FDynamicMesh3* MeshGeometry(const UPCGData* Data)
	{
		const UPCGDynamicMeshData* Mesh = Cast<UPCGDynamicMeshData>(Data);
		return Mesh && Mesh->GetDynamicMesh() ? Mesh->GetDynamicMesh()->GetMeshPtr() : nullptr;
	}

	/** The node's own input pins in order, without the override and dependency pins PCG adds. */
	FString PinLabels(const UPCGSettings* Settings)
	{
		TArray<FString> Labels;
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
		{
			// PCG appends the Overrides pin, then one pin per overridable setting, after the node's own pins.
			if (Pin.Label == PCGPinConstants::DefaultParamsLabel) { break; }
			if (Pin.Label != PCGPinConstants::DefaultExecutionDependencyLabel && Pin.Label != PCGPinConstants::DefaultDependencyOnlyLabel)
			{
				Labels.Add(Pin.Label.ToString());
			}
		}
		return FString::Join(Labels, TEXT(", "));
	}

	FString JoinLabels(std::initializer_list<FName> Labels)
	{
		TArray<FString> Strings;
		for (const FName Label : Labels) { Strings.Add(Label.ToString()); }
		return FString::Join(Strings, TEXT(", "));
	}

	/** Every vertex of A at the same ID in B, at the same position. */
	bool SameVerticesByID(const FDynamicMesh3& A, const FDynamicMesh3& B, double Tolerance, FString& OutFirst)
	{
		if (A.MaxVertexID() != B.MaxVertexID() || A.VertexCount() != B.VertexCount())
		{
			OutFirst = FString::Printf(TEXT("vertex count %d vs %d"), A.VertexCount(), B.VertexCount());
			return false;
		}
		for (const int32 VertexID : A.VertexIndicesItr())
		{
			if (!B.IsVertex(VertexID) || !A.GetVertex(VertexID).Equals(B.GetVertex(VertexID), Tolerance))
			{
				OutFirst = FString::Printf(TEXT("vertex %d: %s vs %s"), VertexID, *FVector(A.GetVertex(VertexID)).ToString(),
					B.IsVertex(VertexID) ? *FVector(B.GetVertex(VertexID)).ToString() : TEXT("missing"));
				return false;
			}
		}
		return true;
	}

	/** One named element attribute, point by point, in order. */
	template<typename T>
	bool SameAttribute(const UPCGBasePointData& A, const UPCGBasePointData& B, FName Name, FString& OutFirst)
	{
		const FPCGAttributeIdentifier Identifier(Name, PCGMetadataDomainID::Elements);
		const FPCGMetadataAttribute<T>* AttributeA = A.ConstMetadata()->GetConstTypedAttribute<T>(Identifier);
		const FPCGMetadataAttribute<T>* AttributeB = B.ConstMetadata()->GetConstTypedAttribute<T>(Identifier);
		if (!AttributeA || !AttributeB)
		{
			OutFirst = FString::Printf(TEXT("attribute %s missing on %s"), *Name.ToString(), AttributeA ? TEXT("the realised mesh's points") : TEXT("the Builder's points"));
			return false;
		}
		const auto EntriesA = A.GetConstMetadataEntryValueRange();
		const auto EntriesB = B.GetConstMetadataEntryValueRange();
		for (int32 Index = 0; Index < A.GetNumPoints(); ++Index)
		{
			if (!(AttributeA->GetValueFromItemKey(EntriesA[Index]) == AttributeB->GetValueFromItemKey(EntriesB[Index])))
			{
				OutFirst = FString::Printf(TEXT("attribute %s differs at point %d"), *Name.ToString(), Index);
				return false;
			}
		}
		return true;
	}

	/** Count, transforms, colours and every attribute the settings write, point by point, in order. */
	bool SamePoints(const UPCGBasePointData* A, const UPCGBasePointData* B, const UPCGDynMeshToPointsSettings& Settings, FString& OutFirst)
	{
		if (!A || !B) { OutFirst = TEXT("a run produced no points"); return false; }
		if (A->GetNumPoints() != B->GetNumPoints()) { OutFirst = FString::Printf(TEXT("%d vs %d points"), A->GetNumPoints(), B->GetNumPoints()); return false; }
		const auto TransformsA = A->GetConstTransformValueRange();
		const auto TransformsB = B->GetConstTransformValueRange();
		const auto ColorsA = A->GetConstColorValueRange();
		const auto ColorsB = B->GetConstColorValueRange();
		for (int32 Index = 0; Index < A->GetNumPoints(); ++Index)
		{
			if (!TransformsA[Index].Equals(TransformsB[Index], 1.e-4)) { OutFirst = FString::Printf(TEXT("transform differs at point %d"), Index); return false; }
			if (!ColorsA[Index].Equals(ColorsB[Index], 1.e-5)) { OutFirst = FString::Printf(TEXT("colour differs at point %d"), Index); return false; }
		}
		const bool bTriangles = Settings.Mode == EPCGDynMeshToPointsMode::Triangles;
		return SameAttribute<int32>(*A, *B, bTriangles ? Settings.TriangleIdAttribute : Settings.VertexIndexAttribute, OutFirst)
			&& SameAttribute<bool>(*A, *B, Settings.IsBoundaryAttribute, OutFirst)
			&& SameAttribute<int32>(*A, *B, Settings.MaterialIDAttribute, OutFirst)
			&& SameAttribute<FSoftObjectPath>(*A, *B, Settings.MaterialAssignmentAttribute, OutFirst)
			&& SameAttribute<FVector2D>(*A, *B, Settings.UVChannelAttributes[0].AttributeName, OutFirst);
	}

	const UPCGBasePointData* FirstPoints(const FPCGDataCollection& Output, TSet<FString>* OutTags = nullptr)
	{
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Tagged.Data))
			{
				if (OutTags) { *OutTags = Tagged.Tags; }
				return Points;
			}
		}
		return nullptr;
	}

	const UPCGUtilsDynMeshBuilderFactoryData* FirstBuilder(const FPCGDataCollection& Output, TSet<FString>* OutTags = nullptr)
	{
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			if (const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Tagged.Data))
			{
				if (OutTags) { *OutTags = Tagged.Tags; }
				return Builder;
			}
		}
		return nullptr;
	}

	/** A chain whose topology, positions and IDs are not just the leaf's: Star -> Bevel Edges [up]. */
	const UPCGUtilsDynMeshBuilderFactoryData* StarBevelChain(UPCGComponent* Source)
	{
		UPCGStarBuilderSettings* Star = NewObject<UPCGStarBuilderSettings>();
		UPCGDynMeshNormalSelectionFactoryData* Up = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Up->ReferenceDirection = FVector::UpVector;
		Up->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Up->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Up->Comparison.DotConstant = 0.9;
		FStep Bevel;
		Bevel.Settings = NewObject<UPCGBevelEdgesSettings>();
		Bevel.Selector = Up;
		return BuildChain(Cast<UPCGUtilsDynMeshBuilderFactoryData>(Star->CreateFactory(nullptr)), { Bevel }, nullptr, Source);
	}

	/** The points with every one moved by its own offset and turned, as an edit a user might make. */
	UPCGBasePointData* EditedPoints(const UPCGBasePointData& Points)
	{
		UPCGBasePointData* Edited = CastChecked<UPCGBasePointData>(StaticDuplicateObject(&Points, GetTransientPackage()));
		TPCGValueRange<FTransform> Transforms = Edited->GetTransformValueRange();
		for (int32 Index = 0; Index < Edited->GetNumPoints(); ++Index)
		{
			FTransform& Transform = Transforms[Index];
			Transform.AddToTranslation(FVector(3.0 * (Index % 5), -2.0 * (Index % 3), 10.0 + Index));
			Transform.SetRotation(FQuat(FRotator(5.0 * (Index % 4), 11.0, 0.0)) * Transform.GetRotation());
		}
		return Edited;
	}

	UPCGPointArrayData* SeedPoints(const TArray<FTransform>& Seeds)
	{
		UPCGPointArrayData* SeedData = NewObject<UPCGPointArrayData>();
		SeedData->SetNumPoints(Seeds.Num(), false);
		SeedData->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPointValueRanges Ranges(SeedData, false);
		for (int32 Index = 0; Index < Seeds.Num(); ++Index)
		{
			FPCGPoint Point{};
			Point.Transform = Seeds[Index];
			Point.SetLocalBounds(FBox(FVector(-50.0), FVector(50.0)));
			Ranges.SetFromPoint(Index, Point);
		}
		return SeedData;
	}

	FString SpaceName(EPCGUtilsDynMeshBuilderSpace Space) { return Space == EPCGUtilsDynMeshBuilderSpace::World ? TEXT("World") : TEXT("Actor Local"); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRealizeBuildersNoSeedsTest,
	"PCGUtils.DynMesh.RealizeBuilders.NoSeeds", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsRealizeBuildersNoSeedsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderNoSeedsTests;
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Editor)) { return false; }
	ON_SCOPE_EXIT { World.DestroyTestWorld(true); };
	AActor* Owner = SpawnActorAt(World.GetTestWorld(), ActorTransform);
	UPCGComponent* Source = NewObject<UPCGComponent>(Owner);

	// Existing graphs: the default (what an asset saved without the setting loads as) is Seed Points, with its pins.
	UPCGDynMeshRealizeBuildersSettings* Settings = NewObject<UPCGDynMeshRealizeBuildersSettings>();
	TestEqual(TEXT("Mode defaults to Seed Points"), Settings->Mode, EPCGUtilsDynMeshRealizeBuildersMode::SeedPoints);
	TestEqual(TEXT("Seed Points pins: Seeds, Builders"), PinLabels(Settings),
		JoinLabels({ PCGDynMeshRealizeBuildersConstants::SeedsPin, PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin }));
	TestTrue(TEXT("Seed Points has no subtitle"), Settings->GetAdditionalTitleInformation().IsEmpty());
	Settings->Mode = EPCGUtilsDynMeshRealizeBuildersMode::NoSeeds;
	TestEqual(TEXT("No Seeds pins: Builders only"), PinLabels(Settings),
		JoinLabels({ PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin }));
	TestEqual(TEXT("No Seeds subtitle"), Settings->GetAdditionalTitleInformation(), FString(TEXT("No Seeds")));
	TestTrue(TEXT("Mode is a structural change (it adds or removes the Seeds pin)"),
		!!(Settings->GetChangeTypeForProperty(GET_MEMBER_NAME_CHECKED(UPCGDynMeshRealizeBuildersSettings, Mode)) & EPCGChangeType::Structural));

	// Placement in each Space, through the node: the authored size (no Uniform fit to anything), the pivot at the base.
	const FBox AuthoredBox(FVector(-100.0, -50.0, 0.0), FVector(100.0, 50.0, 50.0));
	for (const EPCGUtilsDynMeshBuilderSpace Space : { EPCGUtilsDynMeshBuilderSpace::ActorLocal, EPCGUtilsDynMeshBuilderSpace::World })
	{
		Settings->Space = Space;
		const FPCGDataCollection Output = RunNode(Settings, {}, { OnPin(BoxBuilder(), PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin, TEXT("BoxTag")) }, Source);
		if (!TestEqual(SpaceName(Space) + TEXT(": one DynMesh"), Output.TaggedData.Num(), 1)) { continue; }
		const FDynamicMesh3* Mesh = MeshGeometry(Output.TaggedData[0].Data);
		if (!TestNotNull(SpaceName(Space) + TEXT(": the output is a DynMesh"), Mesh)) { continue; }
		TestTrue(SpaceName(Space) + TEXT(": the output keeps the Builder's tags"), Output.TaggedData[0].Tags.Contains(TEXT("BoxTag")));
		FBox Bounds(ForceInit);
		for (const int32 VertexID : Mesh->VertexIndicesItr())
		{
			const FVector Local(Mesh->GetVertex(VertexID));
			// DynMesh data is actor-local: Actor Local's vertices are the Builder's own; World's land at the authored world position.
			Bounds += Space == EPCGUtilsDynMeshBuilderSpace::World ? ActorTransform.TransformPosition(Local) : Local;
		}
		TestTrue(FString::Printf(TEXT("%s: the Box keeps its authored 200 x 100 x 50 size, pivot at the base (got %s)"), *SpaceName(Space), *Bounds.ToString()),
			Bounds.Min.Equals(AuthoredBox.Min, 1.e-3) && Bounds.Max.Equals(AuthoredBox.Max, 1.e-3));
	}
	TestEqual(TEXT("World subtitle"), Settings->GetAdditionalTitleInformation(), FString(TEXT("No Seeds, World")));

	// Output modes with two Builders: Per Seed / Single merge (union of tags); Per Builder / Per Builder Per Seed split.
	Settings->Space = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
	const TArray<FPCGTaggedData> TwoBuilders = {
		OnPin(BoxBuilder(), PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin, TEXT("A")),
		OnPin(BoxBuilder(FVector(0.0, 0.0, 300.0)), PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin, TEXT("B")) };
	for (const EPCGUtilsDynMeshBuilderOutputMode Mode : { EPCGUtilsDynMeshBuilderOutputMode::PerSeed, EPCGUtilsDynMeshBuilderOutputMode::Single,
		EPCGUtilsDynMeshBuilderOutputMode::PerBuilder, EPCGUtilsDynMeshBuilderOutputMode::PerBuilderPerSeed })
	{
		Settings->OutputMode = Mode;
		const FString ModeName = StaticEnum<EPCGUtilsDynMeshBuilderOutputMode>()->GetNameStringByValue(static_cast<int64>(Mode));
		const FPCGDataCollection Output = RunNode(Settings, {}, TwoBuilders, Source);
		const bool bSplit = Mode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilder || Mode == EPCGUtilsDynMeshBuilderOutputMode::PerBuilderPerSeed;
		if (!TestEqual(ModeName + TEXT(": output count"), Output.TaggedData.Num(), bSplit ? 2 : 1)) { continue; }
		if (bSplit)
		{
			TestTrue(ModeName + TEXT(": each output carries its own Builder's tag"),
				Output.TaggedData[0].Tags.Contains(TEXT("A")) && !Output.TaggedData[0].Tags.Contains(TEXT("B")) &&
				Output.TaggedData[1].Tags.Contains(TEXT("B")) && !Output.TaggedData[1].Tags.Contains(TEXT("A")));
			const FDynamicMesh3* Second = MeshGeometry(Output.TaggedData[1].Data);
			TestTrue(ModeName + TEXT(": the second Builder sits at its Local Transform"), Second && FMath::IsNearlyEqual(Second->GetBounds().Min.Z, 300.0, 1.e-3));
		}
		else
		{
			const FDynamicMesh3* Merged = MeshGeometry(Output.TaggedData[0].Data);
			TestTrue(ModeName + TEXT(": one mesh holding both boxes"), Merged && Merged->TriangleCount() == 24);
			TestTrue(ModeName + TEXT(": the merged output carries both tags"), Output.TaggedData[0].Tags.Contains(TEXT("A")) && Output.TaggedData[0].Tags.Contains(TEXT("B")));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityNoSeedsTest,
	"PCGUtils.DynMesh.BuilderParity.NoSeeds", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityNoSeedsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	using namespace PCGUtilsDynMeshBuilderNoSeedsTests;
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Editor)) { return false; }
	ON_SCOPE_EXIT { World.DestroyTestWorld(true); };
	AActor* Owner = SpawnActorAt(World.GetTestWorld(), ActorTransform);
	UPCGComponent* Source = NewObject<UPCGComponent>(Owner);

	for (const EPCGUtilsDynMeshBuilderSpace Space : { EPCGUtilsDynMeshBuilderSpace::ActorLocal, EPCGUtilsDynMeshBuilderSpace::World })
	{
		FOptions Options;
		Options.bNoSeeds = true;
		Options.Space = Space;
		Options.ExecutionSource = Source;
		for (const FDeleteVariant& Variant : DeleteVariants())
		{
			const UPCGDynMeshNormalSelectionFactoryData* DeleteSelector = Variant.Make();
			const FReport Report = Run(StarBuilder(), {
				MakeStep(NewObject<UPCGBevelEdgesSettings>(), ByNormal(FVector::UpVector, 0.9)),
				MakeStep(NewObject<UPCGDeleteDynamicMeshSelectionSettings>(), DeleteSelector),
				MakeStep(NewObject<UPCGDynMeshExtrudeSettings>(), Inverted(DeleteSelector)) }, Options);
			TestEqual(SpaceName(Space) + TEXT(": one implicit seed"), Report.Seeds.Num(), 1);
			TestFalse(FString::Printf(TEXT("%s, Delete %s: the chain produced a mesh"), *SpaceName(Space), Variant.Name), Report.BothEmpty());
			TestTrue(FString::Printf(TEXT("%s: Star -> Bevel -> Delete [%s] -> Extrude realised without seeds = the same nodes on the seedless leaf (%s)"),
				*SpaceName(Space), Variant.Name, *Report.Summary()), Report.Matches());
		}
		// A Box keeps its authored size seedless. Transform and Mirror (in DynMesh Local, the frame both runs share; Builder
		// Local differs on concrete data by design) run the same either way.
		UPCGTransformDynMeshSettings* Transform = NewObject<UPCGTransformDynMeshSettings>();
		Transform->Space = EPCGUtilsDynMeshTransformSpace::DynMeshLocal;
		Transform->Transform = FTransform(FRotator(0.0, 30.0, 0.0), FVector(20.0, 0.0, 0.0), FVector(1.2));
		UPCGDynMeshMirrorSettings* Mirror = NewObject<UPCGDynMeshMirrorSettings>();
		Mirror->Space = EPCGUtilsDynMeshTransformSpace::DynMeshLocal;
		const FReport BoxReport = Run(BoxBuilder(), { MakeStep(Transform), MakeStep(Mirror) }, Options);
		TestFalse(SpaceName(Space) + TEXT(": Box -> Transform -> Mirror produced a mesh"), BoxReport.BothEmpty());
		TestTrue(FString::Printf(TEXT("%s: Box -> Transform -> Mirror realised without seeds = realised first (%s)"), *SpaceName(Space), *BoxReport.Summary()),
			BoxReport.Matches());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsToPointsOnBuilderTest,
	"PCGUtils.DynMesh.ToPoints.Builder", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsToPointsOnBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderNoSeedsTests;
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Editor)) { return false; }
	ON_SCOPE_EXIT { World.DestroyTestWorld(true); };
	AActor* Owner = SpawnActorAt(World.GetTestWorld(), ActorTransform);
	UPCGComponent* Source = NewObject<UPCGComponent>(Owner);
	const UPCGUtilsDynMeshBuilderFactoryData* Chain = StarBevelChain(Source);
	if (!TestNotNull(TEXT("Star -> Bevel gives a Builder"), Chain)) { return false; }

	UPCGDynMeshToPointsSettings* Settings = NewObject<UPCGDynMeshToPointsSettings>();
	const FPCGDataTypeIdentifier BuilderType(FPCGUtilsDynMeshBuilderFactoryDataTypeInfo::AsId());
	TestTrue(TEXT("To Points' input pin accepts a Builder"), Settings->AllInputPinProperties()[0].AllowedTypes.Intersects(BuilderType));
	TestEqual(TEXT("Builder Space defaults to Actor Local"), Settings->BuilderSpace, EPCGUtilsDynMeshBuilderSpace::ActorLocal);
	Settings->bOutputVertexIndex = Settings->bOutputTriangleId = true;
	Settings->bWriteIsBoundary = Settings->bAlwaysWriteIsBoundary = true;
	Settings->bWriteMaterialAttribute = Settings->bWriteMaterialID = Settings->bWriteMaterialAssignments = true;
	Settings->bWriteUVChannelAttributes = true;
	Settings->UVChannelAttributes.SetNum(1);
	Settings->UVChannelAttributes[0].Channel = 0;
	Settings->UVChannelAttributes[0].AttributeName = TEXT("UV0");
	// The mesh ID names the mesh realised for the points, a different object each time; checked for presence below.
	Settings->bWriteMeshID = false;

	for (const EPCGUtilsDynMeshBuilderSpace Space : { EPCGUtilsDynMeshBuilderSpace::ActorLocal, EPCGUtilsDynMeshBuilderSpace::World })
	for (const EPCGDynMeshToPointsMode Mode : { EPCGDynMeshToPointsMode::Vertices, EPCGDynMeshToPointsMode::Triangles })
	for (const bool bWorld : { true, false })
	{
		Settings->BuilderSpace = Space;
		Settings->Mode = Mode;
		Settings->bOutputToWorldSpace = bWorld;
		const FString Case = FString::Printf(TEXT("%s, %s, Output To World Space %s"), *SpaceName(Space),
			Mode == EPCGDynMeshToPointsMode::Vertices ? TEXT("Vertices") : TEXT("Triangles"), bWorld ? TEXT("on") : TEXT("off"));

		const UPCGDynamicMeshData* Realised = RealizeWithoutSeeds(Chain, Space, Source);
		if (!TestNotNull(Case + TEXT(": the Builder realises without seeds"), Realised)) { continue; }
		TSet<FString> BuilderTags, MeshTags;
		const UPCGBasePointData* FromBuilder = FirstPoints(RunNode(Settings,
			{ OnPin(Chain, PCGDynMeshToPointsConstants::InDynamicMeshLabel, TEXT("ChainTag")) }, {}, Source), &BuilderTags);
		const UPCGBasePointData* FromMesh = FirstPoints(RunNode(Settings,
			{ OnPin(Realised, PCGDynMeshToPointsConstants::InDynamicMeshLabel, TEXT("ChainTag")) }, {}, Source), &MeshTags);
		FString First;
		const bool bSame = SamePoints(FromBuilder, FromMesh, *Settings, First);
		TestTrue(FString::Printf(TEXT("%s: To Points on the Builder = Realize (No Seeds) -> To Points (%s)"), *Case, First.IsEmpty() ? TEXT("identical") : *First), bSame);
		TestTrue(Case + TEXT(": the same tags (input tags kept, closed/open tag)"), BuilderTags.Num() == MeshTags.Num() && BuilderTags.Includes(MeshTags));
	}

	Settings->bWriteMeshID = true;
	const UPCGBasePointData* WithID = FirstPoints(RunNode(Settings, { OnPin(Chain, PCGDynMeshToPointsConstants::InDynamicMeshLabel) }, {}, Source));
	TestTrue(TEXT("Mesh identity is stamped on points made from a Builder"), WithID && WithID->ConstMetadata()->GetConstAttribute(
		FPCGAttributeIdentifier(Settings->Identity.MeshIDAttributeName, PCGMetadataDomainID::Data)) != nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsApplyPointsOnBuilderTest,
	"PCGUtils.DynMesh.ApplyPointsOnBuilder", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsApplyPointsOnBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderNoSeedsTests;
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Editor)) { return false; }
	ON_SCOPE_EXIT { World.DestroyTestWorld(true); };
	AActor* Owner = SpawnActorAt(World.GetTestWorld(), ActorTransform);
	UPCGComponent* Source = NewObject<UPCGComponent>(Owner);
	const UPCGUtilsDynMeshBuilderFactoryData* Chain = StarBevelChain(Source);
	if (!TestNotNull(TEXT("Star -> Bevel gives a Builder"), Chain)) { return false; }

	const FName PointsPin = PCGDynMeshApplyPointsByVertexIDConstants::PointsInputPin;
	UPCGDynMeshApplyPointsByVertexIDSettings* Apply = NewObject<UPCGDynMeshApplyPointsByVertexIDSettings>();
	TestEqual(TEXT("Pin order: mutated data, required Points, optional Selector"), PinLabels(Apply),
		JoinLabels({ PCGUtilsDynMeshProcessConstants::InputPin, PointsPin, PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin }));
	TestTrue(TEXT("Apply Points By Vertex ID takes Builders"), Apply->SupportsDeferredBuilderProcessing());
	TestFalse(TEXT("A new node does not pass its selection on in Builders"), Apply->bLegacyBuilderSelectionHandoff);
	Apply->bConvertToLocalSpace = true;
	Apply->bCopyRotationAsNormals = true;

	UPCGDynMeshToPointsSettings* ToPoints = NewObject<UPCGDynMeshToPointsSettings>();
	TMap<EPCGUtilsDynMeshBuilderSpace, const UPCGBasePointData*> EditsBySpace;

	// The identity: Realize (No Seeds) after Apply on the Builder = Realize (No Seeds) -> To Points -> edit -> Apply on the mesh.
	for (const EPCGUtilsDynMeshBuilderSpace Space : { EPCGUtilsDynMeshBuilderSpace::ActorLocal, EPCGUtilsDynMeshBuilderSpace::World })
	{
		Apply->BuilderSpace = ToPoints->BuilderSpace = Space;
		const UPCGDynamicMeshData* Realised = RealizeWithoutSeeds(Chain, Space, Source);
		if (!TestNotNull(SpaceName(Space) + TEXT(": the Builder realises"), Realised)) { continue; }
		const UPCGBasePointData* Points = FirstPoints(RunNode(ToPoints, { OnPin(Realised, PCGDynMeshToPointsConstants::InDynamicMeshLabel) }, {}, Source));
		if (!TestNotNull(SpaceName(Space) + TEXT(": To Points on the realised mesh"), Points)) { continue; }
		const UPCGBasePointData* Edited = EditedPoints(*Points);
		EditsBySpace.Add(Space, Edited);

		TSet<FString> Tags;
		const UPCGUtilsDynMeshBuilderFactoryData* Deferred = FirstBuilder(RunNode(Apply, { OnPin(Chain, NAME_None, TEXT("ChainTag")) },
			{ OnPin(Edited, PointsPin) }, Source), &Tags);
		if (!TestNotNull(SpaceName(Space) + TEXT(": Apply on a Builder gives a Builder"), Deferred)) { continue; }
		TestTrue(SpaceName(Space) + TEXT(": the Builder output keeps the input's tags"), Tags.Contains(TEXT("ChainTag")));
		const UPCGDynamicMeshData* AppliedLater = RealizeWithoutSeeds(Deferred, Space, Source);

		const FPCGDataCollection OnMesh = RunNode(Apply, { OnPin(Realised, NAME_None) }, { OnPin(Edited, PointsPin) }, Source);
		const FDynamicMesh3* AppliedNow = OnMesh.TaggedData.IsEmpty() ? nullptr : MeshGeometry(OnMesh.TaggedData[0].Data);
		if (!TestNotNull(SpaceName(Space) + TEXT(": realised Builder after Apply"), AppliedLater) ||
			!TestNotNull(SpaceName(Space) + TEXT(": Apply on the realised mesh"), AppliedNow)) { continue; }
		const FDynamicMesh3& Later = AppliedLater->GetDynamicMesh()->GetMeshRef();
		FString First;
		const bool bSame = SameVerticesByID(Later, *AppliedNow, 1.e-3, First);
		TestTrue(FString::Printf(TEXT("%s: Realize after Apply on the Builder = Apply on the realised mesh, vertex by vertex (%s)"), *SpaceName(Space),
			First.IsEmpty() ? TEXT("identical") : *First), bSame);
		FString Unused;
		TestFalse(SpaceName(Space) + TEXT(": the edit moved the mesh"), SameVerticesByID(Later, Realised->GetDynamicMesh()->GetMeshRef(), 1.e-3, Unused));
		bool bNormalsMatch = Later.HasAttributes() && AppliedNow->HasAttributes();
		if (bNormalsMatch)
		{
			const FDynamicMeshNormalOverlay* NA = Later.Attributes()->PrimaryNormals();
			const FDynamicMeshNormalOverlay* NB = AppliedNow->Attributes()->PrimaryNormals();
			bNormalsMatch = NA && NB && NA->MaxElementID() == NB->MaxElementID();
			for (int32 Element = 0; bNormalsMatch && Element < NA->MaxElementID(); ++Element)
			{
				bNormalsMatch = !NA->IsElement(Element) || (NB->IsElement(Element) && NA->GetElement(Element).Equals(NB->GetElement(Element), 1.e-4f));
			}
		}
		TestTrue(SpaceName(Space) + TEXT(": the same normals"), bNormalsMatch);
	}

	// Points read in one Space, realised in the other: the edited Builder follows the Builder there. A leaf, because Star ->
	// Bevel [By Normal up] is not the same chain in the other Space: "up" in the actor's frame picks other faces, and that
	// is refused (the vertex counts differ), which the first lines check.
	{
		Apply->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::World;
		if (const UPCGBasePointData* const* WorldEdit = EditsBySpace.Find(EPCGUtilsDynMeshBuilderSpace::World))
		{
			const UPCGUtilsDynMeshBuilderFactoryData* ChainEdit = FirstBuilder(RunNode(Apply, { OnPin(Chain, NAME_None) }, { OnPin(*WorldEdit, PointsPin) }, Source));
			AddExpectedError(TEXT("so the points' vertex IDs do not apply; the seed was skipped"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
			if (ChainEdit) { RealizeWithoutSeeds(ChainEdit, EPCGUtilsDynMeshBuilderSpace::ActorLocal, Source); }
		}
	}
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Leaf = PCGUtilsDynMeshBuilderParityTests::StarBuilder();
		Apply->BuilderSpace = ToPoints->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
		const UPCGBasePointData* LeafPoints = FirstPoints(RunNode(ToPoints, { OnPin(Leaf, PCGDynMeshToPointsConstants::InDynamicMeshLabel) }, {}, Source));
		const UPCGBasePointData* LeafEdit = LeafPoints ? EditedPoints(*LeafPoints) : nullptr;
		const UPCGUtilsDynMeshBuilderFactoryData* Deferred = LeafEdit ? FirstBuilder(RunNode(Apply, { OnPin(Leaf, NAME_None) }, { OnPin(LeafEdit, PointsPin) }, Source)) : nullptr;
		const UPCGDynamicMeshData* InLocal = Deferred ? RealizeWithoutSeeds(Deferred, EPCGUtilsDynMeshBuilderSpace::ActorLocal, Source) : nullptr;
		const UPCGDynamicMeshData* InWorld = Deferred ? RealizeWithoutSeeds(Deferred, EPCGUtilsDynMeshBuilderSpace::World, Source) : nullptr;
		if (TestNotNull(TEXT("Cross space: realised in Actor Local"), InLocal) && TestNotNull(TEXT("Cross space: realised in World"), InWorld))
		{
			// World puts the Builder origin at the world origin: a vertex there, taken back to the world, is the Actor Local vertex.
			const FDynamicMesh3& A = InLocal->GetDynamicMesh()->GetMeshRef();
			const FDynamicMesh3& B = InWorld->GetDynamicMesh()->GetMeshRef();
			bool bFollows = A.MaxVertexID() == B.MaxVertexID();
			for (const int32 VertexID : A.VertexIndicesItr())
			{
				bFollows &= B.IsVertex(VertexID) && ActorTransform.TransformPosition(FVector(B.GetVertex(VertexID))).Equals(FVector(A.GetVertex(VertexID)), 1.e-3);
			}
			TestTrue(TEXT("Cross space: Actor Local edits realised in World sit where the World Builder sits"), bFollows);
		}
	}

	// Seed Points: the edit follows each unfitted seed (moved, turned, non-uniformly scaled), exactly.
	{
		UPCGBoxBuilderSettings* Box = NewObject<UPCGBoxBuilderSettings>();
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		Box->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		const UPCGUtilsDynMeshBuilderFactoryData* Unfitted = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Box->CreateFactory(nullptr));
		Apply->BuilderSpace = ToPoints->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
		const UPCGBasePointData* Points = FirstPoints(RunNode(ToPoints, { OnPin(Unfitted, PCGDynMeshToPointsConstants::InDynamicMeshLabel) }, {}, Source));
		const UPCGBasePointData* Edited = Points ? EditedPoints(*Points) : nullptr;
		const UPCGUtilsDynMeshBuilderFactoryData* Deferred = Edited ? FirstBuilder(RunNode(Apply, { OnPin(Unfitted, NAME_None) }, { OnPin(Edited, PointsPin) }, Source)) : nullptr;
		const UPCGDynamicMeshData* AuthoredEdit = Deferred ? RealizeWithoutSeeds(Deferred, EPCGUtilsDynMeshBuilderSpace::ActorLocal, Source) : nullptr;
		if (TestNotNull(TEXT("Seeded: the edited Builder realises as authored"), AuthoredEdit))
		{
			const TArray<FTransform> Seeds = DefaultSeeds();
			UPCGDynMeshRealizeBuildersSettings* Realize = NewObject<UPCGDynMeshRealizeBuildersSettings>();
			Realize->bConvertSeedsToLocalSpace = false;
			const FPCGDataCollection Seeded = RunNode(Realize, {}, {
				OnPin(SeedPoints(Seeds), PCGDynMeshRealizeBuildersConstants::SeedsPin), OnPin(Deferred, PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin) }, Source);
			if (TestEqual(TEXT("Seeded: one mesh per seed"), Seeded.TaggedData.Num(), Seeds.Num()))
			{
				const FDynamicMesh3& Authored = AuthoredEdit->GetDynamicMesh()->GetMeshRef();
				for (int32 Index = 0; Index < Seeds.Num(); ++Index)
				{
					const FDynamicMesh3* Mesh = MeshGeometry(Seeded.TaggedData[Index].Data);
					bool bCarried = Mesh && Mesh->MaxVertexID() == Authored.MaxVertexID();
					for (const int32 VertexID : Authored.VertexIndicesItr())
					{
						bCarried &= Mesh && Mesh->IsVertex(VertexID) && FVector(Mesh->GetVertex(VertexID)).Equals(Seeds[Index].TransformPosition(FVector(Authored.GetVertex(VertexID))), 1.e-3);
					}
					TestTrue(FString::Printf(TEXT("Seeded: seed %d carries the authored edit by its transform, scale included"), Index), bCarried);
				}
			}

			// A Builder that fits to the seed cannot be described by points read from it as authored: the seed is refused, naming why.
			UPCGBoxBuilderSettings* FittedBox = NewObject<UPCGBoxBuilderSettings>();
			FittedBox->DimensionX = 300.0f;
			const UPCGUtilsDynMeshBuilderFactoryData* Fitted = Cast<UPCGUtilsDynMeshBuilderFactoryData>(FittedBox->CreateFactory(nullptr));
			const UPCGUtilsDynMeshBuilderFactoryData* FittedDeferred = FirstBuilder(RunNode(Apply, { OnPin(Fitted, NAME_None) }, { OnPin(Edited, PointsPin) }, Source));
			if (TestNotNull(TEXT("Fitted: Apply still gives a Builder"), FittedDeferred))
			{
				AddExpectedError(TEXT("Fitting reshaped the Builder for this seed"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
				RunNode(Realize, {}, { OnPin(SeedPoints({ FTransform::Identity }), PCGDynMeshRealizeBuildersConstants::SeedsPin),
					OnPin(FittedDeferred, PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin) }, Source);
			}
		}
	}

	// Cache identity: the point data and the node's settings are part of the deferred Builder's identity.
	if (const UPCGBasePointData* const* LocalEdit = EditsBySpace.Find(EPCGUtilsDynMeshBuilderSpace::ActorLocal))
	{
		auto FullCrc = [&](const UPCGData* Points) -> uint32
		{
			const UPCGUtilsDynMeshBuilderFactoryData* Deferred = FirstBuilder(RunNode(Apply, { OnPin(Chain, NAME_None) }, { OnPin(Points, PointsPin) }, Source));
			return Deferred ? Deferred->GetOrComputeCrc(true).GetValue() : 0u;
		};
		Apply->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
		const uint32 Base = FullCrc(*LocalEdit);
		TestNotEqual(TEXT("CRC: the deferred Builder has an identity"), Base, 0u);
		TestEqual(TEXT("CRC: the same points and settings give the same identity"), FullCrc(*LocalEdit), Base);
		TestNotEqual(TEXT("CRC: other point data changes the identity"), FullCrc(EditedPoints(**LocalEdit)), Base);
		Apply->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::World;
		TestNotEqual(TEXT("CRC: Builder Space changes the identity"), FullCrc(*LocalEdit), Base);
		Apply->BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;
		Apply->bCopyRotationAsNormals = false;
		TestNotEqual(TEXT("CRC: another setting changes the identity"), FullCrc(*LocalEdit), Base);
		Apply->bCopyRotationAsNormals = true;
	}

	// Mismatch errors name the invariant, on a Builder as on a mesh.
	{
		UPCGPointArrayData* NoIDs = NewObject<UPCGPointArrayData>();
		NoIDs->SetNumPoints(1);
		AddExpectedError(TEXT("has no attribute 'VertexIndex' (Source Vertex Index Attribute)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(TEXT("A point set without vertex IDs gives no Builder"), FirstBuilder(RunNode(Apply, { OnPin(Chain, NAME_None) }, { OnPin(NoIDs, PointsPin) }, Source)));
		AddExpectedError(TEXT("mesh input count (2) != point input count (1)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		RunNode(Apply, { OnPin(Chain, NAME_None), OnPin(Chain, NAME_None) }, { OnPin(NoIDs, PointsPin) }, Source);
	}
	return true;
}

// Iterations and the inline transform (2026-12-08): Inset, Extrude and Bevel, one or three passes, inline transform off
// or on (each with its own target and pivot), on plain and moved-and-turned seeds (a Transform after the step), and
// realised without seeds. Builder Local pivots and orientations are left out: on realised data they fall back to DynMesh
// Local by design, so the two runs differ there.
namespace PCGUtilsDynMeshBuilderParityTests
{
	UPCGUtilsDynMeshTopologyProcessBaseSettings* IterationParityNode(int32 NodeIndex, int32 Iterations, bool bInline, bool bOutputs)
	{
		UPCGUtilsDynMeshTopologyProcessBaseSettings* Node = nullptr;
		FName Target;
		if (NodeIndex == 0)
		{
			UPCGDynMeshInsetSettings* Inset = NewObject<UPCGDynMeshInsetSettings>();
			Inset->Distance.Constant = 1.5;
			Inset->InnerOutput.bEnabled = Inset->RingOutput.bEnabled = Inset->InnerLoopOutput.bEnabled = bOutputs;
			Inset->InnerOutput.Tag = TEXT("Inner"); Inset->RingOutput.Tag = TEXT("Ring"); Inset->InnerLoopOutput.Tag = TEXT("InnerLoop");
			Node = Inset;
			Target = TEXT("Inner");
		}
		else if (NodeIndex == 1)
		{
			UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
			Extrude->Distance.Constant = 6.0;
			Extrude->CapOutput.bEnabled = Extrude->SidesOutput.bEnabled = Extrude->CapRimOutput.bEnabled = bOutputs;
			Extrude->CapOutput.Tag = TEXT("Cap"); Extrude->SidesOutput.Tag = TEXT("Sides"); Extrude->CapRimOutput.Tag = TEXT("CapRim");
			Node = Extrude;
			Target = TEXT("Cap Rim");
		}
		else
		{
			UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
			Bevel->BevelFacesOutput.bEnabled = Bevel->BevelBorderOutput.bEnabled = bOutputs;
			Bevel->BevelFacesOutput.Tag = TEXT("BevelFaces"); Bevel->BevelBorderOutput.Tag = TEXT("BevelBorder");
			Node = Bevel;
			Target = TEXT("Bevel Faces");
		}
		Node->Iterations = Iterations;
		Node->IterationVariation = EPCGUtilsDynMeshIterationVariation::Multiplier;
		Node->IterationMultiplier = 0.7;
		if (Iterations > 1)
		{
			Node->PassTransform.bEnabled = true;
			Node->PassTransform.Offset = FVector(0, 0, 2);
			Node->PassTransform.Scale = FVector(0.9);
			Node->PassTransform.Orientation = EPCGUtilsDynMeshTransformOrientation::Normal;
			Node->bWritePassLayer = true;
		}
		if (bInline)
		{
			Node->InlineTransform.bEnabled = true;
			Node->InlineTransform.Offset = FVector(1, 0, 3);
			Node->InlineTransform.Rotation = FRotator(0, 15, 0);
			Node->InlineTransform.Scale = FVector(1.2, 0.8, 1.0);
			Node->InlineTransform.Pivot = NodeIndex == 1 ? EPCGUtilsDynMeshTransformPivot::IndividualOrigins : EPCGUtilsDynMeshTransformPivot::SelectionBounds;
			Node->InlineTransform.Orientation = NodeIndex == 0 ? EPCGUtilsDynMeshTransformOrientation::IndividualNormals : EPCGUtilsDynMeshTransformOrientation::ActorLocal;
			Node->InlineTransformTarget = Target;
		}
		return Node;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityIterationsTest,
	"PCGUtils.DynMesh.BuilderParity.Iterations.Sweep", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityIterationsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const TCHAR* Names[] = { TEXT("Inset"), TEXT("Extrude"), TEXT("Bevel") };
	for (int32 NodeIndex = 0; NodeIndex < 3; ++NodeIndex)
	{
		for (const int32 Iterations : { 1, 3 })
		{
			for (const bool bInline : { false, true })
			{
				// Inset and Extrude on the Star's top faces; Bevel on its top edges.
				const UPCGUtilsDynMeshSelectionFactoryData* Top = ByNormal(FVector::UpVector, 0.9);
				const FString Label = FString::Printf(TEXT("%s x%d, inline %s"), Names[NodeIndex], Iterations, bInline ? TEXT("on") : TEXT("off"));
				FOptions Options = SweepOptions();
				Options.SeedTransforms = DefaultSeeds();
				{
					const FReport Report = Run(StarBuilder(), { MakeStep(IterationParityNode(NodeIndex, Iterations, bInline, false), Top) }, SweepOptions());
					TestFalse(Label + TEXT(": produced a mesh"), Report.BothEmpty());
					TestTrue(FString::Printf(TEXT("%s: Builder = realised (%s)"), *Label, *Report.Summary()), Report.Matches());
				}
				{
					const FReport Report = Run(StarBuilder(), { MakeStep(IterationParityNode(NodeIndex, Iterations, bInline, false), Top), MakeStep(MoveAndTurn()) }, Options);
					TestTrue(FString::Printf(TEXT("%s, then moved and turned, default seeds: Builder = realised (%s)"), *Label, *Report.Summary()), Report.Matches());
				}
				{
					FOptions NoSeeds;
					NoSeeds.bNoSeeds = true;
					const FReport Report = Run(StarBuilder(), { MakeStep(IterationParityNode(NodeIndex, Iterations, bInline, false), Top) }, NoSeeds);
					TestTrue(FString::Printf(TEXT("%s, Realize No Seeds: Builder = realised (%s)"), *Label, *Report.Summary()), Report.Matches());
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityIterationOutputsTest,
	"PCGUtils.DynMesh.BuilderParity.Iterations.NamedOutputs", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityIterationOutputsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	const TCHAR* Names[] = { TEXT("Inset"), TEXT("Extrude"), TEXT("Bevel") };
	const TArray<TArray<FString>> Tags = { { TEXT("Inner"), TEXT("Ring"), TEXT("InnerLoop") }, { TEXT("Cap"), TEXT("Sides"), TEXT("CapRim") }, { TEXT("BevelFaces"), TEXT("BevelBorder") } };
	const TArray<TArray<FName>> Pins = { { TEXT("Inner"), TEXT("Ring"), TEXT("Inner Loop") }, { TEXT("Cap"), TEXT("Sides"), TEXT("Cap Rim") }, { TEXT("Bevel Faces"), TEXT("Bevel Border") } };
	for (int32 NodeIndex = 0; NodeIndex < 3; ++NodeIndex)
	{
		for (int32 PinIndex = 0; PinIndex < Pins[NodeIndex].Num(); ++PinIndex)
		{
			for (const int32 Iterations : { 1, 3 })
			{
				FOptions Options;
				Options.CompareSelectorOutputTags = { Tags[NodeIndex][PinIndex] };
				Options.SelectorOutputPin = Pins[NodeIndex][PinIndex];
				const FReport Report = Run(StarBuilder(), { MakeStep(IterationParityNode(NodeIndex, Iterations, true, true), ByNormal(FVector::UpVector, 0.9)), MakeStep(MoveAndTurn()) }, Options);
				const FString Label = FString::Printf(TEXT("%s x%d %s"), Names[NodeIndex], Iterations, *Pins[NodeIndex][PinIndex].ToString());
				TestTrue(FString::Printf(TEXT("%s: Builder = realised, output selections included (%s)"), *Label, *Report.Summary()), Report.Matches());
			}
		}
	}
	return true;
}

// Cache identity: every new field changes a Builder chain's full CRC; an external curve is hashed by its keys.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityIterationsCrcTest,
	"PCGUtils.DynMesh.BuilderParity.Iterations.Crc", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityIterationsCrcTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	const UPCGUtilsDynMeshSelectionFactoryData* Top = ByNormal(FVector::UpVector, 0.9);
	auto Crc = [&]() -> uint32
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(StarBuilder(), { MakeStep(Extrude, Top) });
		return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0;
	};
	uint32 Last = Crc();
	TestEqual(TEXT("An unchanged rebuild has the same CRC"), Crc(), Last);
	auto Changes = [&](const TCHAR* What, TFunction<void()> Edit)
	{
		Edit();
		const uint32 Now = Crc();
		TestNotEqual(FString::Printf(TEXT("%s changes the CRC"), What), Now, Last);
		Last = Now;
	};
	Changes(TEXT("Iterations"), [&] { Extrude->Iterations = 3; });
	Changes(TEXT("Amount Is"), [&] { Extrude->IterationAmount = EPCGUtilsDynMeshIterationAmount::Total; });
	Changes(TEXT("Variation"), [&] { Extrude->IterationVariation = EPCGUtilsDynMeshIterationVariation::Multiplier; });
	Changes(TEXT("Multiplier"), [&] { Extrude->IterationMultiplier = 0.25; });
	Changes(TEXT("Variation Curve"), [&] { Extrude->IterationVariation = EPCGUtilsDynMeshIterationVariation::Curve; });
	Changes(TEXT("A curve key"), [&] { Extrude->IterationCurve.LocalCurve.GetRichCurve()->UpdateOrAddKey(0.f, 2.f); });
	Changes(TEXT("Write Pass Layer"), [&] { Extrude->bWritePassLayer = true; });
	Changes(TEXT("Pass Layer Name"), [&] { Extrude->PassLayerName = TEXT("Steps"); });
	Changes(TEXT("Outputs Cover All Passes"), [&] { Extrude->bSelectionOutputsCoverAllPasses = true; });
	Changes(TEXT("Region Layer Name"), [&] { Extrude->RegionLayerName = TEXT("Regions"); });
	for (FPCGUtilsDynMeshInlineTransform* Transform : { &Extrude->PassTransform, &Extrude->InlineTransform })
	{
		const TCHAR* Which = Transform == &Extrude->PassTransform ? TEXT("Pass Transform") : TEXT("Inline Transform");
		Changes(*FString::Printf(TEXT("%s Enabled"), Which), [&] { Transform->bEnabled = true; });
		Changes(*FString::Printf(TEXT("%s Offset"), Which), [&] { Transform->Offset = FVector(1, 2, 3); });
		Changes(*FString::Printf(TEXT("%s Offset Axes"), Which), [&] { Transform->OffsetAxes = 3; });
		Changes(*FString::Printf(TEXT("%s Rotation"), Which), [&] { Transform->Rotation = FRotator(1, 2, 3); });
		Changes(*FString::Printf(TEXT("%s Rotation Axes"), Which), [&] { Transform->RotationAxes = 5; });
		Changes(*FString::Printf(TEXT("%s Scale"), Which), [&] { Transform->Scale = FVector(2, 1, 1); });
		Changes(*FString::Printf(TEXT("%s Scale Axes"), Which), [&] { Transform->ScaleAxes = 6; });
		Changes(*FString::Printf(TEXT("%s Pivot"), Which), [&] { Transform->Pivot = EPCGUtilsDynMeshTransformPivot::SelectionBounds; });
		Changes(*FString::Printf(TEXT("%s Pivot Anchor"), Which), [&] { Transform->PivotAnchor = FVector(0.5, 0.5, 0.0); });
		Changes(*FString::Printf(TEXT("%s Orientation"), Which), [&] { Transform->Orientation = EPCGUtilsDynMeshTransformOrientation::Normal; });
		Changes(*FString::Printf(TEXT("%s Tangent Reference"), Which), [&] { Transform->TangentReference = EPCGUtilsDynMeshTangentReference::Radial; });
	}
	Changes(TEXT("Inline Transform Target"), [&] { Extrude->InlineTransformTarget = TEXT("Cap"); });

	// A curve asset: the reference, the toggle, and the asset's contents under the same path each change the CRC (the
	// key holds the values read from the asset when the Builder is made, so a transient asset remade under one path
	// still gives a new key).
	UCurveFloat* Asset = NewObject<UCurveFloat>(GetTransientPackage());
	Asset->FloatCurve.AddKey(0.f, 1.f);
	Asset->FloatCurve.AddKey(1.f, 1.f);
	Changes(TEXT("Setting Curve Asset (still in local mode)"), [&] { Extrude->IterationCurve.CurveAsset = Asset; });
	Changes(TEXT("Turning Use Local Curve off"), [&] { Extrude->IterationCurve.bUseLocalCurve = false; });
	Changes(TEXT("Editing the curve asset's keys"), [&] { Asset->FloatCurve.Keys[1].Value = 0.25f; });
	UCurveFloat* OtherAsset = NewObject<UCurveFloat>(GetTransientPackage());
	OtherAsset->FloatCurve.AddKey(0.f, 3.f);
	Changes(TEXT("Pointing Curve Asset at another asset"), [&] { Extrude->IterationCurve.CurveAsset = OtherAsset; });
	Changes(TEXT("Turning Use Local Curve back on"), [&] { Extrude->IterationCurve.bUseLocalCurve = true; });
	// FRuntimeFloatCurve's own External Curve still works in local mode, as before.
	Changes(TEXT("Local Curve's External Curve"), [&] { Extrude->IterationCurve.LocalCurve.ExternalCurve = Asset; });
	Changes(TEXT("Editing that External Curve's keys"), [&] { Asset->FloatCurve.Keys[1].Value = 0.5f; });

	// A node that never iterates keeps its key whatever its hidden Iterations says.
	UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
	auto BevelCrc = [&]() -> uint32
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(StarBuilder(), { MakeStep(Bevel, Top) });
		return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0;
	};
	const uint32 BevelBase = BevelCrc();
	TestEqual(TEXT("Bevel: an unchanged rebuild has the same CRC"), BevelCrc(), BevelBase);
	return true;
}

// The designer's 2026-12-11 column (PCGUtils Example Project, ColumnBuilder): Builder | Cylinder unioned with a
// Builder | Torus, cut in half and mirrored. Each leaf has its own fitting, so the two are placed separately per seed.
namespace PCGUtilsDynMeshBuilderParityTests
{
	const UPCGUtilsDynMeshBuilderFactoryData* ColumnCylinder()
	{
		UPCGCylinderBuilderSettings* Cylinder = NewObject<UPCGCylinderBuilderSettings>();
		Cylinder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
		Cylinder->Fitting.ScaleToFit.ScaleToFitX = EPCGUtilsScaleToFit::Fill;
		Cylinder->Fitting.ScaleToFit.ScaleToFitY = EPCGUtilsScaleToFit::Fill;
		Cylinder->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
		Cylinder->Fitting.PaddingMin = FVector(10.0, 10.0, 20.0);
		Cylinder->Fitting.PaddingMax = FVector(10.0, 10.0, 20.0);
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(Cylinder->CreateFactory(nullptr));
	}

	const UPCGUtilsDynMeshBuilderFactoryData* ColumnTorus()
	{
		UPCGTorusBuilderSettings* Torus = NewObject<UPCGTorusBuilderSettings>();
		Torus->MajorRadius = 55.f;
		Torus->MinorRadius = 5.5f;
		Torus->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
		Torus->Fitting.ScaleToFit.ScaleToFitX = EPCGUtilsScaleToFit::Fill;
		Torus->Fitting.ScaleToFit.ScaleToFitY = EPCGUtilsScaleToFit::Fill;
		Torus->Fitting.Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
		Torus->Fitting.PaddingMin = FVector(5.0, 5.0, 20.0);
		Torus->Fitting.PaddingMax = FVector(5.0, 5.0, 20.0);
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(Torus->CreateFactory(nullptr));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderParityColumnTest,
	"PCGUtils.DynMesh.BuilderParity.Column.CylinderTorusCutMirror", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderParityColumnTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderParityTests;
	auto Chain = [](bool bBoolean, bool bCut, bool bMirror)
	{
		TArray<FStep> Steps;
		if (bBoolean)
		{
			UPCGDynMeshBooleanSettings* Boolean = NewObject<UPCGDynMeshBooleanSettings>();
			Boolean->BooleanOperation = EGeometryScriptBooleanOperation::Union;
			Steps.Add(BooleanStep(Boolean, ColumnTorus()));
		}
		if (bCut)
		{
			UPCGDynMeshPlanarCutSettings* Cut = NewObject<UPCGDynMeshPlanarCutSettings>();
			Cut->TransformMode = EPCGUtilsPlaneTransformMode::BoundsRelative;
			Steps.Add(MakeStep(Cut));
		}
		if (bMirror)
		{
			UPCGDynMeshMirrorSettings* Mirror = NewObject<UPCGDynMeshMirrorSettings>();
			Mirror->PlanePlacement = EPCGUtilsPlaneTransformMode::BoundsRelative;
			Mirror->PlaneAnchor = EPCGUtilsJustifyFrom::Max;
			Steps.Add(MakeStep(Mirror));
		}
		return Steps;
	};
	// Unrotated and turned seeds. The third default seed (non-uniform scale with a turn on every axis) is left out: there
	// Mirror in Builder Local uses the Builder's rigid frame, which a realised mesh no longer has, so the two runs
	// differ by design of that space (see Docs/PCGUtilsDynMesh.md, Mirror).
	FOptions Options;
	Options.SeedBounds = FBox(FVector(-50.0, -50.0, -150.0), FVector(50.0, 50.0, 150.0));
	const TArray<FTransform> AllSeeds = DefaultSeeds();
	Options.SeedTransforms = { AllSeeds[0], AllSeeds[1] };
	struct FCase { const TCHAR* Name; bool bBoolean, bCut, bMirror; };
	for (const FCase& Case : { FCase{ TEXT("cylinder only"), false, false, false }, FCase{ TEXT("boolean"), true, false, false },
		FCase{ TEXT("boolean, cut"), true, true, false }, FCase{ TEXT("boolean, cut, mirror"), true, true, true },
		FCase{ TEXT("cut, mirror"), false, true, true } })
	{
		const FReport Report = Run(ColumnCylinder(), Chain(Case.bBoolean, Case.bCut, Case.bMirror), Options);
		FString Counts;
		for (const FSeedResult& Seed : Report.Seeds) { Counts += FString::Printf(TEXT(" %d/%d"), Seed.BuilderTriangles, Seed.ImmediateTriangles); }
		AddInfo(FString::Printf(TEXT("COLUMN %s: triangles (builder/realised first)%s; %s"), Case.Name, *Counts, *Report.Summary()));
		for (const FString& Note : Report.Notes) { AddInfo(FString::Printf(TEXT("COLUMN note: %s"), *Note)); }
		TestTrue(FString::Printf(TEXT("%s: same mesh as a Builder and realised first"), Case.Name), Report.Matches());

		FOptions NoSeeds;
		NoSeeds.bNoSeeds = true;
		const FReport Authored = Run(ColumnCylinder(), Chain(Case.bBoolean, Case.bCut, Case.bMirror), NoSeeds);
		AddInfo(FString::Printf(TEXT("COLUMN %s, no seeds: triangles %d/%d; %s"), Case.Name,
			Authored.Seeds.Num() ? Authored.Seeds[0].BuilderTriangles : -1, Authored.Seeds.Num() ? Authored.Seeds[0].ImmediateTriangles : -1, *Authored.Summary()));
		TestTrue(FString::Printf(TEXT("%s, No Seeds: same mesh as a Builder and realised first"), Case.Name), Authored.Matches());
	}
	return true;
}

// Seed Scale on Realize Builders (2026-12-11): Apply To Bounds fits the scaled box and leaves the mesh unscaled, Scale
// Mesh fits the unscaled bounds and scales the result (the behaviour before).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBuilderRealizeSeedScaleTest,
	"PCGUtils.DynMesh.Builder.Realize.SeedScale", PCGUtilsDynMeshBuilderParityTests::Flags)
bool FPCGUtilsBuilderRealizeSeedScaleTest::RunTest(const FString&)
{
	// A box filling its seed, inset 10 cm on every side.
	UPCGBoxBuilderSettings* Box = NewObject<UPCGBoxBuilderSettings>();
	Box->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
	Box->Fitting.ScaleToFit.ScaleToFit = EPCGUtilsScaleToFit::Fill;
	Box->Fitting.PaddingMin = Box->Fitting.PaddingMax = FVector(10.0);
	const UPCGUtilsDynMeshBuilderFactoryData* Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Box->CreateFactory(nullptr));
	if (!TestNotNull(TEXT("Box Builder"), Builder)) { return false; }

	auto Realize = [&](const FVector& Scale, TOptional<EPCGUtilsDynMeshSeedScaleHandling> SeedScale) -> FBox
	{
		UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
		Seeds->SetNumPoints(1, /*bInitializeValues=*/false);
		Seeds->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPointValueRanges Ranges(Seeds, false);
		FPCGPoint Point{};
		Point.Transform = FTransform(FQuat::Identity, FVector(1000.0, 0.0, 0.0), Scale);
		Point.SetLocalBounds(FBox(FVector(-50.0), FVector(50.0)));
		Ranges.SetFromPoint(0, Point);

		FPCGContext Context;
		FPCGTaggedData& SeedInput = Context.InputData.TaggedData.Emplace_GetRef();
		SeedInput.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
		SeedInput.Data = Seeds;
		FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
		BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
		BuilderInput.Data = Builder;
		if (SeedScale.IsSet())
		{
			PCGUtilsDynMeshBuilderRealization::Realize(&Context, /*bConvertSeedsToLocalSpace=*/false,
				EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Seed Scale test")), nullptr, SeedScale.GetValue());
		}
		else
		{
			// The call older code makes, with no Seed Scale argument.
			PCGUtilsDynMeshBuilderRealization::Realize(&Context, /*bConvertSeedsToLocalSpace=*/false,
				EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Seed Scale test")));
		}
		const UPCGDynamicMeshData* Mesh = Context.OutputData.TaggedData.IsEmpty() ? nullptr : Cast<UPCGDynamicMeshData>(Context.OutputData.TaggedData[0].Data);
		if (!Mesh || !Mesh->GetDynamicMesh()) { return FBox(ForceInit); }
		const UE::Geometry::FAxisAlignedBox3d Bounds = Mesh->GetDynamicMesh()->GetMeshRef().GetBounds(true);
		return FBox(FVector(Bounds.Min), FVector(Bounds.Max));
	};
	auto Near = [](const FBox& Box, const FVector& Min, const FVector& Max) { return Box.IsValid && Box.Min.Equals(Min, 1e-2) && Box.Max.Equals(Max, 1e-2); };

	const FVector Scale(3.0, 1.0, 2.0);
	// Apply To Bounds: the seed box is 300 x 100 x 200, and the 10 cm inset stays 10 cm on every axis.
	const FBox ToBounds = Realize(Scale, EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds);
	TestTrue(FString::Printf(TEXT("Apply To Bounds: box is the scaled seed inset by 10 cm (got %s)"), *ToBounds.ToString()),
		Near(ToBounds, FVector(1000.0 - 140.0, -40.0, -90.0), FVector(1000.0 + 140.0, 40.0, 90.0)));
	// Scale Mesh: the box fits the unscaled seed inset by 10 cm (80 cm), then the seed's scale stretches it, inset included.
	const FBox ScaledMesh = Realize(Scale, EPCGUtilsDynMeshSeedScaleHandling::ScaleMesh);
	TestTrue(FString::Printf(TEXT("Scale Mesh: box is the 80 cm fit scaled by the seed (got %s)"), *ScaledMesh.ToString()),
		Near(ScaledMesh, FVector(1000.0 - 120.0, -40.0, -80.0), FVector(1000.0 + 120.0, 40.0, 80.0)));
	const FBox Legacy = Realize(Scale, {});
	TestTrue(TEXT("A caller that passes no Seed Scale keeps Scale Mesh"), Near(Legacy, ScaledMesh.Min, ScaledMesh.Max));
	// A negative scale keeps a valid box (and no longer mirrors).
	const FBox Negative = Realize(FVector(-3.0, 1.0, 2.0), EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds);
	TestTrue(FString::Printf(TEXT("Apply To Bounds with a negative X scale gives the same box (got %s)"), *Negative.ToString()), Near(Negative, ToBounds.Min, ToBounds.Max));
	// An unscaled seed is the same either way.
	const FBox UnscaledA = Realize(FVector::OneVector, EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds);
	const FBox UnscaledB = Realize(FVector::OneVector, EPCGUtilsDynMeshSeedScaleHandling::ScaleMesh);
	TestTrue(TEXT("Unscaled seed: both modes agree"), Near(UnscaledA, UnscaledB.Min, UnscaledB.Max));

	TestTrue(TEXT("New Realize Builders nodes default to Apply To Bounds"),
		NewObject<UPCGDynMeshRealizeBuildersSettings>()->SeedScale == EPCGUtilsDynMeshSeedScaleHandling::ApplyToBounds);
	return true;
}

#endif
