// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Elements/PCGAssignStaticMeshes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGParamData.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace PCGAssignStaticMeshesTests
{
	using namespace PCGAssignStaticMeshesConstants;
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A game world with one actor and two Static Mesh Components, Left and Right; meshes SM_A and SM_B. */
	struct FFixture
	{
		UWorld* World = nullptr;
		AActor* Actor = nullptr;
		UStaticMeshComponent* Left = nullptr;
		UStaticMeshComponent* Right = nullptr;
		UStaticMesh* MeshA = nullptr;
		UStaticMesh* MeshB = nullptr;
		UPCGAssignStaticMeshesSettings* Settings = nullptr;

		FFixture()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false);
			Actor = World->SpawnActor<AActor>();
			Left = NewObject<UStaticMeshComponent>(Actor, TEXT("Left"));
			Right = NewObject<UStaticMeshComponent>(Actor, TEXT("Right"));
			MeshA = NewObject<UStaticMesh>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("SM_A")), RF_Transient);
			MeshB = NewObject<UStaticMesh>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UStaticMesh::StaticClass(), TEXT("SM_B")), RF_Transient);
			Settings = NewObject<UPCGAssignStaticMeshesSettings>();
		}

		~FFixture()
		{
			World->DestroyWorld(false);
		}

		FPCGUtilsAssignStaticMeshesResult Run(const TArray<FPCGTaggedData>& Meshes, const TArray<FPCGTaggedData>& Targets, TArray<FPCGTaggedData>* OutOutputs = nullptr) const
		{
			TArray<FPCGTaggedData> Outputs;
			const FPCGUtilsAssignStaticMeshesResult Result = FPCGAssignStaticMeshesElement::Assign(nullptr, *Settings, Meshes, Targets, Outputs);
			if (OutOutputs)
			{
				*OutOutputs = MoveTemp(Outputs);
			}
			return Result;
		}
	};

	FPCGTaggedData Tagged(UPCGData* Data, FName Pin, const TCHAR* Tag = nullptr)
	{
		FPCGTaggedData Out;
		Out.Data = Data;
		Out.Pin = Pin;
		if (Tag)
		{
			Out.Tags.Add(Tag);
		}
		return Out;
	}

	/** One entry per pair: a soft object path attribute and a Name label attribute. */
	UPCGParamData* MakeEntries(FName PathAttribute, const TArray<FSoftObjectPath>& Paths, FName LabelAttribute, const TArray<FName>& Labels)
	{
		UPCGParamData* Param = NewObject<UPCGParamData>();
		UPCGMetadata* Metadata = Param->MutableMetadata();
		FPCGMetadataAttribute<FSoftObjectPath>* PathAttr = PathAttribute.IsNone() ? nullptr :
			Metadata->CreateAttribute<FSoftObjectPath>(PathAttribute, FSoftObjectPath(), false, false);
		FPCGMetadataAttribute<FName>* LabelAttr = LabelAttribute.IsNone() ? nullptr :
			Metadata->CreateAttribute<FName>(LabelAttribute, NAME_None, false, false);
		for (int32 Index = 0; Index < FMath::Max(Paths.Num(), Labels.Num()); ++Index)
		{
			const PCGMetadataEntryKey Key = Metadata->AddEntry();
			if (PathAttr && Paths.IsValidIndex(Index))
			{
				PathAttr->SetValue(Key, Paths[Index]);
			}
			if (LabelAttr && Labels.IsValidIndex(Index))
			{
				LabelAttr->SetValue(Key, Labels[Index]);
			}
		}
		return Param;
	}

	UPCGParamData* MakeMeshes(const TArray<UStaticMesh*>& Meshes, const TArray<FName>& Labels)
	{
		TArray<FSoftObjectPath> Paths;
		for (UStaticMesh* Mesh : Meshes)
		{
			Paths.Add(FSoftObjectPath(Mesh));
		}
		return MakeEntries(TEXT("AssetPath"), Paths, TEXT("Label"), Labels);
	}

	/** Shaped like DynMesh | Save Static Mesh's output: one entry with AssetPath, the mesh's @Data (here Label) copied on. */
	UPCGParamData* MakeSavedMesh(UStaticMesh* Mesh, FName Label)
	{
		UPCGParamData* Param = NewObject<UPCGParamData>();
		Param->Metadata->CreateAttribute<FSoftObjectPath>(TEXT("AssetPath"), FSoftObjectPath(Mesh), false, false);
		Param->Metadata->AddEntry();
		if (FPCGMetadataDomain* DataDomain = PCGUtilsDataDomain::GetMutableDataDomain(Param))
		{
			PCGUtilsDataDomain::WriteValue(*DataDomain, TEXT("Label"), Label);
			// Save Static Mesh also carries the save folder as a String @Data.AssetPath; the entry's AssetPath must win.
			PCGUtilsDataDomain::WriteValue(*DataDomain, TEXT("AssetPath"), FString(TEXT("/Game/Baked")));
		}
		return Param;
	}

	UPCGParamData* MakeTargets(const TArray<UObject*>& Components, const TArray<FName>& Labels)
	{
		TArray<FSoftObjectPath> Paths;
		for (UObject* Component : Components)
		{
			Paths.Add(FSoftObjectPath(Component));
		}
		return MakeEntries(TEXT("ComponentReference"), Paths, TEXT("Label"), Labels);
	}

	FSoftObjectPath ReadAssigned(const FPCGTaggedData& Output, int64 Key)
	{
		const UPCGParamData* Param = Cast<UPCGParamData>(Output.Data);
		const FPCGMetadataAttribute<FSoftObjectPath>* Attribute = Param ? Param->ConstMetadata()->GetConstTypedAttribute<FSoftObjectPath>(TEXT("AssignedMesh")) : nullptr;
		return Attribute ? Attribute->GetValueFromItemKey(Key) : FSoftObjectPath(TEXT("/Missing/AssignedMesh.Attribute"));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGAssignStaticMeshesMatchTest, "PCGUtils.Params.AssignStaticMeshes.MatchByLabel", PCGAssignStaticMeshesTests::Flags)
