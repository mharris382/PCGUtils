// Copyright Max Harris

// Builder performance (2026-12-07 regression, "PCGUtils Selector and Builder Overhaul", "Performance regression"):
// a Star Builder chain with one Bevel Edges took 41 s once Realize Builders was switched to Single output. The cost was
// Clamp Overlap (Per Vertex) on one mesh holding every seed's shape: its restore pass re-checked the whole mesh per trial.
//
// PCGUtilsPerf.Builder.BevelRealizeScaling logs wall time per stage for 1..300 seeds in each output mode, Bevel as a
// Builder and on realised meshes, with the old full restore check for comparison (pcgutils.AmountClamp.FullRestoreCheck),
// and the Inspect/Debug display of the Builder. PCGUtils.DynMesh.Perf.BevelClampScalesLinearly is the guard (a ratio, so
// it does not flake on a slow machine); BevelClampLocalRestoreMatchesFull proves the fast pass gives the same geometry.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DataVisualizations/PCGUtilsDynMeshDisplay.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"
#include "Elements/Selections/PCGDynMeshFaceAngleSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshBuilderPerfTests
{
	const UPCGUtilsDynMeshBuilderFactoryData* PerfStarBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	}

	const UPCGUtilsDynMeshBuilderFactoryData* PerfBoxBuilder()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGBoxBuilderSettings>()->CreateFactory(nullptr));
	}

	const UPCGUtilsDynMeshSelectionFactoryData* PerfUpSelector()
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		return Factory;
	}

	const UPCGUtilsDynMeshSelectionFactoryData* PerfSharpEdgeSelector()
	{
		// Default By Face Angle: the edges between faces that meet at an angle (sharp edges).
		return NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>();
	}

	struct FPerfNodeOutput
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Builder = nullptr;
		const UPCGUtilsDynMeshSelectionFactoryData* Result = nullptr;
	};

	/** Runs Bevel Edges on a Builder with Selector on its Selector pin, as the graph would. */
	FPerfNodeOutput PerfBevel(const UPCGUtilsDynMeshBuilderFactoryData* Leaf, const UPCGUtilsDynMeshSelectionFactoryData* Selector, double Distance)
	{
		UPCGBevelEdgesSettings* Settings = NewObject<UPCGBevelEdgesSettings>();
		Settings->BevelDistance.Constant = Distance;
		// Off, as before it became on by default (2026-12-11), so the measured work is unchanged.
		Settings->bFilterByFaceAngle = false;
		FPCGDataCollection Input;
		FPCGTaggedData& Main = Input.TaggedData.Emplace_GetRef();
		Main.Data = Leaf;
		Main.Pin = PCGPinConstants::DefaultInputLabel;
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
		{
			if (Pin.AllowedTypes.Intersects(FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh))) { Main.Pin = Pin.Label; break; }
		}
		FPCGTaggedData& SelectorInput = Input.TaggedData.Emplace_GetRef();
		SelectorInput.Data = Selector;
		SelectorInput.Pin = PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		Input.TaggedData.Emplace_GetRef().Data = Settings;

		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16 && !Element->Execute(Context.Get()); ++Attempt) {}

		FPerfNodeOutput Output;
		for (const FPCGTaggedData& Data : Context->OutputData.TaggedData)
		{
			if (!Output.Builder) { Output.Builder = Cast<UPCGUtilsDynMeshBuilderFactoryData>(Data.Data); }
			if (Data.Pin == PCGUtilsDynMeshTopologyProcessConstants::ResultSelectorPin)
			{
				Output.Result = Cast<UPCGUtilsDynMeshSelectionFactoryData>(Data.Data);
			}
		}
		return Output;
	}

	UPCGPointArrayData* PerfSeeds(int32 Count)
	{
		UPCGPointArrayData* Seeds = NewObject<UPCGPointArrayData>();
		Seeds->SetNumPoints(Count, /*bInitializeValues=*/false);
		Seeds->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGPointValueRanges Ranges(Seeds, false);
		const int32 Side = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<double>(Count))));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FPCGPoint Point{};
			Point.Transform = FTransform(FRotator(0.0, Index * 13.0, 0.0), FVector((Index % Side) * 200.0, (Index / Side) * 200.0, 0.0));
			Point.SetLocalBounds(FBox(FVector(-50.0), FVector(50.0)));
			Ranges.SetFromPoint(Index, Point);
		}
		return Seeds;
	}

	struct FPerfRealized
	{
		double Seconds = 0.0;
		int32 Outputs = 0;
		int32 Triangles = 0;
	};

	FPerfRealized PerfRealize(const UPCGUtilsDynMeshBuilderFactoryData* Builder, int32 SeedCount, EPCGUtilsDynMeshBuilderOutputMode Mode,
		TArray<FPCGTaggedData>* OutMeshes = nullptr)
	{
		FPCGContext Context;
		FPCGTaggedData& Seeds = Context.InputData.TaggedData.Emplace_GetRef();
		Seeds.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
		Seeds.Data = PerfSeeds(SeedCount);
		FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
		BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
		BuilderInput.Data = Builder;

		const double Start = FPlatformTime::Seconds();
		PCGUtilsDynMeshBuilderRealization::Realize(&Context, /*bConvertSeedsToLocalSpace=*/false, Mode, FText::FromString(TEXT("Perf")));
		FPerfRealized Result;
		Result.Seconds = FPlatformTime::Seconds() - Start;
		for (const FPCGTaggedData& Output : Context.OutputData.TaggedData)
		{
			const UPCGDynamicMeshData* Mesh = Cast<UPCGDynamicMeshData>(Output.Data);
			if (!Mesh || !Mesh->GetDynamicMesh()) { continue; }
			++Result.Outputs;
			Result.Triangles += Mesh->GetDynamicMesh()->GetMeshPtr()->TriangleCount();
			if (OutMeshes) { OutMeshes->Add(Output); }
		}
		return Result;
	}

	/** Bevel Edges on realised meshes (every mesh one input of one node run), with Selector. Returns seconds and output triangles. */
	FPerfRealized PerfBevelRealized(const TArray<FPCGTaggedData>& Meshes, const UPCGUtilsDynMeshSelectionFactoryData* Selector, double Distance,
		bool bClampOverlap = true, TArray<const UPCGDynamicMeshData*>* OutMeshes = nullptr)
	{
		UPCGBevelEdgesSettings* Settings = NewObject<UPCGBevelEdgesSettings>();
		Settings->BevelDistance.Constant = Distance;
		Settings->bClampOverlap = bClampOverlap;
		// Off, as before it became on by default (2026-12-11): the clamp acts on the flat cap edges the up Selector picks.
		Settings->bFilterByFaceAngle = false;
		FName MainPin = PCGPinConstants::DefaultInputLabel;
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
		{
			if (Pin.AllowedTypes.Intersects(FPCGDataTypeIdentifier(EPCGDataType::DynamicMesh))) { MainPin = Pin.Label; break; }
		}
		FPCGDataCollection Input;
		for (const FPCGTaggedData& Mesh : Meshes)
		{
			FPCGTaggedData& Main = Input.TaggedData.Add_GetRef(Mesh);
			Main.Pin = MainPin;
		}
		FPCGTaggedData& SelectorInput = Input.TaggedData.Emplace_GetRef();
		SelectorInput.Data = Selector;
		SelectorInput.Pin = PCGUtilsDynMeshProcessConstants::SelectionFactoryInputPin;
		Input.TaggedData.Emplace_GetRef().Data = Settings;

		const double Start = FPlatformTime::Seconds();
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Attempt = 0; Attempt < 16 && !Element->Execute(Context.Get()); ++Attempt) {}
		FPerfRealized Result;
		Result.Seconds = FPlatformTime::Seconds() - Start;
		for (const FPCGTaggedData& Output : Context->OutputData.TaggedData)
		{
			const UPCGDynamicMeshData* Mesh = Cast<UPCGDynamicMeshData>(Output.Data);
			if (!Mesh || !Mesh->GetDynamicMesh()) { continue; }
			++Result.Outputs;
			Result.Triangles += Mesh->GetDynamicMesh()->GetMeshPtr()->TriangleCount();
			if (OutMeshes) { OutMeshes->Add(Mesh); }
		}
		return Result;
	}

	void PerfSetFullRestoreCheck(bool bFull)
	{
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("pcgutils.AmountClamp.FullRestoreCheck")))
		{
			Variable->Set(bFull ? 1 : 0, ECVF_SetByCode);
		}
	}

	const TCHAR* ModeName(EPCGUtilsDynMeshBuilderOutputMode Mode)
	{
		return Mode == EPCGUtilsDynMeshBuilderOutputMode::Single ? TEXT("Single") : TEXT("PerSeed");
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPerfBuilderBevelRealizeScaling,
	"PCGUtilsPerf.Builder.BevelRealizeScaling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPCGUtilsPerfBuilderBevelRealizeScaling::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderPerfTests;
	// Logged as it goes, so a run cut short by a timeout still shows every stage it finished.
	auto PerfLog = [this](const FString& Line) { UE_LOG(LogTemp, Display, TEXT("%s"), *Line); AddInfo(Line); };
	struct FCase { const TCHAR* Name; const UPCGUtilsDynMeshBuilderFactoryData* Leaf; const UPCGUtilsDynMeshSelectionFactoryData* Selector; double Distance; int32 MaxSeeds; int32 MaxSeedsFullCheck; };
	const FCase Cases[] = {
		{ TEXT("Star -> Bevel 1 [By Normal up]"), PerfStarBuilder(), PerfUpSelector(), 1.0, 300, 0 },
		{ TEXT("Star -> Bevel 1 [By Face Angle]"), PerfStarBuilder(), PerfSharpEdgeSelector(), 1.0, 300, 0 },
		{ TEXT("Box -> Bevel 1 [By Face Angle]"), PerfBoxBuilder(), PerfSharpEdgeSelector(), 1.0, 300, 0 },
		{ TEXT("Star -> Bevel 10 [By Normal up]"), PerfStarBuilder(), PerfUpSelector(), 10.0, 300, 10 },
		{ TEXT("Star -> Bevel 10 [By Face Angle]"), PerfStarBuilder(), PerfSharpEdgeSelector(), 10.0, 300, 10 },
		{ TEXT("Star -> Bevel 30 [By Face Angle]"), PerfStarBuilder(), PerfSharpEdgeSelector(), 30.0, 300, 10 },
	};
	for (const FCase& Case : Cases)
	{
		double Start = FPlatformTime::Seconds();
		const FPerfNodeOutput Bevel = PerfBevel(Case.Leaf, Case.Selector, Case.Distance);
		const double BevelNodeSeconds = FPlatformTime::Seconds() - Start;
		if (!TestNotNull(FString::Printf(TEXT("%s: Bevel Edges emitted a Builder"), Case.Name), Bevel.Builder)) { continue; }

		Start = FPlatformTime::Seconds();
		const PCGUtilsDynMeshDisplay::FDisplay BuilderDisplay = PCGUtilsDynMeshDisplay::BuildDisplay(Bevel.Builder);
		const double BuilderDisplaySeconds = FPlatformTime::Seconds() - Start;
		double ResultDisplaySeconds = 0.0;
		int32 ResultRows = 0;
		if (Bevel.Result)
		{
			Start = FPlatformTime::Seconds();
			const PCGUtilsDynMeshDisplay::FDisplay ResultDisplay = PCGUtilsDynMeshDisplay::BuildDisplay(Bevel.Result);
			ResultDisplaySeconds = FPlatformTime::Seconds() - Start;
			ResultRows = ResultDisplay.Elements.Num();
			Start = FPlatformTime::Seconds();
			PCGUtilsDynMeshDisplay::MakeTable(ResultDisplay);
			ResultDisplaySeconds += FPlatformTime::Seconds() - Start;
		}
		PerfLog(FString::Printf(TEXT("PERF %s: Bevel node %.3f ms; display Builder %.3f ms (%d rows), Result %.3f ms (%d rows)"),
			Case.Name, BevelNodeSeconds * 1000.0, BuilderDisplaySeconds * 1000.0, BuilderDisplay.Elements.Num(), ResultDisplaySeconds * 1000.0, ResultRows));

		for (const EPCGUtilsDynMeshBuilderOutputMode Mode : { EPCGUtilsDynMeshBuilderOutputMode::PerSeed, EPCGUtilsDynMeshBuilderOutputMode::Single })
		{
			for (const int32 Seeds : { 1, 10, 30, 100, 300 })
			{
				// FullCheck 1 is Clamp Overlap's restore pass as it was before the 2026-12-07 fix (whole-mesh re-check per trial).
				for (const int32 FullCheck : { 1, 0 })
				{
					if (Seeds > (FullCheck ? Case.MaxSeedsFullCheck : Case.MaxSeeds)) { continue; }
					const TCHAR* Path = FullCheck ? TEXT(" [full restore check]") : TEXT("");
					PerfSetFullRestoreCheck(FullCheck != 0);
					TArray<FPCGTaggedData> LeafMeshes;
					const FPerfRealized Leaf = PerfRealize(Case.Leaf, Seeds, Mode, &LeafMeshes);
					const FPerfRealized Chain = PerfRealize(Bevel.Builder, Seeds, Mode);
					PerfLog(FString::Printf(TEXT("PERF %s %s seeds=%d%s: leaf only %.3f ms (%d tris), chain %.3f ms (%d outputs, %d tris)"),
						Case.Name, ModeName(Mode), Seeds, Path, Leaf.Seconds * 1000.0, Leaf.Triangles, Chain.Seconds * 1000.0, Chain.Outputs, Chain.Triangles));
					const FPerfRealized After = PerfBevelRealized(LeafMeshes, Case.Selector, Case.Distance);
					PerfLog(FString::Printf(TEXT("PERF %s %s seeds=%d%s: Realize THEN Bevel %.3f ms (%d outputs, %d tris)"),
						Case.Name, ModeName(Mode), Seeds, Path, After.Seconds * 1000.0, After.Outputs, After.Triangles));
				}
				PerfSetFullRestoreCheck(false);
			}
		}
	}
	return true;
}

