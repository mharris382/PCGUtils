// Copyright Max Harris
//
// The tests that used Select | NOT / AND from inside PCGUtilsDynMesh and PCGUtilsPainter, moved here with the node on
// 2026-12-09 (those modules cannot see PCGUtilsSelectors). Automation names and meaning are unchanged:
//   PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDeleteExtrude and .BoundSelectors (from PCGUtilsDynMeshBuilderParityTests.cpp),
//   the composite Selector case of PCGUtils.Painter.SelectionSwitch.Branches, now PCGUtils.Selectors.Compound.DynMeshInPainterSwitch.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Compound/PCGDynMeshCompoundSelector.h"
#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/Painters/PCGDynMeshSelectionPainterSwitch.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Selections/PCGSelectDynamicMeshTriangles.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDeleteDynamicMeshSelection.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Factories/PCGUtilsDynMeshResultSelectionFactory.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"

namespace PCGUtilsSelectorsDynMeshParityTests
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

	UPCGDynMeshCompoundSelectorData* Not(const UPCGUtilsDynMeshSelectionFactoryData* Child)
	{
		UPCGDynMeshCompoundSelectorData* Factory = NewObject<UPCGDynMeshCompoundSelectorData>();
		Factory->Mode = EPCGUtilsCompoundSelectorMode::Not;
		Factory->ChildFactories.Add(Child);
		return Factory;
	}

	FStep MakeStep(UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr)
	{
		FStep Step;
		Step.Settings = Settings;
		Step.Selector = Selector;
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsParityDesignerStarExtrudeTest,
	"PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDeleteExtrude", PCGUtilsSelectorsDynMeshParityTests::Flags)
bool FPCGUtilsSelectorsParityDesignerStarExtrudeTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsDynMeshParityTests;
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

// Select | Bind and bound compositors in Builder chains (2026-12-07). A bound Selector selects exactly what its rule
// does, so a chain wired with Selectors bound to the leaf Builder must (1) still give the same mesh as the realised
// wiring and (2) give the same mesh as the same chain wired with the plain rules.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsParityBoundSelectorsTest,
	"PCGUtils.DynMesh.BuilderParity.BoundSelectors", PCGUtilsSelectorsDynMeshParityTests::Flags)
bool FPCGUtilsSelectorsParityBoundSelectorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsSelectorsDynMeshParityTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Star = StarBuilder();
	const UPCGData* Targets[] = { Star };
	for (const FDeleteVariant& Variant : DeleteVariants())
	{
		const UPCGDynMeshNormalSelectionFactoryData* Up = ByNormal(FVector::UpVector, 0.9);
		const UPCGDynMeshNormalSelectionFactoryData* DeleteRule = Variant.Make();
		// Bind on the Builder, and a bound NOT (a compositor with a bound input) for the Extrude.
		const UPCGUtilsDynMeshSelectionFactoryData* BoundUp = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, Up, Targets, TEXT("Bind"));
		const UPCGUtilsDynMeshSelectionFactoryData* BoundDelete = PCGUtilsDynMeshBoundSelectors::Bind(nullptr, DeleteRule, Targets, TEXT("Bind"));
		UPCGDynMeshCompoundSelectorData* NotOfBound = Not(BoundDelete);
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

// A composite Selector (AND of two Face-native triangle predicates) drives a Painter switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsSelectorsCompoundPainterSwitchTest,
	"PCGUtils.Selectors.Compound.DynMeshInPainterSwitch", PCGUtilsSelectorsDynMeshParityTests::Flags)
