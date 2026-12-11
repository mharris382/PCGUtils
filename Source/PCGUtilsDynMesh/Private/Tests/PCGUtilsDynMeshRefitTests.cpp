// Copyright Max Harris
// Builder | Refit opt-in overrides (2026-12-11): each fitting setting changes only when ticked on the Refit.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PCGDynMeshRefitBuilder.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Helpers/PCGSettingsHelpers.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "UDynamicMesh.h"

namespace PCGUtilsRefitOptInTests
{
	UPCGPrimitiveBuilderFactoryData* MakeRefitTestBox(const FVector& Dimensions)
	{
		UPCGCreatePrimitiveBoxSettings* Box = NewObject<UPCGCreatePrimitiveBoxSettings>();
		Box->DimensionX = Dimensions.X;
		Box->DimensionY = Dimensions.Y;
		Box->DimensionZ = Dimensions.Z;
		Box->Origin = EGeometryScriptPrimitiveOriginMode::Center;
		UPCGPrimitiveBuilderFactoryData* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Box;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	FPCGUtilsDynMeshBuildContext MakeRefitTestSeed(const FTransform& Transform, const FBox& Bounds)
	{
		FPCGUtilsDynMeshBuildContext Seed;
		Seed.SeedTransform = Transform;
		Seed.SeedLocalBounds = Bounds;
		return Seed;
	}

	/** Runs the node's own CreateFactory, so the test covers how the settings reach the operation. */
	const UPCGDynMeshRefitBuilderData* MakeRefitFromSettings(
		const UPCGDynMeshRefitBuilderSettings* Settings, const UPCGUtilsDynMeshBuilderFactoryData* Source,
		const UPCGUtilsDynMeshBuilderFactoryData* Target = nullptr)
	{
		FPCGContext Context;
		FPCGTaggedData& SourceInput = Context.InputData.TaggedData.Emplace_GetRef();
		SourceInput.Pin = TEXT("Builder");
		SourceInput.Data = Source;
		if (Target)
		{
			FPCGTaggedData& TargetInput = Context.InputData.TaggedData.Emplace_GetRef();
			TargetInput.Pin = TEXT("Target");
			TargetInput.Data = Target;
		}
		return Cast<UPCGDynMeshRefitBuilderData>(Settings->CreateFactory(&Context));
	}

	bool BuildRefitTest(const UPCGUtilsDynMeshBuilderFactoryData* Builder, const FPCGUtilsDynMeshBuildContext& Seed,
		FPCGUtilsDynMeshBuildResult& Out)
	{
		if (!Builder)
		{
			return false;
		}
		const TSharedPtr<FPCGUtilsDynMeshBuilderOperation> Operation = Builder->CreateOperation(nullptr);
		return Operation.IsValid() && Operation->Build(Seed, Out) && Out.IsValid();
	}

	const UE::Geometry::FDynamicMesh3& RefitTestMesh(const FPCGUtilsDynMeshBuildResult& Result)
	{
		return *Result.MeshData->GetDynamicMesh()->GetMeshPtr();
	}

	/** Bounds of the result measured in a rigid frame (scale ignored). */
	FBox RefitTestBoundsIn(const FPCGUtilsDynMeshBuildResult& Result, FTransform Frame)
	{
		Frame.SetScale3D(FVector::OneVector);
		FBox Bounds(ForceInit);
		const UE::Geometry::FDynamicMesh3& Mesh = RefitTestMesh(Result);
		for (const int32 ID : Mesh.VertexIndicesItr())
		{
			Bounds += Frame.InverseTransformPosition(FVector(Mesh.GetVertex(ID)));
		}
		return Bounds;
	}

	/** Every vertex of After equals the vertex with the same ID in Before plus Offset. */
	bool RefitTestAllMovedBy(FAutomationTestBase& Test, const TCHAR* What, const FPCGUtilsDynMeshBuildResult& Before,
		const FPCGUtilsDynMeshBuildResult& After, const FVector& Offset, double Tolerance = 1e-3)
	{
		const UE::Geometry::FDynamicMesh3& A = RefitTestMesh(Before);
		const UE::Geometry::FDynamicMesh3& B = RefitTestMesh(After);
		if (!Test.TestEqual(FString::Printf(TEXT("%s: vertex count"), What), B.VertexCount(), A.VertexCount()))
		{
			return false;
		}
		for (const int32 ID : A.VertexIndicesItr())
		{
			const FVector Delta = FVector(B.GetVertex(ID)) - FVector(A.GetVertex(ID));
			if (!Delta.Equals(Offset, Tolerance))
			{
				Test.AddError(FString::Printf(TEXT("%s: vertex %d moved by %s; expected %s."), What, ID,
					*Delta.ToString(), *Offset.ToString()));
				return false;
			}
		}
		return true;
	}

	/**
	 * The Refit placement as it was before the overrides became opt-in (the code that shipped up to 2026-12-10), kept
	 * here as the reference a migrated node must reproduce: the result is measured in its own Builder frame and placed
	 * by the whole fitting against the padded, scale-baked target.
	 */
	void PreOptInRefitPlacement(const FPCGUtilsFittingDetails& Fitting, const FPCGUtilsDynMeshBuildContext& Seed,
		const FPCGUtilsDynMeshBuildResult& Source, FTransform& OutSourceFrame, FTransform& OutPlacement)
	{
		FTransform TargetFrame = Seed.GetFittingTransform();
		FBox TargetBounds = Seed.GetFittingBounds();
		OutSourceFrame = Source.bHasBuilderFrame ? Source.BuilderFrame : TargetFrame;
		OutSourceFrame.SetScale3D(FVector::OneVector);
		const FBox SourceBounds = RefitTestBoundsIn(Source, OutSourceFrame);
		FPCGUtilsFittingDetails Placement = Fitting;
		PCGUtilsFitting::ApplyPadding(TargetBounds, Placement.PaddingMin, Placement.PaddingMax);
		Placement.PaddingMin = Placement.PaddingMax = FVector::ZeroVector;
		TargetBounds = TargetBounds.TransformBy(FTransform(FQuat::Identity, FVector::ZeroVector, TargetFrame.GetScale3D()));
		TargetFrame.SetScale3D(FVector::OneVector);
		Placement.ComputeLocalTransform(TargetFrame, TargetBounds, SourceBounds, OutPlacement);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitNothingTickedTest, "PCGUtils.DynMesh.Refit.NothingTickedEqualsSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitNothingTickedTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	Leaf->Fitting.Justification.JustifyX.From = EPCGUtilsJustifyFrom::Min;
	Leaf->Fitting.Justification.JustifyX.To = EPCGUtilsJustifyTo::Min;
	Leaf->Fitting.LocalTransform.SetRotation(FQuat(FRotator(0, 30, 0)));
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(
		FTransform(FRotator(15, 35, 5), FVector(300, 100, 70), FVector(2, 3, 0.5)), FBox(FVector(-100), FVector(100)));

	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	// Values that would matter if ticked; none is.
	Settings->ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
	Settings->PaddingMin = FVector(5);
	Settings->PaddingMax = FVector(7);
	Settings->Orientation.AxisOrder = EPCGUtilsAxisOrder::ZYX;
	TestTrue(TEXT("Default target is the seed"), Settings->TargetMode == EPCGUtilsRefitTarget::Seed);
	TestFalse(TEXT("Scale To Fit is not overridden by default"), Settings->bOverrideScaleToFit);
	TestFalse(TEXT("No Justify axis is overridden by default"), Settings->Justification.bDoJustifyX ||
		Settings->Justification.bDoJustifyY || Settings->Justification.bDoJustifyZ);
	TestFalse(TEXT("Padding is not overridden by default"), Settings->bOverridePaddingMin || Settings->bOverridePaddingMax);
	TestFalse(TEXT("Align To Target Frame is off by default"), Settings->bAlignToTargetFrame);

	FPCGUtilsDynMeshBuildResult Before, After;
	if (!TestTrue(TEXT("Source builds"), BuildRefitTest(Leaf, Seed, Before)) ||
		!TestTrue(TEXT("Refit builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, After)))
	{
		return false;
	}
	RefitTestAllMovedBy(*this, TEXT("Nothing ticked"), Before, After, FVector::ZeroVector, 0.0);
	TestTrue(TEXT("Builder frame unchanged"), After.BuilderFrame.Equals(Before.BuilderFrame, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitJustifyZOnlyTest, "PCGUtils.DynMesh.Refit.JustifyZOnlyMovesOnlyZ",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitJustifyZOnlyTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	Leaf->Fitting.Justification.JustifyX.From = EPCGUtilsJustifyFrom::Min;
	Leaf->Fitting.Justification.JustifyX.To = EPCGUtilsJustifyTo::Min;

	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Settings->Justification.bDoJustifyZ = true;
	Settings->Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
	Settings->Justification.JustifyZ.To = EPCGUtilsJustifyTo::Min;
	// Not ticked, so ignored.
	Settings->Justification.JustifyX.From = EPCGUtilsJustifyFrom::Max;
	Settings->Justification.JustifyX.To = EPCGUtilsJustifyTo::Max;

	const FTransform SeedTransforms[2] = {
		FTransform(FQuat::Identity, FVector(300, 200, 100), FVector(1, 1, 2)),
		FTransform(FRotator(20, 35, 10), FVector(300, 200, 100), FVector(1, 1, 2))};
	for (const FTransform& SeedTransform : SeedTransforms)
	{
		const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(SeedTransform, FBox(FVector(-100), FVector(100)));
		FPCGUtilsDynMeshBuildResult Before, After;
		if (!TestTrue(TEXT("Source builds"), BuildRefitTest(Leaf, Seed, Before)) ||
			!TestTrue(TEXT("Refit builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, After)))
		{
			return false;
		}
		const FBox LocalBefore = RefitTestBoundsIn(Before, SeedTransform);
		const FBox LocalAfter = RefitTestBoundsIn(After, SeedTransform);
		// The seed's scaled Z extent is [-200, 200]; Min to Min puts the result's bottom there.
		TestEqual(TEXT("Result bottom lands on the seed bottom"), LocalAfter.Min.Z, -200.0, 1e-3);
		TestTrue(TEXT("Size unchanged"), LocalAfter.GetSize().Equals(LocalBefore.GetSize(), 1e-3));
		TestEqual(TEXT("X position unchanged"), LocalAfter.Min.X, LocalBefore.Min.X, 1e-3);
		TestEqual(TEXT("Y position unchanged"), LocalAfter.Min.Y, LocalBefore.Min.Y, 1e-3);
		const FVector Offset = SeedTransform.GetRotation().GetAxisZ() * (LocalAfter.Min.Z - LocalBefore.Min.Z);
		RefitTestAllMovedBy(*this, TEXT("Justify Z only"), Before, After, Offset);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitScaleZOnlyTest, "PCGUtils.DynMesh.Refit.ScaleToFitZOnlyKeepsXYFill",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitScaleZOnlyTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	// The designer's case: a leaf filling its seed on X, Y and Z.
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(1));
	Leaf->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Leaf->Fitting.ScaleToFit.ScaleToFitX = Leaf->Fitting.ScaleToFit.ScaleToFitY =
		Leaf->Fitting.ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
	const FTransform SeedTransform(FRotator(0, 35, 0), FVector(300, 200, 100));
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(SeedTransform, FBox(FVector(-100), FVector(100)));

	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Settings->bOverrideScaleToFit = true;
	Settings->ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Settings->ScaleToFit.ScaleToFitX = Settings->ScaleToFit.ScaleToFitY = EPCGUtilsScaleToFit::None;
	Settings->ScaleToFit.ScaleToFitZ = EPCGUtilsScaleToFit::Fill;
	// Target Z becomes [-100, 0] (100 tall).
	Settings->bOverridePaddingMax = true;
	Settings->PaddingMax = FVector(0, 0, 100);

	FPCGUtilsDynMeshBuildResult Before, ScaledOnly;
	if (!TestTrue(TEXT("Source builds"), BuildRefitTest(Leaf, Seed, Before)) ||
		!TestTrue(TEXT("Scale-only refit builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, ScaledOnly)))
	{
		return false;
	}
	FBox Local = RefitTestBoundsIn(ScaledOnly, SeedTransform);
	TestEqual(TEXT("X keeps the source's fill"), Local.GetSize().X, 200.0, 1e-3);
	TestEqual(TEXT("Y keeps the source's fill"), Local.GetSize().Y, 200.0, 1e-3);
	TestEqual(TEXT("Z fills the padded target height"), Local.GetSize().Z, 100.0, 1e-3);
	// Z is not justified, so it scales about the result's own pivot (the seed centre for this leaf).
	TestEqual(TEXT("Z scaled about the result's pivot"), Local.GetCenter().Z, 0.0, 1e-3);
	TestTrue(TEXT("X and Y position unchanged"),
		FVector2D(Local.GetCenter().X, Local.GetCenter().Y).Equals(FVector2D::ZeroVector, 1e-3));

	Settings->Justification.bDoJustifyZ = true;
	Settings->Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
	Settings->Justification.JustifyZ.To = EPCGUtilsJustifyTo::Min;
	FPCGUtilsDynMeshBuildResult Justified;
	if (!TestTrue(TEXT("Scale and justify refit builds"),
		BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, Justified)))
	{
		return false;
	}
	Local = RefitTestBoundsIn(Justified, SeedTransform);
	TestEqual(TEXT("Justified Z bottom"), Local.Min.Z, -100.0, 1e-3);
	TestEqual(TEXT("Justified Z top"), Local.Max.Z, 0.0, 1e-3);
	TestEqual(TEXT("X still keeps the source's fill"), Local.GetSize().X, 200.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitPaddingTest, "PCGUtils.DynMesh.Refit.PaddingOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitPaddingTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	const FTransform SeedTransform(FVector(300, 200, 100));
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(SeedTransform, FBox(FVector(-100), FVector(100)));

	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Settings->Justification.bDoJustifyZ = true;
	Settings->Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Max;
	Settings->Justification.JustifyZ.To = EPCGUtilsJustifyTo::Max;
	Settings->PaddingMax = FVector(0, 0, 30);

	FPCGUtilsDynMeshBuildResult Unpadded, Padded;
	if (!TestTrue(TEXT("Unticked padding builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, Unpadded)))
	{
		return false;
	}
	TestEqual(TEXT("Unticked Padding Max is zero padding"), RefitTestBoundsIn(Unpadded, SeedTransform).Max.Z, 100.0, 1e-3);
	Settings->bOverridePaddingMax = true;
	if (!TestTrue(TEXT("Ticked padding builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, Padded)))
	{
		return false;
	}
	TestEqual(TEXT("Ticked Padding Max insets the target top"), RefitTestBoundsIn(Padded, SeedTransform).Max.Z, 70.0, 1e-3);
	Settings->bOverridePaddingMin = true;
	Settings->PaddingMin = FVector(0, 0, 50);
	Settings->Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
	Settings->Justification.JustifyZ.To = EPCGUtilsJustifyTo::Min;
	FPCGUtilsDynMeshBuildResult PaddedMin;
	if (!TestTrue(TEXT("Ticked Padding Min builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, PaddedMin)))
	{
		return false;
	}
	TestEqual(TEXT("Ticked Padding Min insets the target bottom"), RefitTestBoundsIn(PaddedMin, SeedTransform).Min.Z,
		-50.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitTargetModesTest, "PCGUtils.DynMesh.Refit.TargetModes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitTargetModesTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	auto HasTargetPin = [](const UPCGSettings* Settings)
	{
		return Settings->AllInputPinProperties().ContainsByPredicate(
			[](const FPCGPinProperties& Pin) { return Pin.Label == TEXT("Target"); });
	};
	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	TestFalse(TEXT("Seed mode has no Target pin"), HasTargetPin(Settings));
	TestTrue(TEXT("Builder is the first pin"), Settings->AllInputPinProperties()[0].Label == TEXT("Builder"));
	Settings->TargetMode = EPCGUtilsRefitTarget::TargetBuilderIncomingAxes;
	TestTrue(TEXT("Target Builder (Incoming Axes) shows Target"), HasTargetPin(Settings));
	Settings->TargetMode = EPCGUtilsRefitTarget::TargetBuilder;
	TestTrue(TEXT("Target Builder shows Target"), HasTargetPin(Settings));
	TestTrue(TEXT("Target comes after Builder"), Settings->AllInputPinProperties()[1].Label == TEXT("Target"));
	TestTrue(TEXT("Retarget always shows Target"), HasTargetPin(GetDefault<UPCGDynMeshRetargetBuilderSettings>()));
#if WITH_EDITOR
	TestTrue(TEXT("Changing Target Mode is structural"),
		!!(Settings->GetChangeTypeForProperty(GET_MEMBER_NAME_CHECKED(UPCGDynMeshRefitBuilderSettings, TargetMode)) &
			EPCGChangeType::Structural));
#endif

	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	UPCGPrimitiveBuilderFactoryData* Door = MakeRefitTestBox(FVector(40, 80, 120));
	Door->Fitting.LocalTransform.SetTranslation(FVector(25, 0, -30));
	const FTransform SeedTransform(FVector(300, 200, 100));
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(SeedTransform, FBox(FVector(-100), FVector(100)));
	FPCGUtilsDynMeshBuildResult Reference;
	if (!TestTrue(TEXT("Target builds"), BuildRefitTest(Door, Seed, Reference)))
	{
		return false;
	}
	const FBox ReferenceBounds = RefitTestBoundsIn(Reference, FTransform::Identity);

	Settings->bOverrideScaleToFit = true;
	Settings->ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Individual;
	Settings->ScaleToFit.ScaleToFitX = Settings->ScaleToFit.ScaleToFitY = Settings->ScaleToFit.ScaleToFitZ =
		EPCGUtilsScaleToFit::Fill;
	Settings->Justification.bDoJustifyX = Settings->Justification.bDoJustifyY = Settings->Justification.bDoJustifyZ = true;
	const EPCGUtilsRefitTarget Modes[2] = {EPCGUtilsRefitTarget::TargetBuilder, EPCGUtilsRefitTarget::TargetBuilderIncomingAxes};
	for (const EPCGUtilsRefitTarget Mode : Modes)
	{
		Settings->TargetMode = Mode;
		const UPCGDynMeshRefitBuilderData* Data = MakeRefitFromSettings(Settings, Leaf, Door);
		TestTrue(TEXT("Target mode reads the Target pin"), Data && Data->Target == Door);
		FPCGUtilsDynMeshBuildResult Result;
		if (!TestTrue(TEXT("Target refit builds"), BuildRefitTest(Data, Seed, Result)))
		{
			return false;
		}
		const FBox Bounds = RefitTestBoundsIn(Result, FTransform::Identity);
		TestTrue(TEXT("Result fills the target's bounds"),
			Bounds.Min.Equals(ReferenceBounds.Min, 1e-3) && Bounds.Max.Equals(ReferenceBounds.Max, 1e-3));
	}

	// Nothing connected to Target: the seed is used, as before.
	Settings->TargetMode = EPCGUtilsRefitTarget::TargetBuilder;
	FPCGUtilsDynMeshBuildResult Unconnected;
	if (TestTrue(TEXT("Unconnected target refit builds"),
		BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, Unconnected)))
	{
		const FBox Bounds = RefitTestBoundsIn(Unconnected, FTransform::Identity);
		TestTrue(TEXT("Unconnected target fills the seed"),
			Bounds.Min.Equals(FVector(200, 100, 0), 1e-3) && Bounds.Max.Equals(FVector(400, 300, 200), 1e-3));
	}

	// Seed mode ignores data on Target, which it has no pin for.
	Settings->TargetMode = EPCGUtilsRefitTarget::Seed;
	const UPCGDynMeshRefitBuilderData* SeedData = MakeRefitFromSettings(Settings, Leaf, Door);
	TestTrue(TEXT("Seed mode reads no Target"), SeedData && SeedData->Target == nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitLegacyMigrationTest, "PCGUtils.DynMesh.Refit.SavedBeforeOptInBehavesAsBefore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitLegacyMigrationTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	// A source whose Builder frame is turned away from the seed, so the old re-seating onto the seed frame shows.
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	Leaf->Fitting.LocalTransform.SetRotation(FQuat(FRotator(0, 30, 0)));
	Leaf->Fitting.Justification.JustifyY.From = EPCGUtilsJustifyFrom::Max;
	Leaf->Fitting.Justification.JustifyY.To = EPCGUtilsJustifyTo::Max;
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(
		FTransform(FRotator(10, 35, 0), FVector(300, 100, 70), FVector(2, 3, 0.5)), FBox(FVector(-100), FVector(100)));

	// As an older node would have saved it: the whole fitting, Justify X off, Use Target Frame on.
	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Settings->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::Uniform;
	Settings->Fitting.ScaleToFit.ScaleToFit = EPCGUtilsScaleToFit::Min;
	Settings->Fitting.Justification.bDoJustifyX = false;
	Settings->Fitting.Justification.JustifyZ.From = EPCGUtilsJustifyFrom::Min;
	Settings->Fitting.Justification.JustifyZ.To = EPCGUtilsJustifyTo::Min;
	Settings->Fitting.PaddingMin = FVector(5, 0, 10);
	Settings->Fitting.PaddingMax = FVector(0, 15, 0);
	Settings->Fitting.LocalTransform.SetTranslation(FVector(3, 4, 5));
	Settings->ApplyLegacyWholeFitting();

	TestTrue(TEXT("Every override is on"),
		Settings->bOverrideScaleToFit && Settings->bOverridePaddingMin && Settings->bOverridePaddingMax);
	TestTrue(TEXT("Justify axes keep their saved on/off"), !Settings->Justification.bDoJustifyX &&
		Settings->Justification.bDoJustifyY && Settings->Justification.bDoJustifyZ);
	TestTrue(TEXT("Use Target Frame becomes Target Builder"), Settings->TargetMode == EPCGUtilsRefitTarget::TargetBuilder);
	TestTrue(TEXT("Align To Target Frame is on"), Settings->bAlignToTargetFrame);

	FPCGUtilsDynMeshBuildResult Source, Migrated;
	if (!TestTrue(TEXT("Source builds"), BuildRefitTest(Leaf, Seed, Source)) ||
		!TestTrue(TEXT("Migrated refit builds"), BuildRefitTest(MakeRefitFromSettings(Settings, Leaf), Seed, Migrated)))
	{
		return false;
	}
	FTransform SourceFrame, Placement;
	PreOptInRefitPlacement(Settings->Fitting, Seed, Source, SourceFrame, Placement);
	const UE::Geometry::FDynamicMesh3& A = RefitTestMesh(Source);
	const UE::Geometry::FDynamicMesh3& B = RefitTestMesh(Migrated);
	bool bAllMatch = true;
	for (const int32 ID : A.VertexIndicesItr())
	{
		const FVector Expected = Placement.TransformPosition(SourceFrame.InverseTransformPosition(FVector(A.GetVertex(ID))));
		if (!Expected.Equals(FVector(B.GetVertex(ID)), 1e-3))
		{
			AddError(FString::Printf(TEXT("Vertex %d is at %s; the pre-opt-in Refit put it at %s."), ID,
				*FVector(B.GetVertex(ID)).ToString(), *Expected.ToString()));
			bAllMatch = false;
			break;
		}
	}
	TestTrue(TEXT("Migrated node places every vertex as before"), bAllMatch);
	TestTrue(TEXT("Migrated node reports the same Builder frame"),
		Migrated.BuilderFrame.GetLocation().Equals(Placement.GetLocation(), 1e-3) &&
		Migrated.BuilderFrame.GetRotation().Equals(Placement.GetRotation(), 1e-6));

	UPCGDynMeshRefitBuilderSettings* IncomingAxes = NewObject<UPCGDynMeshRefitBuilderSettings>();
	IncomingAxes->bUseTargetFrame = false;
	IncomingAxes->ApplyLegacyWholeFitting();
	TestTrue(TEXT("Use Target Frame off becomes Target Builder (Incoming Axes)"),
		IncomingAxes->TargetMode == EPCGUtilsRefitTarget::TargetBuilderIncomingAxes);

	UPCGDynMeshRetargetBuilderSettings* Retarget = NewObject<UPCGDynMeshRetargetBuilderSettings>();
	Retarget->ApplyLegacyWholeFitting();
	TestFalse(TEXT("Retarget is not migrated"), Retarget->bOverrideScaleToFit || Retarget->bAlignToTargetFrame);
	return true;
}

namespace PCGUtilsRefitOptInTests
{
	TSet<FName> RefitOverrideLabels(const UPCGSettings* Settings)
	{
		TSet<FName> Labels;
		for (const FPCGSettingsOverridableParam& Param : Settings->OverridableParams())
		{
			Labels.Add(Param.Label);
		}
		return Labels;
	}

	/** Writes Value into the top-level setting the override labelled Label targets, as a wired override would. */
	bool WriteRefitOverride(UPCGSettings* Settings, FName Label, const FVector& Value)
	{
		for (const FPCGSettingsOverridableParam& Param : Settings->OverridableParams())
		{
			if (Param.Label == Label && Param.Properties.Num() == 1)
			{
				if (const FStructProperty* Property = CastField<FStructProperty>(Param.Properties[0]);
					Property && Property->Struct == TBaseStructure<FVector>::Get())
				{
					*Property->ContainerPtrToValuePtr<FVector>(Settings) = Value;
					return true;
				}
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsRefitOverridePinsTest, "PCGUtils.DynMesh.Refit.SavedOverridePinsStillResolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsRefitOverridePinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsRefitOptInTests;
	// The override labels the Refit node had before 2026-12-11. Members of the old Fitting struct are labelled with
	// their own name; the Justify From/To members clash across the three axes, so PCG labels them with their full path,
	// which started with "Fitting/".
	TArray<FName> OldLabels = {TEXT("ScaleToFitMode"), TEXT("ScaleToFit"), TEXT("ScaleToFitX"), TEXT("ScaleToFitY"),
		TEXT("ScaleToFitZ"), TEXT("bDoJustifyX"), TEXT("bDoJustifyY"), TEXT("bDoJustifyZ"), TEXT("PaddingMin"),
		TEXT("PaddingMax"), TEXT("LocalTransform"), TEXT("Orientation/AxisOrder"), TEXT("Orientation/RotationConstruction"),
		TEXT("TargetOrientation/AxisOrder"), TEXT("TargetOrientation/RotationConstruction"), TEXT("TargetPaddingMin"),
		TEXT("TargetPaddingMax"), TEXT("bUseTargetFrame")};
	for (const TCHAR* Axis : {TEXT("JustifyX"), TEXT("JustifyY"), TEXT("JustifyZ")})
	{
		for (const TCHAR* Member : {TEXT("From"), TEXT("FromValue"), TEXT("To"), TEXT("ToValue")})
		{
			OldLabels.Add(FName(FString::Printf(TEXT("Fitting/Justification/%s/%s"), Axis, Member)));
		}
	}

#if WITH_EDITOR
	// Cross-check the Fitting part of that list with the engine's own label rule, run on the fitting struct the old node
	// held as "Fitting" (a clashing member's label is then its path under Fitting).
	{
		PCGSettingsHelpers::FPCGGetAllOverridableParamsConfig Config;
		Config.bExtractArrays = true;
		Config.MaxContainersNum = 1;
		Config.ShouldKeepPropertyFunc = [](const FProperty* Property, int32 Depth)
		{
			if (Property->HasMetaData(PCGObjectMetadata::Overridable))
			{
				return true;
			}
			if (Property->HasMetaData(PCGObjectMetadata::NotOverridable) || !Property->HasAnyPropertyFlags(CPF_Edit))
			{
				return false;
			}
			return Depth > 0;
		};
		int32 FittingLabels = 0;
		for (const FPCGSettingsOverridableParam& Param :
			PCGSettingsHelpers::GetAllOverridableParams(FPCGUtilsFittingDetails::StaticStruct(), Config))
		{
			// FPCGSettingsOverridableParam::GetPropertyPath is not exported; it joins the names with "/".
			const FString Path = FString::JoinBy(Param.PropertiesNames, TEXT("/"), [](FName Name) { return Name.ToString(); });
			const FName Label = Param.bHasNameClash ? FName(TEXT("Fitting/") + Path) : Param.Label;
			TestTrue(*FString::Printf(TEXT("Engine label %s of the old Fitting is in the old label list"), *Label.ToString()),
				OldLabels.Contains(Label));
			++FittingLabels;
		}
		TestEqual(TEXT("The old Fitting exposed 23 overrides"), FittingLabels, 23);
	}
#endif

	UPCGDynMeshRefitBuilderSettings* Settings = NewObject<UPCGDynMeshRefitBuilderSettings>();
	const TSet<FName> NewLabels = RefitOverrideLabels(Settings);
	TMap<FName, FName> Renames;
	for (const TPair<FName, FName>& Rename : UPCGDynMeshRefitBuilderSettings::GetLegacyOverridePinRenames())
	{
		Renames.Add(Rename.Key, Rename.Value);
	}
	for (const FName Old : OldLabels)
	{
		const FName* Renamed = Renames.Find(Old);
		const FName Now = Renamed ? *Renamed : Old;
		TestTrue(*FString::Printf(TEXT("Old override %s resolves to %s on the new node"), *Old.ToString(), *Now.ToString()),
			NewLabels.Contains(Now));
	}
	for (const TPair<FName, FName>& Rename : Renames)
	{
		TestFalse(*FString::Printf(TEXT("Renamed label %s is not still a label"), *Rename.Key.ToString()),
			NewLabels.Contains(Rename.Key));
	}

	// A value arriving on Padding Max on a migrated node (all overrides on) changes the result.
	UPCGPrimitiveBuilderFactoryData* Leaf = MakeRefitTestBox(FVector(10, 20, 60));
	const FTransform SeedTransform(FVector(300, 200, 100));
	const FPCGUtilsDynMeshBuildContext Seed = MakeRefitTestSeed(SeedTransform, FBox(FVector(-100), FVector(100)));
	UPCGDynMeshRefitBuilderSettings* Migrated = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Migrated->ApplyLegacyWholeFitting();
	FPCGUtilsDynMeshBuildResult Before, After;
	if (!TestTrue(TEXT("Migrated node builds"), BuildRefitTest(MakeRefitFromSettings(Migrated, Leaf), Seed, Before)))
	{
		return false;
	}
	TestTrue(TEXT("PaddingMax override reaches the migrated node"),
		WriteRefitOverride(Migrated, TEXT("PaddingMax"), FVector(0, 0, 30)));
	if (!TestTrue(TEXT("Overridden migrated node builds"), BuildRefitTest(MakeRefitFromSettings(Migrated, Leaf), Seed, After)))
	{
		return false;
	}
	// Centre to centre on a target whose top moved from 100 to 70: the centre drops by 15.
	TestEqual(TEXT("Padding Max override moves the migrated result"),
		RefitTestBoundsIn(After, SeedTransform).GetCenter().Z - RefitTestBoundsIn(Before, SeedTransform).GetCenter().Z,
		-15.0, 1e-3);

	// On a new node the same wire does nothing while Padding Max is not ticked.
	UPCGDynMeshRefitBuilderSettings* Fresh = NewObject<UPCGDynMeshRefitBuilderSettings>();
	Fresh->Justification.bDoJustifyZ = true;
	FPCGUtilsDynMeshBuildResult Unticked;
	TestTrue(TEXT("PaddingMax override reaches the new node"), WriteRefitOverride(Fresh, TEXT("PaddingMax"), FVector(0, 0, 30)));
	if (TestTrue(TEXT("New node builds"), BuildRefitTest(MakeRefitFromSettings(Fresh, Leaf), Seed, Unticked)))
	{
		TestEqual(TEXT("Unticked Padding Max ignores the wired value"),
			RefitTestBoundsIn(Unticked, SeedTransform).GetCenter().Z, 0.0, 1e-3);
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