namespace PCGUtilsDynMeshBuilderPerfTests
{
	/** The guard's case: Star seeds, Bevel Edges 10 [facing up] with Clamp Overlap (Per Vertex), which clamps the star's tips. */
	const UPCGDynamicMeshData* PerfMergedClampedBevel(int32 Seeds, bool bClampOverlap, double* OutSeconds = nullptr)
	{
		TArray<FPCGTaggedData> Merged;
		PerfRealize(PerfStarBuilder(), Seeds, EPCGUtilsDynMeshBuilderOutputMode::Single, &Merged);
		TArray<const UPCGDynamicMeshData*> Out;
		const FPerfRealized Bevel = PerfBevelRealized(Merged, PerfUpSelector(), 10.0, bClampOverlap, &Out);
		if (OutSeconds) { *OutSeconds = Bevel.Seconds; }
		return Out.IsEmpty() ? nullptr : Out[0];
	}

	const UE::Geometry::FDynamicMesh3* PerfGeometry(const UPCGDynamicMeshData* Data)
	{
		return Data && Data->GetDynamicMesh() ? Data->GetDynamicMesh()->GetMeshPtr() : nullptr;
	}

	/** Largest vertex position difference between two meshes with the same vertex IDs, or -1 when the IDs differ. */
	double PerfMaxVertexDifference(const UE::Geometry::FDynamicMesh3& A, const UE::Geometry::FDynamicMesh3& B)
	{
		if (A.MaxVertexID() != B.MaxVertexID() || A.TriangleCount() != B.TriangleCount()) { return -1.0; }
		double Max = 0.0;
		for (int32 V = 0; V < A.MaxVertexID(); ++V)
		{
			if (A.IsVertex(V) != B.IsVertex(V)) { return -1.0; }
			if (A.IsVertex(V)) { Max = FMath::Max(Max, (A.GetVertex(V) - B.GetVertex(V)).Length()); }
		}
		return Max;
	}
}