bool FPCGUtilsSelectorsCompoundPainterSwitchTest::RunTest(const FString&)
{
	using namespace UE::Geometry;
	// Flat quad (tri normal +Z, verts 0..3) and a wall quad (tri normal +X, verts 4..7), disconnected.
	FDynamicMesh3 Mesh;
	TArray<int32> Flat, Wall;
	{
		const int32 F0 = Mesh.AppendVertex(FVector3d(0, 0, 0));
		const int32 F1 = Mesh.AppendVertex(FVector3d(10, 0, 0));
		const int32 F2 = Mesh.AppendVertex(FVector3d(10, 10, 0));
		const int32 F3 = Mesh.AppendVertex(FVector3d(0, 10, 0));
		Mesh.AppendTriangle(F0, F1, F2);
		Mesh.AppendTriangle(F0, F2, F3);
		Flat = { F0, F1, F2, F3 };
		const int32 W0 = Mesh.AppendVertex(FVector3d(1000, 0, 0));
		const int32 W1 = Mesh.AppendVertex(FVector3d(1000, 10, 0));
		const int32 W2 = Mesh.AppendVertex(FVector3d(1000, 10, 10));
		const int32 W3 = Mesh.AppendVertex(FVector3d(1000, 0, 10));
		Mesh.AppendTriangle(W0, W1, W2);
		Mesh.AppendTriangle(W0, W2, W3);
		Wall = { W0, W1, W2, W3 };
		Mesh.EnableVertexNormals(FVector3f::UnitZ());
		for (const int32 VID : Flat) { Mesh.SetVertexNormal(VID, FVector3f(0, 0, 1)); }
		for (const int32 VID : Wall) { Mesh.SetVertexNormal(VID, FVector3f(1, 0, 0)); }
	}
	UPCGDynamicMeshData* MeshData = NewObject<UPCGDynamicMeshData>();
	MeshData->Initialize(FDynamicMesh3(Mesh));
	const FPCGUtilsDynMeshPainterEvaluationContext Context(MeshData, Mesh, FTransform::Identity, 0, 1, /*bIsNativeDynMeshTarget=*/true);

	UPCGSelectDynamicMeshTrianglesFactoryData* FaceSelector = NewObject<UPCGSelectDynamicMeshTrianglesFactoryData>();
	FaceSelector->Mode = EPCGDynamicMeshTriangleSelectionMode::FaceNormal;
	FaceSelector->ReferenceNormal = FVector::UpVector;
	FaceSelector->MinimumDotProduct = 0.5;
	UPCGSelectDynamicMeshTrianglesFactoryData* FaceSelector2 = NewObject<UPCGSelectDynamicMeshTrianglesFactoryData>();
	FaceSelector2->Mode = EPCGDynamicMeshTriangleSelectionMode::FaceNormal;
	FaceSelector2->ReferenceNormal = FVector::UpVector;
	FaceSelector2->MinimumDotProduct = 0.0; // permissive: both selectors must agree for AND to select

	UPCGDynMeshCompoundSelectorData* AndGroup = NewObject<UPCGDynMeshCompoundSelectorData>();
	AndGroup->Mode = EPCGUtilsCompoundSelectorMode::And;
	AndGroup->ChildFactories = { FaceSelector, FaceSelector2 };

	UPCGDynMeshSelectionPainterSwitchFactoryData* Switch = NewObject<UPCGDynMeshSelectionPainterSwitchFactoryData>();
	Switch->Selector = AndGroup;
	Switch->SelectedSource = EPCGUtilsPainterBranchSource::Constant;
	Switch->SelectedConstant = 1.0f;
	Switch->UnselectedSource = EPCGUtilsPainterBranchSource::Constant;
	Switch->UnselectedConstant = 0.0f;

	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Op = Switch->CreateOperation(nullptr);
	if (!Op || !Op->Initialize(Context) || !Op->Prepare(Context))
	{
		Op.Reset();
	}
	if (!TestNotNull(TEXT("Composite (AND) Selector switch prepared"), Op.Get()))
	{
		return false;
	}
	auto EvalScalar = [&Op](int32 VertexID)
	{
		FPCGUtilsDynMeshPainterSample Sample;
		Sample.VertexID = VertexID;
		Sample.LocalPosition = FVector(0, 0, 50);
		Sample.WorldPosition = Sample.LocalPosition;
		return Op->Evaluate(Sample).Scalar;
	};
	for (const int32 VID : Flat) { TestEqual(TEXT("Flat verts pass both predicates"), EvalScalar(VID), 1.0f); }
	for (const int32 VID : Wall) { TestEqual(TEXT("Wall verts fail the AND"), EvalScalar(VID), 0.0f); }
	return true;
}

#endif
