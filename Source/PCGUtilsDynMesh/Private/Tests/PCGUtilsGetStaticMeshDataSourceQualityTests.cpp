// Copyright Max Harris
//
// Get Static Mesh Data (2026-12-09): independent Points / DynMesh outputs, the legacy Output Mode upgrade, Source
// Quality, and the once-per-asset cache behind it (reads, simplifications, invalidation, bounds, threads).

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/ParallelFor.h"
#include "Components/StaticMeshComponent.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshNormals.h"
#include "Elements/Conversion/PCGGetStaticMeshData.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Generators/SphereGenerator.h"
#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"
#include "Geometry/PCGUtilsStaticMeshBrushCache.h"
#include "Geometry/PCGUtilsStaticMeshDynMeshOutput.h"
#include "GeometryScript/MeshAssetFunctions.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGUtilsCustomVersion.h"
#include "Elements/PCGDataFromActor.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/AutomationCommon.h"
#include "Types/StaticMeshBrushTypes.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"

// Every helper is prefixed GSMDQ: unity builds put this file beside others with helpers of common names.
namespace PCGUtilsGSMDQualityTests
{
	/** Exposes the protected entry points so a test can run the element on hand-built actors. */
	class FGSMDQTestElement : public FPCGGetStaticMeshDataElement
	{
	public:
		using FPCGGetStaticMeshDataElement::ProcessActors;
	};

	UDynamicMesh* GSMDQMakeSphere(int32 Steps, double Radius = 50.0)
	{
		UE::Geometry::FSphereGenerator Generator;
		Generator.Radius = Radius;
		Generator.NumPhi = Steps;
		Generator.NumTheta = Steps;
		Generator.Generate();
		UDynamicMesh* Mesh = NewObject<UDynamicMesh>(GetTransientPackage());
		Mesh->SetMesh(UE::Geometry::FDynamicMesh3(&Generator));
		return Mesh;
	}

	/** Writes one sphere per LOD into a transient Static Mesh, then builds it once. */
	void GSMDQWriteLODs(UStaticMesh* StaticMesh, const TArray<int32>& StepsPerLOD, bool bBroadcast, const FMeshNaniteSettings* Nanite = nullptr)
	{
		for (int32 LOD = 0; LOD < StepsPerLOD.Num(); ++LOD)
		{
			FGeometryScriptCopyMeshToAssetOptions Options;
			Options.bEmitTransaction = false;
			Options.bDeferMeshPostEditChange = true;
			if (Nanite && LOD == 0)
			{
				Options.bApplyNaniteSettings = true;
				Options.NewNaniteSettings = *Nanite;
			}
			FGeometryScriptMeshWriteLOD Target;
			Target.LODIndex = LOD;
			EGeometryScriptOutcomePins Outcome = EGeometryScriptOutcomePins::Failure;
			UGeometryScriptLibrary_StaticMeshFunctions::CopyMeshToStaticMesh(GSMDQMakeSphere(StepsPerLOD[LOD]), StaticMesh, Options, Target, Outcome);
		}
		if (bBroadcast)
		{
			// What an edit in the editor does: rebuild and broadcast OnMeshChanged.
			StaticMesh->PostEditChange();
		}
		else
		{
			// A rebuild that does not broadcast (a script calling Build): only the fingerprint can notice.
			StaticMesh->Build(/*bInSilent=*/true);
		}
	}