// Guard for the 2026-12-07 regression: Clamp Overlap's Per Vertex restore pass re-checked the whole mesh for every trial
// amount of every reduced endpoint, so Bevel Edges on one mesh holding many shapes (Realize Builders, Single output)
// cost seeds squared: 10 stars 5.8 s, 30 stars 61.6 s in DebugGame. 4x the seeds must now cost well under 16x.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBevelClampScalesLinearlyTest,
	"PCGUtils.DynMesh.Perf.BevelClampScalesLinearly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPCGUtilsBevelClampScalesLinearlyTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderPerfTests;
	PerfSetFullRestoreCheck(false);
	auto Best = [](int32 Seeds)
	{
		double Fastest = TNumericLimits<double>::Max();
		for (int32 Run = 0; Run < 2; ++Run) { double Seconds = 0.0; PerfMergedClampedBevel(Seeds, true, &Seconds); Fastest = FMath::Min(Fastest, Seconds); }
		return Fastest;
	};
	const double Small = Best(10), Large = Best(40);
	const double Ratio = Large / FMath::Max(Small, 1.e-6);
	AddInfo(FString::Printf(TEXT("Clamped Bevel Edges on one mesh: 10 stars %.1f ms, 40 stars %.1f ms (x%.1f; linear is x4, quadratic x16)"),
		Small * 1000.0, Large * 1000.0, Ratio));
	// Generous: linear is 4, the regression was 16. Very short runs are timer noise, so only judge measurable ones.
	if (Large > 0.02) { TestTrue(FString::Printf(TEXT("40 stars cost at most 9x 10 stars (x%.1f)"), Ratio), Ratio < 9.0); }
	return true;
}