bool FPCGAssignStaticMeshesMatchTest::RunTest(const FString&)
{
	using namespace PCGAssignStaticMeshesTests;
	FFixture F;

	// One mesh shaped like Save Static Mesh's output (label on @Data), one plain attribute set; targets in reverse order.
	const TArray<FPCGTaggedData> Meshes = {
		Tagged(MakeSavedMesh(F.MeshA, TEXT("Left")), MeshesPinLabel),
		Tagged(MakeMeshes({F.MeshB}, {TEXT("Right")}), MeshesPinLabel)};
	const TArray<FPCGTaggedData> Targets = {Tagged(MakeTargets({F.Right, F.Left}, {TEXT("Right"), TEXT("Left")}), TargetsPinLabel, TEXT("KeepMe"))};

	TArray<FPCGTaggedData> Outputs;
	const FPCGUtilsAssignStaticMeshesResult Result = F.Run(Meshes, Targets, &Outputs);
	TestTrue(TEXT("Left got SM_A"), F.Left->GetStaticMesh() == F.MeshA);
	TestTrue(TEXT("Right got SM_B"), F.Right->GetStaticMesh() == F.MeshB);
	TestEqual(TEXT("Two changes"), Result.NumChanged, 2);

	if (!TestEqual(TEXT("One output per Targets data"), Outputs.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("Output keeps the input's tags"), Outputs[0].Tags.Contains(TEXT("KeepMe")));
	TestEqual(TEXT("Output is on the Out pin"), Outputs[0].Pin, FName(TEXT("Out")));
	const UPCGParamData* Out = Cast<UPCGParamData>(Outputs[0].Data);
	TestTrue(TEXT("Output is a new data object (the input is not mutated in place)"), Out && Out != Targets[0].Data);
	TestNotNull(TEXT("Output keeps the input's Label attribute"), Out ? Out->ConstMetadata()->GetConstTypedAttribute<FName>(TEXT("Label")) : nullptr);
	TestTrue(TEXT("Entry 0 (Right) reports SM_B"), ReadAssigned(Outputs[0], 0) == FSoftObjectPath(F.MeshB));
	TestTrue(TEXT("Entry 1 (Left) reports SM_A"), ReadAssigned(Outputs[0], 1) == FSoftObjectPath(F.MeshA));

	// Match By Asset Name: the asset's short name is the label; mesh labels are not read.
	F.Left->SetStaticMesh(nullptr);
	F.Settings->MatchBy = EPCGUtilsAssignStaticMeshesMatchBy::AssetName;
	const FName AssetNameA(*F.MeshA->GetName());
	const TArray<FPCGTaggedData> ByName = {Tagged(MakeEntries(TEXT("AssetPath"), {FSoftObjectPath(F.MeshA)}, NAME_None, {}), MeshesPinLabel)};
	F.Settings->bClearUnmatched = false;
	F.Run(ByName, {Tagged(MakeTargets({F.Left}, {AssetNameA}), TargetsPinLabel)});
	TestTrue(TEXT("Asset Name pairs SM_A with the target labelled by its name"), F.Left->GetStaticMesh() == F.MeshA);
	TestEqual(TEXT("Asset Name shows in the subtitle"), F.Settings->GetAdditionalTitleInformation(), FString(TEXT("By Asset Name")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGAssignStaticMeshesClearTest, "PCGUtils.Params.AssignStaticMeshes.ClearUnmatched", PCGAssignStaticMeshesTests::Flags)
bool FPCGAssignStaticMeshesClearTest::RunTest(const FString&)
{
	using namespace PCGAssignStaticMeshesTests;
	FFixture F;
	const TArray<FPCGTaggedData> Targets = {Tagged(MakeTargets({F.Left, F.Right}, {TEXT("Left"), TEXT("Right")}), TargetsPinLabel)};

	// Nothing connected to Meshes: every target is cleared.
	F.Left->SetStaticMesh(F.MeshA);
	F.Right->SetStaticMesh(F.MeshB);
	TArray<FPCGTaggedData> Outputs;
	FPCGUtilsAssignStaticMeshesResult Result = F.Run({}, Targets, &Outputs);
	TestNull(TEXT("No Meshes: Left cleared"), F.Left->GetStaticMesh());
	TestNull(TEXT("No Meshes: Right cleared"), F.Right->GetStaticMesh());
	TestEqual(TEXT("No Meshes: two changes"), Result.NumChanged, 2);
	TestTrue(TEXT("Cleared entry reports an empty mesh"), Outputs.Num() == 1 && ReadAssigned(Outputs[0], 0).IsNull());

	// Only Left's label has a mesh: Right is cleared.
	F.Right->SetStaticMesh(F.MeshB);
	F.Run({Tagged(MakeMeshes({F.MeshA}, {TEXT("Left")}), MeshesPinLabel)}, Targets);
	TestTrue(TEXT("Matched Left assigned"), F.Left->GetStaticMesh() == F.MeshA);
	TestNull(TEXT("Absent label Right cleared"), F.Right->GetStaticMesh());

	// Clear Unmatched off: an absent label is left alone, with or without anything on Meshes.
	F.Settings->bClearUnmatched = false;
	F.Right->SetStaticMesh(F.MeshB);
	Result = F.Run({}, Targets);
	TestTrue(TEXT("Off, no Meshes: Left untouched"), F.Left->GetStaticMesh() == F.MeshA);
	TestTrue(TEXT("Off, no Meshes: Right untouched"), F.Right->GetStaticMesh() == F.MeshB);
	TestEqual(TEXT("Off, no Meshes: both skipped"), Result.NumSkipped, 2);
	F.Run({Tagged(MakeMeshes({F.MeshB}, {TEXT("Left")}), MeshesPinLabel)}, Targets);
	TestTrue(TEXT("Off: matched Left reassigned"), F.Left->GetStaticMesh() == F.MeshB);
	TestTrue(TEXT("Off: absent Right untouched"), F.Right->GetStaticMesh() == F.MeshB);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGAssignStaticMeshesUnchangedTest, "PCGUtils.Params.AssignStaticMeshes.UnchangedRunTouchesNothing", PCGAssignStaticMeshesTests::Flags)
bool FPCGAssignStaticMeshesUnchangedTest::RunTest(const FString&)
{
	using namespace PCGAssignStaticMeshesTests;
	FFixture F;
	const TArray<FPCGTaggedData> Meshes = {Tagged(MakeMeshes({F.MeshA, F.MeshB}, {TEXT("Left"), TEXT("Right")}), MeshesPinLabel)};
	const TArray<FPCGTaggedData> Targets = {Tagged(MakeTargets({F.Left, F.Right}, {TEXT("Left"), TEXT("Right")}), TargetsPinLabel)};

	int32 MeshChangedEvents = 0;
#if WITH_EDITOR
	F.Left->OnStaticMeshChanged().AddLambda([&MeshChangedEvents](UStaticMeshComponent*) { ++MeshChangedEvents; });
	F.Right->OnStaticMeshChanged().AddLambda([&MeshChangedEvents](UStaticMeshComponent*) { ++MeshChangedEvents; });
#endif

	FPCGUtilsAssignStaticMeshesResult Result = F.Run(Meshes, Targets);
	TestEqual(TEXT("First run changes both"), Result.NumChanged, 2);
#if WITH_EDITOR
	TestEqual(TEXT("First run: SetStaticMesh changed two components"), MeshChangedEvents, 2);
#endif

	MeshChangedEvents = 0;
	Result = F.Run(Meshes, Targets);
	TestEqual(TEXT("Second run changes nothing"), Result.NumChanged, 0);
	TestEqual(TEXT("Second run finds both unchanged"), Result.NumUnchanged, 2);
#if WITH_EDITOR
	TestEqual(TEXT("Second run: no component's mesh changed"), MeshChangedEvents, 0);
#endif

	// Clearing an already-empty component is also a no-op.
	F.Left->SetStaticMesh(nullptr);
	F.Right->SetStaticMesh(nullptr);
	MeshChangedEvents = 0;
	Result = F.Run({}, Targets);
	TestEqual(TEXT("Clearing empty components changes nothing"), Result.NumChanged, 0);
#if WITH_EDITOR
	TestEqual(TEXT("Clearing empty components raises no mesh change"), MeshChangedEvents, 0);
#endif
	return true;
}

// Editor only: both delegates exist only in editor builds.
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGAssignStaticMeshesNoChangeEventsTest, "PCGUtils.Params.AssignStaticMeshes.NoChangeEvents", PCGAssignStaticMeshesTests::Flags)
bool FPCGAssignStaticMeshesNoChangeEventsTest::RunTest(const FString&)
{
	using namespace PCGAssignStaticMeshesTests;
	FFixture F;

	// The PCG tracking manager refreshes graphs from FCoreUObjectDelegates::OnObjectPropertyChanged (and its actor
	// tracker records pre-change state on OnObjectModified). Assigning and clearing must raise neither.
	int32 PropertyChanged = 0;
	int32 Modified = 0;
	const FDelegateHandle PropertyHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
		[&PropertyChanged](UObject*, FPropertyChangedEvent&) { ++PropertyChanged; });
	const FDelegateHandle ModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddLambda([&Modified](UObject*) { ++Modified; });
	ON_SCOPE_EXIT
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyHandle);
		FCoreUObjectDelegates::OnObjectModified.Remove(ModifiedHandle);
	};

	const TArray<FPCGTaggedData> Targets = {Tagged(MakeTargets({F.Left, F.Right}, {TEXT("Left"), TEXT("Right")}), TargetsPinLabel)};
	const FPCGUtilsAssignStaticMeshesResult Assigned = F.Run({Tagged(MakeMeshes({F.MeshA, F.MeshB}, {TEXT("Left"), TEXT("Right")}), MeshesPinLabel)}, Targets);
	const FPCGUtilsAssignStaticMeshesResult Cleared = F.Run({}, Targets);
	TestEqual(TEXT("Assignment happened"), Assigned.NumChanged, 2);
	TestEqual(TEXT("Clearing happened"), Cleared.NumChanged, 2);
	TestEqual(TEXT("No OnObjectPropertyChanged broadcast"), PropertyChanged, 0);
	TestEqual(TEXT("No OnObjectModified broadcast"), Modified, 0);
	return true;
}
#endif // WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGAssignStaticMeshesValidationTest, "PCGUtils.Params.AssignStaticMeshes.Validation", PCGAssignStaticMeshesTests::Flags)
bool FPCGAssignStaticMeshesValidationTest::RunTest(const FString&)
{
	using namespace PCGAssignStaticMeshesTests;
	FFixture F;
	const EAutomationExpectedErrorFlags::MatchType Contains = EAutomationExpectedErrorFlags::Contains;

	// Missing attribute: names the attribute, the setting and the pin/data index.
	{
		AddExpectedError(TEXT("Targets[0]: attribute 'Label' (Target Label Attribute) is missing"), Contains, 1, false);
		const FPCGUtilsAssignStaticMeshesResult Result = F.Run({},
			{Tagged(MakeEntries(TEXT("ComponentReference"), {FSoftObjectPath(F.Left)}, NAME_None, {}), TargetsPinLabel)});
		TestEqual(TEXT("Missing attribute: entry skipped"), Result.NumSkipped, 1);
	}
	{
		AddExpectedError(TEXT("Meshes[0]: attribute 'AssetPath' (Mesh Attribute) is missing"), Contains, 1, false);
		AddExpectedMessage(TEXT("Clear Unmatched was skipped this run"), ELogVerbosity::Warning, Contains, 1, false);
		F.Left->SetStaticMesh(F.MeshA);
		F.Run({Tagged(MakeEntries(NAME_None, {}, TEXT("Label"), {TEXT("Left")}), MeshesPinLabel)},
			{Tagged(MakeTargets({F.Left}, {TEXT("Right")}), TargetsPinLabel)});
		TestTrue(TEXT("An unreadable Meshes data set blocks clearing"), F.Left->GetStaticMesh() == F.MeshA);
	}

	// Wrong type.
	{
		UPCGParamData* Targets = MakeEntries(NAME_None, {}, TEXT("Label"), {TEXT("Left")});
		Targets->Metadata->CreateAttribute<int32>(TEXT("ComponentReference"), 7, false, false);
		AddExpectedError(TEXT("Targets[0]: attribute 'ComponentReference' (Target Component Attribute) is of type"), Contains, 1, false);
		F.Run({}, {Tagged(Targets, TargetsPinLabel)});
	}

	// Duplicate labels, each pin on its own.
	{
		AddExpectedError(TEXT("Meshes[0] entry 1: label 'Left' is already used by Meshes[0] entry 0"), Contains, 1, false);
		F.Left->SetStaticMesh(nullptr);
		F.Run({Tagged(MakeMeshes({F.MeshA, F.MeshB}, {TEXT("Left"), TEXT("Left")}), MeshesPinLabel)},
			{Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel)});
		TestTrue(TEXT("Duplicate mesh label: the first mesh is used"), F.Left->GetStaticMesh() == F.MeshA);
	}
	{
		AddExpectedError(TEXT("Targets[1] entry 0: label 'Left' is already used by Targets[0] entry 0"), Contains, 1, false);
		F.Right->SetStaticMesh(F.MeshB);
		F.Run({Tagged(MakeMeshes({F.MeshA}, {TEXT("Left")}), MeshesPinLabel)},
			{Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel), Tagged(MakeTargets({F.Right}, {TEXT("Left")}), TargetsPinLabel)});
		TestTrue(TEXT("Duplicate target label: the later target is left alone"), F.Right->GetStaticMesh() == F.MeshB);
	}

	// References that do not resolve, or resolve to the wrong class.
	{
		AddExpectedError(TEXT("Targets[0] entry 0: component reference '/Game/Nowhere/Map.Map:PersistentLevel.Gone.Comp' (label 'Left') does not resolve"), Contains, 1, false);
		F.Run({}, {Tagged(MakeEntries(TEXT("ComponentReference"), {FSoftObjectPath(TEXT("/Game/Nowhere/Map.Map:PersistentLevel.Gone.Comp"))}, TEXT("Label"), {TEXT("Left")}), TargetsPinLabel)});
	}
	{
		AddExpectedError(TEXT("(label 'Left') is a Actor, not a Static Mesh Component"), Contains, 1, false);
		F.Run({}, {Tagged(MakeTargets({F.Actor}, {TEXT("Left")}), TargetsPinLabel)});
	}

	// Mesh paths that do not load, or load something that is not a Static Mesh. Neither clears its target.
	{
		AddExpectedError(TEXT("Meshes[0] entry 0: mesh '/Game/PCGAssignMissing/SM_Nope.SM_Nope' (label 'Left') could not be loaded"), Contains, 1, false);
		F.Left->SetStaticMesh(F.MeshA);
		F.Run({Tagged(MakeEntries(TEXT("AssetPath"), {FSoftObjectPath(TEXT("/Game/PCGAssignMissing/SM_Nope.SM_Nope"))}, TEXT("Label"), {TEXT("Left")}), MeshesPinLabel)},
			{Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel)});
		TestTrue(TEXT("A mesh that failed to load leaves its target alone"), F.Left->GetStaticMesh() == F.MeshA);
	}
	{
		UPCGParamData* NotAMesh = NewObject<UPCGParamData>(GetTransientPackage(), TEXT("PCGAssignNotAMesh"), RF_Transient);
		AddExpectedError(TEXT("Meshes[0] entry 0: '/Engine/Transient.PCGAssignNotAMesh' (label 'Left') is a PCGParamData, not a Static Mesh"), Contains, 1, false);
		F.Run({Tagged(MakeEntries(TEXT("AssetPath"), {FSoftObjectPath(NotAMesh)}, TEXT("Label"), {TEXT("Left")}), MeshesPinLabel)},
			{Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel)});
		TestTrue(TEXT("A non-mesh asset leaves its target alone"), F.Left->GetStaticMesh() == F.MeshA);
	}

	// A mesh label with no target is a warning, not an error.
	{
		AddExpectedMessage(TEXT("Meshes[0] entry 0: label 'Nobody' (mesh"), ELogVerbosity::Warning, Contains, 1, false);
		F.Run({Tagged(MakeMeshes({F.MeshB}, {TEXT("Nobody")}), MeshesPinLabel)}, {Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel)});
	}

	// A setting naming no attribute touches nothing.
	{
		F.Settings->TargetLabelAttribute = NAME_None;
		AddExpectedError(TEXT("Target Label Attribute is None"), Contains, 1, false);
		F.Left->SetStaticMesh(F.MeshA);
		TArray<FPCGTaggedData> Outputs;
		F.Run({}, {Tagged(MakeTargets({F.Left}, {TEXT("Left")}), TargetsPinLabel)}, &Outputs);
		TestTrue(TEXT("Broken settings: nothing cleared"), F.Left->GetStaticMesh() == F.MeshA);
		TestEqual(TEXT("Broken settings: no output"), Outputs.Num(), 0);
	}
	return true;
}

#endif