	UStaticMesh* GSMDQMakeStaticMesh(const TCHAR* Name, const TArray<int32>& StepsPerLOD, const FMeshNaniteSettings* Nanite = nullptr)
	{
		UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), Name), RF_Transient);
		GSMDQWriteLODs(StaticMesh, StepsPerLOD, /*bBroadcast=*/true, Nanite);
		return StaticMesh;
	}

	int32 GSMDQSphereTriangles(int32 Steps)
	{
		return GSMDQMakeSphere(Steps)->GetTriangleCount();
	}

	int32 GSMDQBoundaryEdges(const UE::Geometry::FDynamicMesh3& Mesh)
	{
		int32 Count = 0;
		for (const int32 EdgeID : Mesh.EdgeIndicesItr())
		{
			Count += Mesh.IsBoundaryEdge(EdgeID) ? 1 : 0;
		}
		return Count;
	}

	FPCGUtilsStaticMeshPlacement GSMDQPlace(UStaticMesh* Mesh, const FTransform& World)
	{
		FPCGUtilsStaticMeshPlacement Placement;
		Placement.StaticMesh = Mesh;
		Placement.WorldTransform = World;
		return Placement;
	}

	/** The one mesh a single placement converts to under Settings, or null. */
	TSharedPtr<const FStaticMeshBrushCachedMesh> GSMDQConvertOne(const UPCGGetStaticMeshDataSettings* Settings, UStaticMesh* Mesh,
		TArray<FText>& OutWarnings, const FVector& Scale = FVector::OneVector)
	{
		const TArray<FPCGUtilsStaticMeshPlacement> Placements = {GSMDQPlace(Mesh, FTransform(FQuat::Identity, FVector::ZeroVector, Scale))};
		const PCGUtilsStaticMeshDynMeshOutput::FSourceOptions Source = PCGUtilsStaticMeshDynMeshOutput::MakeSourceOptions(Settings, Placements, OutWarnings);
		return PCGUtilsStaticMeshDynMeshOutput::FindOrBuildGroupMesh(Placements, TArray<int32>({0}), false,
			FGeometryScriptMeshSelfUnionOptions(), OutWarnings, Source).Mesh;
	}

	UStaticMeshComponent* GSMDQAddComponent(AActor* Actor, const TCHAR* Name, UStaticMesh* Mesh, const FVector& Location)
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Actor, Name);
		Component->SetStaticMesh(Mesh);
		if (USceneComponent* Root = Actor->GetRootComponent())
		{
			Component->SetupAttachment(Root);
		}
		else
		{
			Actor->SetRootComponent(Component);
		}
		Component->SetRelativeLocation(Location);
		Component->RegisterComponent();
		return Component;
	}

	int32 GSMDQCountOnPin(const FPCGDataCollection& Output, FName Pin, EPCGDataType Type)
	{
		int32 Count = 0;
		for (const FPCGTaggedData& Tagged : Output.TaggedData)
		{
			Count += (Tagged.Pin == Pin && Tagged.Data && !!(Tagged.Data->GetDataType() & Type)) ? 1 : 0;
		}
		return Count;
	}

	/** Restores a console variable when the test ends. */
	struct FGSMDQScopedCVar
	{
		IConsoleVariable* Variable = nullptr;
		FString Previous;
		FGSMDQScopedCVar(const TCHAR* Name, int32 Value)
		{
			Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			if (Variable)
			{
				Previous = Variable->GetString();
				Variable->Set(Value, ECVF_SetByCode);
			}
		}
		~FGSMDQScopedCVar()
		{
			if (Variable)
			{
				Variable->Set(*Previous, ECVF_SetByCode);
			}
		}
	};
}

class FPCGUtilsGSMDQualityTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsGSMDQualityTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDOutputPinsTest,
	"PCGUtils.DynMesh.GetStaticMeshData.OutputSwitches.Pins", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDOutputPinsTest::RunTest(const FString&)
{
	UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();

	// Defaults are the node as it was: points only, Full Detail.
	TestTrue(TEXT("Points are on by default"), Settings->bOutputPoints);
	TestFalse(TEXT("DynMesh is off by default"), Settings->bOutputDynMesh);
	TestTrue(TEXT("Source Quality defaults to Full Detail"), Settings->SourceQuality == EPCGUtilsStaticMeshSourceQuality::FullDetail);
	FString DefaultText, FullDetailText;
	const FStaticMeshBrushProcessing DefaultProcessing;
	FStaticMeshBrushProcessing::StaticStruct()->ExportText(DefaultText, &DefaultProcessing, nullptr, nullptr, PPF_None, nullptr);
	const FStaticMeshBrushProcessing FullDetail = Settings->MakeSourceProcessing(0);
	FStaticMeshBrushProcessing::StaticStruct()->ExportText(FullDetailText, &FullDetail, nullptr, nullptr, PPF_None, nullptr);
	TestEqual(TEXT("Full Detail reads exactly as before (same cache key)"), FullDetailText, DefaultText);

	auto Labels = [Settings]()
	{
		TArray<FString> Out;
		for (const FPCGPinProperties& Pin : Settings->AllOutputPinProperties())
		{
			Out.Add(FString::Printf(TEXT("%s:%s"), *Pin.Label.ToString(),
				Pin.AllowedTypes == EPCGDataType::Point ? TEXT("Point")
				: Pin.AllowedTypes == EPCGDataType::DynamicMesh ? TEXT("DynMesh") : TEXT("Other")));
		}
		return FString::Join(Out, TEXT(","));
	};

	TestEqual(TEXT("Points only: one Points pin"), Labels(), FString(TEXT("Points:Point")));
	Settings->bOutputDynMesh = true;
	TestEqual(TEXT("Both: Points and DynMesh pins"), Labels(), FString(TEXT("Points:Point,DynMesh:DynMesh")));
	Settings->bOutputPoints = false;
	TestEqual(TEXT("DynMesh only: one DynMesh pin"), Labels(), FString(TEXT("DynMesh:DynMesh")));
	Settings->bOutputDynMesh = false;
	TestEqual(TEXT("Neither: no output pin"), Labels(), FString());

	// The legacy Output Mode becomes the matching switch.
	UPCGGetStaticMeshDataSettings* OldDynMesh = NewObject<UPCGGetStaticMeshDataSettings>();
	OldDynMesh->OutputMode = EPCGUtilsStaticMeshOutput::DynMesh;
	OldDynMesh->ApplyLegacyOutputMode();
	TestTrue(TEXT("An old DynMesh-mode node outputs DynMesh only"), !OldDynMesh->bOutputPoints && OldDynMesh->bOutputDynMesh);
	UPCGGetStaticMeshDataSettings* OldPoints = NewObject<UPCGGetStaticMeshDataSettings>();
	OldPoints->bOutputDynMesh = true; // whatever it held, the old mode wins
	OldPoints->ApplyLegacyOutputMode();
	TestTrue(TEXT("An old Points-mode node outputs points only"), OldPoints->bOutputPoints && !OldPoints->bOutputDynMesh);
	TestFalse(TEXT("A node made now is not treated as legacy"), NewObject<UPCGGetStaticMeshDataSettings>()->UsesLegacyOutputMode());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDMergeDefaultTest,
	"PCGUtils.DynMesh.GetStaticMeshData.MergeBehaviorDefault", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDMergeDefaultTest::RunTest(const FString&)
{
	// Saves a node with delta serialization (only values that differ from the class default are written, as in a
	// package) and reads it back as if saved at SavedVersion.
	auto LoadAs = [](const UPCGGetStaticMeshDataSettings* Source, int32 SavedVersion)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive WriteProxy(Writer, false);
		const_cast<UPCGGetStaticMeshDataSettings*>(Source)->Serialize(WriteProxy);
		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Reader.SetCustomVersion(FPCGUtilsCustomVersion::GUID, SavedVersion, TEXT("PCGUtilsCustomVersion"));
		FObjectAndNameAsStringProxyArchive ReadProxy(Reader, false);
		UPCGGetStaticMeshDataSettings* Loaded = NewObject<UPCGGetStaticMeshDataSettings>(GetTransientPackage());
		Loaded->Serialize(ReadProxy);
		return Loaded;
	};
	const int32 Old = FPCGUtilsCustomVersion::GetStaticMeshDataMergeAll - 1;
	const int32 Latest = FPCGUtilsCustomVersion::LatestVersion;

	UPCGGetStaticMeshDataSettings* Fresh = NewObject<UPCGGetStaticMeshDataSettings>();
	TestEqual(TEXT("A new node merges All"), Fresh->MergeBehavior, EPCGUtilsStaticMeshMergeBehavior::All);
	// An old node left at its default (None) wrote nothing for Merge Behavior; written now, the default All writes nothing either.
	TestEqual(TEXT("An old node with the old default loads None"), LoadAs(Fresh, Old)->MergeBehavior, EPCGUtilsStaticMeshMergeBehavior::None);
	UPCGGetStaticMeshDataSettings* OldOverlapping = NewObject<UPCGGetStaticMeshDataSettings>();
	OldOverlapping->MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::ByOverlapping;
	TestEqual(TEXT("An old node that saved By Overlapping keeps it"), LoadAs(OldOverlapping, Old)->MergeBehavior, EPCGUtilsStaticMeshMergeBehavior::ByOverlapping);
	TestEqual(TEXT("A current node at the default stays All"), LoadAs(Fresh, Latest)->MergeBehavior, EPCGUtilsStaticMeshMergeBehavior::All);
	UPCGGetStaticMeshDataSettings* CurrentNone = NewObject<UPCGGetStaticMeshDataSettings>();
	CurrentNone->MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::None;
	TestEqual(TEXT("A current node set to None keeps None"), LoadAs(CurrentNone, Latest)->MergeBehavior, EPCGUtilsStaticMeshMergeBehavior::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDLegacyPinTest,
	"PCGUtils.DynMesh.GetStaticMeshData.OutputSwitches.LegacyPinKeepsWires", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDLegacyPinTest::RunTest(const FString&)
{
	for (const EPCGUtilsStaticMeshOutput Mode : {EPCGUtilsStaticMeshOutput::Points, EPCGUtilsStaticMeshOutput::DynMesh})
	{
		const bool bDynMesh = Mode == EPCGUtilsStaticMeshOutput::DynMesh;
		const FName NewLabel = bDynMesh ? UPCGGetStaticMeshDataSettings::DynMeshPinLabel : UPCGGetStaticMeshDataSettings::PointsPinLabel;

		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage());
		UPCGSettings* NodeSettings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType(UPCGGetStaticMeshDataSettings::StaticClass(), NodeSettings);
		UPCGGetStaticMeshDataSettings* Settings = Cast<UPCGGetStaticMeshDataSettings>(NodeSettings);
		if (!TestNotNull(TEXT("Node added"), Node) || !TestNotNull(TEXT("Settings added"), Settings))
		{
			return false;
		}
		Settings->OutputMode = Mode;
		Settings->ApplyLegacyOutputMode();
		Node->UpdateAfterSettingsChangeDuringCreation();

		// Recreate what an old node looked like: its one output pin, wired to the output node, was called "Out".
		UPCGNode* OutputNode = Graph->GetOutputNode();
		if (!TestTrue(TEXT("The graph output node has an input pin"), OutputNode && OutputNode->GetInputPins().Num() > 0))
		{
			return false;
		}
		Graph->AddEdge(Node, NewLabel, OutputNode, OutputNode->GetInputPins()[0]->Properties.Label);
		if (!TestTrue(TEXT("The pin is wired"), Node->GetOutputPin(NewLabel) && Node->GetOutputPin(NewLabel)->EdgeCount() == 1))
		{
			return false;
		}
		Node->RenameOutputPin(NewLabel, PCGPinConstants::DefaultOutputLabel, false);
		const UPCGPin* OldPin = Node->GetOutputPin(PCGPinConstants::DefaultOutputLabel);
		if (!TestTrue(TEXT("The old Out pin is wired"), OldPin && OldPin->EdgeCount() == 1))
		{
			return false;
		}

		Settings->RenameLegacyOutputPin(Node);
		const UPCGPin* NewPin = Node->GetOutputPin(NewLabel);
		TestTrue(FString::Printf(TEXT("%s: the Out pin became %s"), *UEnum::GetValueAsString(Mode), *NewLabel.ToString()),
			NewPin != nullptr && Node->GetOutputPin(PCGPinConstants::DefaultOutputLabel) == nullptr);
		TestTrue(FString::Printf(TEXT("%s: its wire survived"), *UEnum::GetValueAsString(Mode)), NewPin && NewPin->EdgeCount() == 1);
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDOutputCombinationsTest, FPCGUtilsGSMDQualityTestBase,
	"PCGUtils.DynMesh.GetStaticMeshData.OutputSwitches.Combinations", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDOutputCombinationsTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("Engine cube loads"), Cube))
	{
		return false;
	}

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create test world"));
		return false;
	}
	ON_SCOPE_EXIT { WorldWrapper.DestroyTestWorld(true); };
	FStaticMeshBrushCache& Cache = FStaticMeshBrushCache::Get();
	Cache.Clear();
	ON_SCOPE_EXIT { FStaticMeshBrushCache::Get().Clear(); };

	AActor* Actor = WorldWrapper.GetTestWorld()->SpawnActor<AActor>();
	GSMDQAddComponent(Actor, TEXT("A"), Cube, FVector(0.0, 0.0, 0.0));
	GSMDQAddComponent(Actor, TEXT("B"), Cube, FVector(500.0, 0.0, 0.0));
	const TArray<AActor*> Actors = {Actor};
	FGSMDQTestElement Element;
	TArray<FPCGTaskId> Dependencies;

	auto Run = [&](bool bPoints, bool bDynMesh, FPCGDataFromActorContext& Context)
	{
		UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();
		Settings->bOutputPoints = bPoints;
		Settings->bOutputDynMesh = bDynMesh;
		Settings->MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::None; // One DynMesh per component (the default is All).
		Settings->bConvertToLocalSpace = false;
		Element.ProcessActors(&Context, Settings, Actors, Dependencies);
	};

	// Points only: no mesh is read.
	Cache.ResetStats();
	FPCGDataFromActorContext PointsContext;
	Run(true, false, PointsContext);
	TestEqual(TEXT("Points only: one point data per component, on the Points pin"),
		GSMDQCountOnPin(PointsContext.OutputData, UPCGGetStaticMeshDataSettings::PointsPinLabel, EPCGDataType::Point), 2);
	TestEqual(TEXT("Points only: nothing else"), PointsContext.OutputData.TaggedData.Num(), 2);
	TestEqual(TEXT("Points only reads no Static Mesh"), Cache.GetStats().Reads, 0ll);
	TestEqual(TEXT("Points only asks the cache for nothing"), Cache.GetStats().BrushMisses + Cache.GetStats().BrushHits, 0ll);
	if (PointsContext.OutputData.TaggedData.Num() > 0)
	{
		const UPCGBasePointData* Points = Cast<UPCGBasePointData>(PointsContext.OutputData.TaggedData[0].Data);
		TestTrue(TEXT("Points are point array data with one point at the component"), Points && Points->IsA<UPCGPointArrayData>()
			&& Points->GetNumPoints() == 1 && Points->GetConstTransformValueRange()[0].GetLocation().Equals(FVector::ZeroVector, 0.01));
	}

	// DynMesh only.
	Cache.ResetStats();
	FPCGDataFromActorContext DynMeshContext;
	Run(false, true, DynMeshContext);
	TestEqual(TEXT("DynMesh only: one DynMesh per component, on the DynMesh pin"),
		GSMDQCountOnPin(DynMeshContext.OutputData, UPCGGetStaticMeshDataSettings::DynMeshPinLabel, EPCGDataType::DynamicMesh), 2);
	TestEqual(TEXT("DynMesh only: nothing else"), DynMeshContext.OutputData.TaggedData.Num(), 2);
	TestEqual(TEXT("Two components of one asset: the asset is read once"), Cache.GetStats().Reads, 1ll);

	// Both: the same outputs as the two runs together, from one gather and no extra read.
	Cache.ResetStats();
	FPCGDataFromActorContext BothContext;
	Run(true, true, BothContext);
	TestEqual(TEXT("Both: points on the Points pin"),
		GSMDQCountOnPin(BothContext.OutputData, UPCGGetStaticMeshDataSettings::PointsPinLabel, EPCGDataType::Point), 2);
	TestEqual(TEXT("Both: DynMeshes on the DynMesh pin"),
		GSMDQCountOnPin(BothContext.OutputData, UPCGGetStaticMeshDataSettings::DynMeshPinLabel, EPCGDataType::DynamicMesh), 2);
	TestEqual(TEXT("Both: the cached asset is reused, not read again"), Cache.GetStats().Reads, 0ll);

	// Neither: a warning and no work.
	Cache.ResetStats();
	FPCGDataFromActorContext NoneContext;
	Run(false, false, NoneContext);
	TestEqual(TEXT("Neither: no output"), NoneContext.OutputData.TaggedData.Num(), 0);
	TestEqual(TEXT("Neither: no cache work"), Cache.GetStats().BrushMisses + Cache.GetStats().BrushHits, 0ll);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDSourceQualityCountsTest, FPCGUtilsGSMDQualityTestBase,
	"PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.TriangleCounts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDSourceQualityCountsTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	FStaticMeshBrushCache& Cache = FStaticMeshBrushCache::Get();
	Cache.Clear();
	ON_SCOPE_EXIT { FStaticMeshBrushCache::Get().Clear(); };

	const TArray<int32> Steps = {64, 32, 12};
	UStaticMesh* Mesh = GSMDQMakeStaticMesh(TEXT("GSMDQ_LODSphere"), Steps);
	if (!TestEqual(TEXT("The generated mesh has three render LODs"), Mesh->GetNumLODs(), 3))
	{
		return false;
	}
	const int32 SourceTriangles = GSMDQSphereTriangles(Steps[0]);
	AddInfo(FString::Printf(TEXT("Source LOD0 %d triangles; render LODs %d / %d / %d triangles"), SourceTriangles,
		Mesh->GetNumTriangles(0), Mesh->GetNumTriangles(1), Mesh->GetNumTriangles(2)));

	UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();
	Settings->bOutputDynMesh = true;
	TArray<FText> Warnings;

	// Full Detail: the source model, as before.
	TSharedPtr<const FStaticMeshBrushCachedMesh> Full = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Full Detail reads source LOD 0"), Full && Full->Mesh.TriangleCount() == SourceTriangles);

	// Nanite Fallback on a non-Nanite mesh: render LOD 0, welded closed.
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::NaniteFallback;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Fallback = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Nanite Fallback reads render LOD 0"), Fallback && Fallback->Mesh.TriangleCount() == Mesh->GetNumTriangles(0));
	TestEqual(TEXT("Weld Render Data Seams closes the render mesh"), Fallback ? GSMDQBoundaryEdges(Fallback->Mesh) : -1, 0);
	Settings->bWeldRenderDataSeams = false;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Unwelded = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Welding is part of the key"), Unwelded && Unwelded != Fallback);
	AddInfo(FString::Printf(TEXT("Render LOD 0 unwelded has %d boundary edges"), Unwelded ? GSMDQBoundaryEdges(Unwelded->Mesh) : -1));
	Settings->bWeldRenderDataSeams = true;

	// Render LOD, in range and clamped.
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::RenderLOD;
	Settings->LODIndex = 1;
	TSharedPtr<const FStaticMeshBrushCachedMesh> LOD1 = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Render LOD 1 reads LOD 1"), LOD1 && LOD1->Mesh.TriangleCount() == Mesh->GetNumTriangles(1));
	TestEqual(TEXT("An index in range warns about nothing"), Warnings.Num(), 0);
	Settings->LODIndex = 9;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Clamped = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Render LOD 9 reads the last LOD"), Clamped && Clamped->Mesh.TriangleCount() == Mesh->GetNumTriangles(2));
	TestTrue(TEXT("The clamp warns, naming the mesh and its LOD count"), Warnings.Num() == 1
		&& Warnings[0].ToString().Contains(Mesh->GetPathName()) && Warnings[0].ToString().Contains(TEXT("has 3 render LOD(s)")));
	Warnings.Reset();

	// Simplified.
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::Simplified;
	Settings->Simplify.Mode = EPCGDynMeshSimplifyMode::TriangleCount;
	Settings->Simplify.TargetTriangleCount = 400;
	Cache.ResetStats();
	TSharedPtr<const FStaticMeshBrushCachedMesh> Simplified = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Simplified reaches the target"), Simplified && Simplified->Mesh.TriangleCount() <= 440 && Simplified->Mesh.TriangleCount() >= 200);
	TestEqual(TEXT("Simplified simplifies once"), Cache.GetStats().Simplifications, 1ll);
	TestEqual(TEXT("Simplified reads its asset once (its key differs from Full Detail's)"), Cache.GetStats().Reads, 1ll);

	Settings->SimplifyAboveTriangleCount = SourceTriangles + 1;
	Cache.ResetStats();
	TSharedPtr<const FStaticMeshBrushCachedMesh> Untouched = GSMDQConvertOne(Settings, Mesh, Warnings);
	TestTrue(TEXT("Below Simplify Above Triangle Count the mesh passes through"), Untouched && Untouched->Mesh.TriangleCount() == SourceTriangles);
	TestEqual(TEXT("... with no simplification"), Cache.GetStats().Simplifications, 0ll);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDSimplifyOnceTest, FPCGUtilsGSMDQualityTestBase,
	"PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.SimplifyOncePerAsset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDSimplifyOnceTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	FStaticMeshBrushCache& Cache = FStaticMeshBrushCache::Get();
	Cache.Clear();
	ON_SCOPE_EXIT { FStaticMeshBrushCache::Get().Clear(); };

	UStaticMesh* Mesh = GSMDQMakeStaticMesh(TEXT("GSMDQ_SharedSphere"), {48});

	UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();
	Settings->bOutputPoints = false;
	Settings->bOutputDynMesh = true;
	Settings->bConvertToLocalSpace = false;
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::Simplified;
	Settings->Simplify.Mode = EPCGDynMeshSimplifyMode::TriangleCount;
	Settings->Simplify.TargetTriangleCount = 300;
	Settings->MergeBehavior = EPCGUtilsStaticMeshMergeBehavior::All;
	Settings->bSelfUnion = true;

	// Five spheres of one asset, overlapping in a row, at three different scales.
	TArray<FPCGUtilsStaticMeshPlacement> Placements;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		const double Scale = 1.0 + 0.25 * (Index % 3);
		Placements.Add(GSMDQPlace(Mesh, FTransform(FQuat::Identity, FVector(Index * 70.0, 0.0, 0.0), FVector(Scale))));
	}

	auto Emit = [&](int32& OutNumOutputs)
	{
		FPCGContext Context;
		const double Start = FPlatformTime::Seconds();
		PCGUtilsStaticMeshDynMeshOutput::Emit(&Context, Settings, Placements);
		OutNumOutputs = Context.OutputData.TaggedData.Num();
		return (FPlatformTime::Seconds() - Start) * 1000.0;
	};

	int32 NumOutputs = 0;
	Cache.ResetStats();
	const double FirstMs = Emit(NumOutputs);
	FStaticMeshBrushCacheStats Stats = Cache.GetStats();
	TestEqual(TEXT("All: one DynMesh"), NumOutputs, 1);
	TestEqual(TEXT("Five placements of one asset at three scales: one read"), Stats.Reads, 1ll);
	TestEqual(TEXT("... and one simplification"), Stats.Simplifications, 1ll);
	TestEqual(TEXT("... the other scales are scaled copies"), Stats.ScaledCopies, 2ll);
	AddInfo(FString::Printf(TEXT("First run %.1f ms: reads %lld, simplifications %lld, scaled copies %lld, union misses %lld"),
		FirstMs, Stats.Reads, Stats.Simplifications, Stats.ScaledCopies, Stats.CombinedMisses));

	// Move every component (not as a rigid group): the union is redone, nothing is simplified again.
	for (int32 Index = 0; Index < Placements.Num(); ++Index)
	{
		Placements[Index].WorldTransform.AddToTranslation(FVector(0.0, Index * 10.0, Index * -5.0));
	}
	Cache.ResetStats();
	const double MovedMs = Emit(NumOutputs);
	Stats = Cache.GetStats();
	TestEqual(TEXT("Moved components: zero reads"), Stats.Reads, 0ll);
	TestEqual(TEXT("Moved components: zero simplifications"), Stats.Simplifications, 0ll);
	TestEqual(TEXT("Moved components: the union is rebuilt"), Stats.CombinedMisses, 1ll);
	TestTrue(TEXT("Moved components: every asset lookup hits"), Stats.BrushHits >= 1 && Stats.BrushMisses == 0);
	AddInfo(FString::Printf(TEXT("Moved run %.1f ms: hits %lld, misses %lld, reads %lld, simplifications %lld"),
		MovedMs, Stats.BrushHits, Stats.BrushMisses, Stats.Reads, Stats.Simplifications));

	// Unchanged: the union itself is reused.
	Cache.ResetStats();
	Emit(NumOutputs);
	TestEqual(TEXT("Unchanged scene: the union is a cache hit"), Cache.GetStats().CombinedHits, 1ll);
	TestEqual(TEXT("Unchanged scene: no union rebuilt"), Cache.GetStats().CombinedMisses, 0ll);

	// A changed setting: one new simplification.
	Settings->Simplify.TargetTriangleCount = 200;
	Cache.ResetStats();
	Emit(NumOutputs);
	TestEqual(TEXT("A changed Simplify target simplifies once"), Cache.GetStats().Simplifications, 1ll);

	// The source asset rebuilt without a broadcast: the fingerprint notices and the next run simplifies again.
	GSMDQWriteLODs(Mesh, {40}, /*bBroadcast=*/false);
	Cache.ResetStats();
	Emit(NumOutputs);
	Stats = Cache.GetStats();
	TestTrue(TEXT("A rebuilt asset is noticed by its fingerprint"), Stats.FingerprintInvalidations >= 1);
	TestEqual(TEXT("A rebuilt asset is read again"), Stats.Reads, 1ll);
	TestEqual(TEXT("A rebuilt asset is simplified again"), Stats.Simplifications, 1ll);

	// And with a broadcast (an edit in the editor): dropped before the next run.
	GSMDQWriteLODs(Mesh, {36}, /*bBroadcast=*/true);
	TestEqual(TEXT("An edited asset leaves no union behind"), Cache.NumCombinedEntries(), 0);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDCacheBoundsTest, FPCGUtilsGSMDQualityTestBase,
	"PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.CacheBoundsAndThreads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDCacheBoundsTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	FStaticMeshBrushCache& Cache = FStaticMeshBrushCache::Get();
	Cache.Clear();
	ON_SCOPE_EXIT { FStaticMeshBrushCache::Get().Clear(); };

	UStaticMesh* Mesh = GSMDQMakeStaticMesh(TEXT("GSMDQ_BoundSphere"), {32});
	UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();
	Settings->bOutputDynMesh = true;
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::Simplified;
	Settings->Simplify.Mode = EPCGDynMeshSimplifyMode::TriangleCount;
	TArray<FText> Warnings;

	{
		FGSMDQScopedCVar MaxEntries(TEXT("pcgutils.StaticMeshBrushCache.MaxEntries"), 2);
		for (const int32 Target : {100, 200, 300, 400})
		{
			Settings->Simplify.TargetTriangleCount = Target;
			GSMDQConvertOne(Settings, Mesh, Warnings);
		}
		TestTrue(TEXT("Max Entries 2 keeps at most two asset entries"), Cache.NumBrushEntries() <= 2);
	}

	{
		// Full Detail of a ~32k-triangle mesh at four scales: four entries of a few MB each against a 1 MB budget.
		Cache.Clear();
		UStaticMesh* Heavy = GSMDQMakeStaticMesh(TEXT("GSMDQ_HeavySphere"), {128});
		UPCGGetStaticMeshDataSettings* FullSettings = NewObject<UPCGGetStaticMeshDataSettings>();
		FullSettings->bOutputDynMesh = true;
		FGSMDQScopedCVar MaxMegabytes(TEXT("pcgutils.StaticMeshBrushCache.MaxMegabytes"), 1);
		TSharedPtr<const FStaticMeshBrushCachedMesh> Newest;
		for (const double Scale : {1.0, 2.0, 3.0, 4.0})
		{
			Newest = GSMDQConvertOne(FullSettings, Heavy, Warnings, FVector(Scale));
		}
		AddInfo(FString::Printf(TEXT("Under a 1 MB budget: %d entries, %lld bytes (one entry is %lld bytes)"),
			Cache.NumBrushEntries(), Cache.NumBytes(), Newest ? static_cast<int64>(Newest->Mesh.GetByteCount()) : -1ll));
		TestTrue(TEXT("Each entry is over the budget, so the test exercises eviction"), Newest && Newest->Mesh.GetByteCount() > 1024 * 1024);
		TestEqual(TEXT("Max Megabytes 1 keeps only the newest entry"), Cache.NumBrushEntries(), 1);
		const FStaticMeshBrushMeshKey NewestKey = FStaticMeshBrushCache::MakeMeshKey(Heavy, FVector(4.0), FullSettings->MakeSourceProcessing(0));
		TestTrue(TEXT("... and that entry is the newest"), Newest && Cache.FindBrushMesh(NewestKey) == Newest);
	}

	// Lookups from many threads at once see the one stored entry.
	Cache.Clear();
	Settings->Simplify.TargetTriangleCount = 150;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Built = GSMDQConvertOne(Settings, Mesh, Warnings);
	const FStaticMeshBrushMeshKey Key = FStaticMeshBrushCache::MakeMeshKey(Mesh, FVector::OneVector, Settings->MakeSourceProcessing(0), true);
	Cache.ResetStats();
	constexpr int32 NumLookups = 256;
	TArray<const FStaticMeshBrushCachedMesh*> Found;
	Found.SetNumZeroed(NumLookups);
	ParallelFor(NumLookups, [&](int32 Index)
	{
		const TSharedPtr<const FStaticMeshBrushCachedMesh> Result = FStaticMeshBrushCache::Get().FindBrushMesh(Key);
		Found[Index] = Result.Get();
	});
	bool bAllSame = Built.IsValid();
	for (const FStaticMeshBrushCachedMesh* Result : Found)
	{
		bAllSame &= Result == Built.Get();
	}
	TestTrue(TEXT("Parallel lookups all find the stored entry"), bAllSame);
	TestEqual(TEXT("Parallel lookups are all counted"), Cache.GetStats().BrushHits, static_cast<int64>(NumLookups));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDNaniteTest, FPCGUtilsGSMDQualityTestBase,
	"PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.Nanite", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDNaniteTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	FStaticMeshBrushCache& Cache = FStaticMeshBrushCache::Get();
	Cache.Clear();
	ON_SCOPE_EXIT { FStaticMeshBrushCache::Get().Clear(); };

	FMeshNaniteSettings Nanite;
	Nanite.bEnabled = true;
	Nanite.GenerateFallback = ENaniteGenerateFallback::Enabled;
	Nanite.FallbackTarget = ENaniteFallbackTarget::PercentTriangles;
	Nanite.FallbackPercentTriangles = 0.05f;
	UStaticMesh* Mesh = GSMDQMakeStaticMesh(TEXT("GSMDQ_NaniteSphere"), {96}, &Nanite);
	const int32 SourceTriangles = GSMDQSphereTriangles(96);

	if (!Mesh->IsNaniteEnabled() || !Mesh->HasValidNaniteData())
	{
		AddInfo(TEXT("Nanite data was not built in this headless run, so the Nanite paths are covered only by the non-Nanite LOD tests."));
		return true;
	}

	UPCGGetStaticMeshDataSettings* Settings = NewObject<UPCGGetStaticMeshDataSettings>();
	Settings->bOutputDynMesh = true;
	TArray<FText> Warnings;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Full = GSMDQConvertOne(Settings, Mesh, Warnings);
	Settings->SourceQuality = EPCGUtilsStaticMeshSourceQuality::NaniteFallback;
	TSharedPtr<const FStaticMeshBrushCachedMesh> Fallback = GSMDQConvertOne(Settings, Mesh, Warnings);
	AddInfo(FString::Printf(TEXT("Nanite mesh: source %d triangles, Full Detail %d, render LOD 0 (fallback) %d, Nanite Fallback %d"),
		SourceTriangles, Full ? Full->Mesh.TriangleCount() : -1, Mesh->GetNumTriangles(0), Fallback ? Fallback->Mesh.TriangleCount() : -1));
	TestTrue(TEXT("Full Detail reads the full Nanite source, not its fallback"), Full && Full->Mesh.TriangleCount() == SourceTriangles);
	TestTrue(TEXT("Nanite Fallback reads the fallback"), Fallback && Fallback->Mesh.TriangleCount() == Mesh->GetNumTriangles(0));
	TestTrue(TEXT("The fallback has fewer triangles than the source"), Fallback && Fallback->Mesh.TriangleCount() < SourceTriangles);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGSMDSimplifyTimingTest,
	"PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.SimplifyMillionTriangleTiming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsGSMDSimplifyTimingTest::RunTest(const FString&)
{
	using namespace PCGUtilsGSMDQualityTests;
	// About a million triangles: the size of a typical Nanite hero mesh.
	UDynamicMesh* Source = GSMDQMakeSphere(708, 100.0);
	const int32 SourceTriangles = Source->GetTriangleCount();
	TestTrue(TEXT("The test mesh has about a million triangles"), SourceTriangles > 900000);

	struct FCase { const TCHAR* Label; EPCGDynMeshSimplifyMode Mode; int32 Target; float Tolerance; };
	const FCase Cases[] = {
		{TEXT("Triangle Count 10000"), EPCGDynMeshSimplifyMode::TriangleCount, 10000, 0.0f},
		{TEXT("Triangle Count 1000"), EPCGDynMeshSimplifyMode::TriangleCount, 1000, 0.0f},
		{TEXT("Tolerance 0.1 cm"), EPCGDynMeshSimplifyMode::Tolerance, 0, 0.1f},
	};
	for (const FCase& Case : Cases)
	{
		UDynamicMesh* Working = NewObject<UDynamicMesh>(GetTransientPackage());
		Working->SetMesh(Source->GetMeshRef());
		FPCGDynMeshSimplifyParameters Parameters;
		Parameters.Mode = Case.Mode;
		Parameters.TargetTriangleCount = FMath::Max(1, Case.Target);
		Parameters.GeometricTolerance = Case.Tolerance;
		const double Start = FPlatformTime::Seconds();
		PCGUtilsDynMeshSimplify::ApplySimplify(Working, Parameters);
		const double Seconds = FPlatformTime::Seconds() - Start;
		const FString Line = FString::Printf(TEXT("Simplify %d triangles, %s: %.2f s, %d triangles left"),
			SourceTriangles, Case.Label, Seconds, Working->GetTriangleCount());
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("PCGUtils timing: %s"), *Line);
		TestTrue(FString::Printf(TEXT("%s reduces the mesh"), Case.Label), Working->GetTriangleCount() < SourceTriangles);
	}
	return true;
}

#endif