// The fast restore pass must give exactly the geometry of the full re-check it replaced, on a mesh where clamping acts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsBevelClampLocalRestoreMatchesFullTest,
	"PCGUtils.DynMesh.Perf.BevelClampLocalRestoreMatchesFull", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPCGUtilsBevelClampLocalRestoreMatchesFullTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshBuilderPerfTests;
	for (const int32 Seeds : { 1, 6 })
	{
		PerfSetFullRestoreCheck(true);
		const UPCGDynamicMeshData* Full = PerfMergedClampedBevel(Seeds, true);
		PerfSetFullRestoreCheck(false);
		const UPCGDynamicMeshData* Local = PerfMergedClampedBevel(Seeds, true);
		const UPCGDynamicMeshData* Unclamped = PerfMergedClampedBevel(Seeds, false);
		const UE::Geometry::FDynamicMesh3* A = PerfGeometry(Full);
		const UE::Geometry::FDynamicMesh3* B = PerfGeometry(Local);
		const UE::Geometry::FDynamicMesh3* C = PerfGeometry(Unclamped);
		if (!TestTrue(FString::Printf(TEXT("%d stars: all three bevels produced a mesh"), Seeds), A && B && C)) { continue; }
		// Otherwise this compares two unclamped meshes and proves nothing.
		const double ClampEffect = PerfMaxVertexDifference(*B, *C);
		TestTrue(FString::Printf(TEXT("%d stars: Clamp Overlap changed the bevel (max move %.4f)"), Seeds, ClampEffect), ClampEffect != 0.0);
		const double Difference = PerfMaxVertexDifference(*A, *B);
		TestTrue(FString::Printf(TEXT("%d stars: local restore = full restore check (same vertex IDs and triangles, max difference %.3g)"), Seeds, Difference),
			Difference >= 0.0 && Difference <= 1.e-9);
	}
	return true;
}

#endif
