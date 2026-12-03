// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Components/SplineComponent.h"
#include "Data/PCGBakeSettings.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/AssetManagement/PCGGetActorBakeSaveParameters.h"
#include "GameFramework/Actor.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "PCGActorBase.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Settings/PCGUtilsSettings.h"
#include "UDynamicMesh.h"

namespace PCGWriteSaveParametersTests
{
	constexpr EAutomationTestFlags WriteSaveParamsFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	struct FWriteSaveParamsExecutor : FPCGGetActorBakeSaveParametersElement { using FPCGGetActorBakeSaveParametersElement::ExecuteInternal; };

	APCGActorBase* BakeActor(const FString& Name = TEXT("Cliff"), const FString& Folder = TEXT("/Game/Baked/"))
	{
		APCGActorBase* Result = NewObject<APCGActorBase>();
		Result->BakeSettings.BakedAssetSaveName = Name;
		Result->BakeSettings.BakedAssetSavePath.Path = Folder;
		return Result;
	}

	struct FWriteSaveParamsFixture
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGGetActorBakeSaveParametersSettings* Settings = nullptr;
		UPCGNode* Node = Graph->AddNodeOfType(Settings);

		explicit FWriteSaveParamsFixture(bool bWrite = true)
		{
#if WITH_EDITOR
			FPCGPreConfiguredSettingsInfo Info(static_cast<int32>(bWrite
				? UPCGGetActorBakeSaveParametersSettings::EPreset::WriteSaveParameters
				: UPCGGetActorBakeSaveParametersSettings::EPreset::GetActorBakeSaveParameters));
			Settings->ApplyPreconfiguredSettings(Info);
#else
			Settings->bUseInputData = Settings->bWriteToDataDomain = bWrite;
			Settings->SaveParametersSource = bWrite ? EPCGUtilsSaveParametersSource::PreferBakeSettings : EPCGUtilsSaveParametersSource::RequireBakeSettings;
#endif
		}

		/** Runs with Self = an actor that owns a fresh PCG component; null runs with no component or actor at all. */
		TArray<FPCGTaggedData> Run(AActor* Self, const TArray<FPCGTaggedData>& Inputs = {}, UPCGComponent* Component = nullptr)
		{
			Node->UpdateAfterSettingsChangeDuringCreation();
			FPCGContext Context;
			Context.Node = Node;
			Context.InputData.TaggedData = Inputs;
			Context.ExecutionSource = Component ? Component : (Self ? NewObject<UPCGComponent>(Self) : nullptr);
			FWriteSaveParamsExecutor().ExecuteInternal(&Context);
			return Context.OutputData.TaggedData;
		}
	};

	FPCGTaggedData WriteSaveParamsInput(UPCGData* Data, const FString& Tag)
	{
		FPCGTaggedData Result;
		Result.Data = Data;
		Result.Pin = PCGPinConstants::DefaultInputLabel;
		Result.Tags.Add(Tag);
		return Result;
	}

	template<typename T>
	T DataValue(const UPCGData* Data, FName Name, FPCGMetadataDomainID Domain = PCGMetadataDomainID::Data)
	{
		const FPCGMetadataAttribute<T>* Attribute = Data && Data->ConstMetadata()
			? Data->ConstMetadata()->GetConstTypedAttribute<T>(FPCGAttributeIdentifier(Name, Domain)) : nullptr;
		return Attribute ? Attribute->GetValueFromItemKey(PCGFirstEntryKey) : T{};
	}

	void SetDataString(UPCGData* Data, FName Name, const FString& Value)
	{
		PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(Data), Name, Value);
	}

	UPCGDynamicMeshData* OneTriangleMesh()
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		const int32 A = Mesh.AppendVertex(FVector3d(0, 0, 0));
		const int32 B = Mesh.AppendVertex(FVector3d(100, 0, 0));
		const int32 C = Mesh.AppendVertex(FVector3d(0, 100, 0));
		Mesh.AppendTriangle(A, B, C);
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(MoveTemp(Mesh));
		return Data;
	}

	UPCGSplineData* TwoPointSpline()
	{
		UPCGSplineData* Data = NewObject<UPCGSplineData>();
		TArray<FSplinePoint> Points;
		Points.Emplace(0.f, FVector(0, 0, 0));
		Points.Emplace(1.f, FVector(500, 0, 0));
		Data->Initialize(Points, false, FTransform::Identity);
		return Data;
	}

	FString ExpectedLabelPart(const AActor* Actor)
	{
		FString Label;
#if WITH_EDITOR
		Label = Actor->GetActorLabel(false);
#endif
		return Label.IsEmpty() ? Actor->GetName() : Label;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsTypelessTest, "PCGUtils.BakeParameters.Write.TypelessPassThrough", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsTypelessTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	FWriteSaveParamsFixture F;
	TestTrue(TEXT("Write preset is the typeless pass-through"), F.Settings->HasDynamicPins());
	TestTrue(TEXT("Write preset prefers bake settings"), F.Settings->SaveParametersSource == EPCGUtilsSaveParametersSource::PreferBakeSettings);
	F.Settings->AssetLabel = TEXT("_LOD");
	APCGActorBase* Self = BakeActor();

	UPCGDynamicMeshData* Mesh = OneTriangleMesh();
	SetDataString(Mesh, TEXT("Label"), TEXT("_Rock"));
	SetDataString(Mesh, TEXT("KeepMe"), TEXT("MeshValue"));
	UPCGSplineData* Spline = TwoPointSpline();
	PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(Spline), TEXT("Label"), FName(TEXT("_Path")));
	UPCGPointData* Points = NewObject<UPCGPointData>();
	Points->GetMutablePoints().SetNum(4);

	const TArray<FPCGTaggedData> Outputs = F.Run(Self, {WriteSaveParamsInput(Mesh, TEXT("MeshTag")), WriteSaveParamsInput(Spline, TEXT("SplineTag")), WriteSaveParamsInput(Points, TEXT("PointTag"))});
	if (!TestEqual(TEXT("One output per input"), Outputs.Num(), 3)) return false;

	const UPCGDynamicMeshData* OutMesh = Cast<const UPCGDynamicMeshData>(Outputs[0].Data);
	const UPCGSplineData* OutSpline = Cast<const UPCGSplineData>(Outputs[1].Data);
	// Legacy point data in, point array data out: the plugin never hands the legacy class on.
	const UPCGPointArrayData* OutPoints = Cast<const UPCGPointArrayData>(Outputs[2].Data);
	if (!TestNotNull(TEXT("DynMesh stays DynMesh"), OutMesh) || !TestNotNull(TEXT("Spline stays spline"), OutSpline) || !TestNotNull(TEXT("Points come out as point array data"), OutPoints)) return false;
	TestTrue(TEXT("Upstream mesh is not mutated"), OutMesh != Mesh);
	TestEqual(TEXT("Mesh geometry preserved"), OutMesh->GetDynamicMesh()->GetTriangleCount(), 1);
	TestEqual(TEXT("Spline geometry preserved"), OutSpline->GetNumSegments(), 1);
	TestEqual(TEXT("Point count preserved"), OutPoints->GetNumPoints(), 4);
	TestTrue(TEXT("Tags preserved"), Outputs[0].Tags.Contains(TEXT("MeshTag")) && Outputs[1].Tags.Contains(TEXT("SplineTag")) && Outputs[2].Tags.Contains(TEXT("PointTag")));
	TestEqual(TEXT("Other @Data preserved"), DataValue<FString>(OutMesh, TEXT("KeepMe")), FString(TEXT("MeshValue")));

	const FString Names[] = {TEXT("Cliff_Rock_LOD"), TEXT("Cliff_Path_LOD"), TEXT("Cliff_LOD")};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TestEqual(TEXT("Base + @Data label + node label"), DataValue<FString>(Outputs[Index].Data, TEXT("AssetName")), Names[Index]);
		TestEqual(TEXT("Folder"), DataValue<FString>(Outputs[Index].Data, TEXT("AssetPath")), FString(TEXT("/Game/Baked")));
		TestEqual(TEXT("Reference"), DataValue<FSoftObjectPath>(Outputs[Index].Data, TEXT("Asset")), FSoftObjectPath(TEXT("/Game/Baked/") + Names[Index] + TEXT(".") + Names[Index]));
		TestEqual(TEXT("Pin"), Outputs[Index].Pin, PCGPinConstants::DefaultOutputLabel);
	}
	TestNull(TEXT("Input @Data untouched"), Mesh->ConstMetadata()->GetConstAttribute(FPCGAttributeIdentifier(TEXT("AssetName"), PCGMetadataDomainID::Data)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsPinTypesTest, "PCGUtils.BakeParameters.Write.PinTypesFollowDynMesh", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsPinTypesTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	FWriteSaveParamsFixture F;
	F.Node->UpdateAfterSettingsChangeDuringCreation();
	UPCGPin* In = F.Node->GetInputPin(PCGPinConstants::DefaultInputLabel);
	UPCGPin* Out = F.Node->GetOutputPin(PCGPinConstants::DefaultOutputLabel);
	if (!TestNotNull(TEXT("In"), In) || !TestNotNull(TEXT("Out"), Out)) return false;
	const FPCGDataTypeIdentifier Any{EPCGDataType::Any}, DynMesh{EPCGDataType::DynamicMesh};
	TestTrue(TEXT("Disconnected In is Any"), In->GetCurrentTypesID() == Any);
	// An engine node from another plugin, reached by name so this module needs no dependency on its type.
	UClass* CreateMeshClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGGeometryScriptInterop.PCGCreateEmptyDynamicMeshSettings"));
	if (!TestNotNull(TEXT("Create Empty Dynamic Mesh node class"), CreateMeshClass)) return false;
	UPCGSettings* CreateSettings = nullptr;
	UPCGNode* CreateMesh = F.Graph->AddNodeOfType(CreateMeshClass, CreateSettings);
	UPCGPin* MeshOut = CreateMesh ? CreateMesh->GetOutputPin(PCGPinConstants::DefaultOutputLabel) : nullptr;
	if (!TestNotNull(TEXT("DynMesh output pin"), MeshOut)) return false;
	In->AddEdgeTo(MeshOut);
	TestTrue(TEXT("Upstream DynMesh specializes In"), In->GetCurrentTypesID() == DynMesh);
	TestTrue(TEXT("Upstream DynMesh specializes Out"), Out->GetCurrentTypesID() == DynMesh);
	In->BreakAllEdges();
	TestTrue(TEXT("Disconnect restores Any"), Out->GetCurrentTypesID() == Any);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsFallbackTest, "PCGUtils.BakeParameters.Write.FallbackModes", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsFallbackTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	FWriteSaveParamsFixture F;
	UPCGPointData* Data = NewObject<UPCGPointData>();
	AActor* Plain = NewObject<AActor>();

	// Prefer, actor without BakeSettings: node settings, verbatim.
	F.Settings->DefaultSavePath = TEXT("Game\\Fallback\\");
	F.Settings->DefaultBaseName = TEXT("Rock");
	TArray<FPCGTaggedData> Outputs = F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))});
	if (!TestEqual(TEXT("Prefer: one output"), Outputs.Num(), 1)) return false;
	TestEqual(TEXT("Prefer: node base name"), DataValue<FString>(Outputs[0].Data, TEXT("AssetName")), FString(TEXT("Rock")));
	TestEqual(TEXT("Prefer: node folder normalized like bake settings"), DataValue<FString>(Outputs[0].Data, TEXT("AssetPath")), FString(TEXT("/Game/Fallback")));

	// Prefer, actor with BakeSettings: bake settings win over the node's.
	Outputs = F.Run(BakeActor(), {WriteSaveParamsInput(Data, TEXT("T"))});
	TestEqual(TEXT("Prefer: bake settings used when present"), DataValue<FString>(Outputs[0].Data, TEXT("AssetName")), FString(TEXT("Cliff")));
	TestEqual(TEXT("Prefer: bake folder used when present"), DataValue<FString>(Outputs[0].Data, TEXT("AssetPath")), FString(TEXT("/Game/Baked")));

	// Node Settings: bake settings ignored.
	F.Settings->SaveParametersSource = EPCGUtilsSaveParametersSource::NodeSettings;
	Outputs = F.Run(BakeActor(), {WriteSaveParamsInput(Data, TEXT("T"))});
	TestEqual(TEXT("Node Settings: bake settings ignored"), DataValue<FString>(Outputs[0].Data, TEXT("AssetName")), FString(TEXT("Rock")));

	// Empty folder: Project Settings default.
	F.Settings->DefaultSavePath.Empty();
	Outputs = F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))});
	FString ProjectFolder = GetDefault<UPCGUtilsSettings>()->DefaultAssetSavePath.Path.Replace(TEXT("\\"), TEXT("/"));
	while (ProjectFolder.EndsWith(TEXT("/"))) ProjectFolder.LeftChopInline(1);
	if (!ProjectFolder.StartsWith(TEXT("/"))) ProjectFolder = TEXT("/") + ProjectFolder;
	TestEqual(TEXT("Empty Default Save Path uses the project setting"), DataValue<FString>(Outputs[0].Data, TEXT("AssetPath")), ProjectFolder);

	// Empty name: derived, deterministic, distinct per actor.
	F.Settings->DefaultBaseName.Empty();
	F.Settings->DefaultSavePath = TEXT("/Game/Fallback");
	UPCGComponent* PlainComponent = NewObject<UPCGComponent>(Plain, TEXT("FirstPCGComponent"));
	const FString First = DataValue<FString>(F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))}, PlainComponent)[0].Data, TEXT("AssetName"));
	const FString Again = DataValue<FString>(F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))}, PlainComponent)[0].Data, TEXT("AssetName"));
	AActor* OtherPlain = NewObject<AActor>();
	const FString Other = DataValue<FString>(F.Run(OtherPlain, {WriteSaveParamsInput(Data, TEXT("T"))})[0].Data, TEXT("AssetName"));
	const FString Prefix = ExpectedLabelPart(Plain) + TEXT("_") + F.Graph->GetName() + TEXT("_");
	TestTrue(*FString::Printf(TEXT("Derived name '%s' is {Label}_{Graph}_{Id}"), *First), First.StartsWith(Prefix) && First.Len() == Prefix.Len() + 8);
	TestEqual(TEXT("Derived name is deterministic"), Again, First);
	TestNotEqual(TEXT("Two actors do not collide"), Other, First);
	UPCGComponent* SecondComponent = NewObject<UPCGComponent>(Plain, TEXT("SecondPCGComponent"));
	const FString SecondOnSameActor = DataValue<FString>(F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))}, SecondComponent)[0].Data, TEXT("AssetName"));
	TestNotEqual(TEXT("Two components on one actor do not collide"), SecondOnSameActor, First);

	// Require: today's error, input passed through unchanged.
	F.Settings->SaveParametersSource = EPCGUtilsSaveParametersSource::RequireBakeSettings;
	AddExpectedError(TEXT("has no BakeSettings property; Save Parameters Source is Bake Settings Required"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Outputs = F.Run(Plain, {WriteSaveParamsInput(Data, TEXT("T"))});
	if (!TestEqual(TEXT("Require: input preserved"), Outputs.Num(), 1)) return false;
	TestTrue(TEXT("Require: original data forwarded"), Outputs[0].Data == Data);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsNoActorTest, "PCGUtils.BakeParameters.Write.NoActor", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsNoActorTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	FWriteSaveParamsFixture F;
	UPCGPointData* Data = NewObject<UPCGPointData>();
	F.Settings->DefaultSavePath = TEXT("/Game/Loose");
	F.Settings->DefaultBaseName = TEXT("Loose");
	TArray<FPCGTaggedData> Outputs = F.Run(nullptr, {WriteSaveParamsInput(Data, TEXT("T"))});
	if (!TestEqual(TEXT("No actor with a base name works"), Outputs.Num(), 1)) return false;
	TestEqual(TEXT("No actor: node name"), DataValue<FString>(Outputs[0].Data, TEXT("AssetName")), FString(TEXT("Loose")));
	F.Settings->DefaultBaseName.Empty();
	AddExpectedError(TEXT("Default Base Name is empty and there is no source actor or PCG component"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Outputs = F.Run(nullptr, {WriteSaveParamsInput(Data, TEXT("T"))});
	if (!TestEqual(TEXT("Nothing to derive from: input preserved"), Outputs.Num(), 1)) return false;
	TestTrue(TEXT("Nothing to derive from: original data"), Outputs[0].Data == Data);
	F.Settings->SaveParametersSource = EPCGUtilsSaveParametersSource::RequireBakeSettings;
	AddExpectedError(TEXT("Self has no source actor"), EAutomationExpectedErrorFlags::Contains, 1, false);
	F.Run(nullptr, {WriteSaveParamsInput(Data, TEXT("T"))});

	// Per-input actor read from @Data.ActorReference, falling back to Self when absent.
	F.Settings->SaveParametersSource = EPCGUtilsSaveParametersSource::PreferBakeSettings;
	F.Settings->DefaultBaseName = TEXT("Loose");
	F.Settings->bReadSourceActorFromData = true;
	APCGActorBase* Referenced = BakeActor(TEXT("Referenced"), TEXT("/Game/Other"));
	UPCGPointData* WithRef = NewObject<UPCGPointData>();
	PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(WithRef), TEXT("ActorReference"), FSoftObjectPath(Referenced));
	UPCGPointData* WithBadRef = NewObject<UPCGPointData>();
	SetDataString(WithBadRef, TEXT("ActorReference"), TEXT("/Game/Nowhere.Nowhere:PersistentLevel.Missing"));
	AddExpectedError(TEXT("input 2, @Data.ActorReference is '/Game/Nowhere.Nowhere:PersistentLevel.Missing', which is not a loaded object"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Outputs = F.Run(BakeActor(TEXT("Self")), {WriteSaveParamsInput(WithRef, TEXT("A")), WriteSaveParamsInput(Data, TEXT("B")), WriteSaveParamsInput(WithBadRef, TEXT("C"))});
	if (!TestEqual(TEXT("Every input output"), Outputs.Num(), 3)) return false;
	TestEqual(TEXT("@Data actor used"), DataValue<FString>(Outputs[0].Data, TEXT("AssetName")), FString(TEXT("Referenced")));
	TestEqual(TEXT("@Data actor folder"), DataValue<FString>(Outputs[0].Data, TEXT("AssetPath")), FString(TEXT("/Game/Other")));
	TestEqual(TEXT("No attribute: Self"), DataValue<FString>(Outputs[1].Data, TEXT("AssetName")), FString(TEXT("Self")));
	TestTrue(TEXT("Unresolved actor: input forwarded unchanged"), Outputs[2].Data == WithBadRef);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsParityTest, "PCGUtils.BakeParameters.Write.ParityWithBakeSettings", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsParityTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	// A PCGActorBase-style name: group label + GUID, as OnConstruction writes it, and a messy folder.
	APCGActorBase* Self = BakeActor(TEXT("DefaultGroup_0123456789ABCDEF0123456789ABCDEF"), TEXT(" Game\\Baked\\Cliffs// "));
	const FString Label = TEXT("_Barnacles");
	const FSoftObjectPath HelperPath = Self->BakeSettings.GetBakedAssetObjectPath(Label);

	FWriteSaveParamsFixture Write;
	UPCGPointData* Data = NewObject<UPCGPointData>();
	SetDataString(Data, TEXT("Label"), Label);
	const TArray<FPCGTaggedData> WriteOut = Write.Run(Self, {WriteSaveParamsInput(Data, TEXT("T"))});

	FWriteSaveParamsFixture Legacy(false);
	Legacy.Settings->AssetLabel = Label;
	const TArray<FPCGTaggedData> LegacyOut = Legacy.Run(Self);
	if (!TestEqual(TEXT("Write output"), WriteOut.Num(), 1) || !TestEqual(TEXT("Legacy output"), LegacyOut.Num(), 1)) return false;

	const FString Name = DataValue<FString>(WriteOut[0].Data, TEXT("AssetName"));
	const FString Path = DataValue<FString>(WriteOut[0].Data, TEXT("AssetPath"));
	const FSoftObjectPath Reference = DataValue<FSoftObjectPath>(WriteOut[0].Data, TEXT("Asset"));
	TestEqual(TEXT("Name = BakedAssetSaveName + label, no group prefix added"), Name, Self->BakeSettings.BakedAssetSaveName + Label);
	TestEqual(TEXT("Folder normalized"), Path, FString(TEXT("/Game/Baked/Cliffs")));
	TestEqual(TEXT("Reference matches FPCGUtilsBakeSettings::GetBakedAssetObjectPath (the bake subgraphs' path)"), Reference, HelperPath);
	TestEqual(TEXT("Name matches the legacy entry"), Name, DataValue<FString>(LegacyOut[0].Data, TEXT("AssetName"), PCGMetadataDomainID::Elements));
	TestEqual(TEXT("Folder matches the legacy entry"), Path, DataValue<FString>(LegacyOut[0].Data, TEXT("AssetPath"), PCGMetadataDomainID::Elements));
	TestEqual(TEXT("Reference matches the legacy entry"), Reference, DataValue<FSoftObjectPath>(LegacyOut[0].Data, TEXT("Asset"), PCGMetadataDomainID::Elements));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWriteSaveParamsLegacyTest, "PCGUtils.BakeParameters.Write.LegacyNodesAndPresets", PCGWriteSaveParametersTests::WriteSaveParamsFlags)
bool FWriteSaveParamsLegacyTest::RunTest(const FString&)
{
	using namespace PCGWriteSaveParametersTests;
	UPCGGetActorBakeSaveParametersSettings* Constant = NewObject<UPCGGetActorBakeSaveParametersSettings>();
	Constant->AssetLabel = TEXT("_Kept");
	Constant->ApplyLegacyLoadDefaults();
	TestTrue(TEXT("Legacy nodes require bake settings"), Constant->SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings);
	TestEqual(TEXT("Legacy constant label kept"), Constant->AssetLabel, FString(TEXT("_Kept")));
	UPCGGetActorBakeSaveParametersSettings* Stream = NewObject<UPCGGetActorBakeSaveParametersSettings>();
	Stream->bUseInputData = true;
	Stream->AssetLabel = TEXT("_WasHidden");
	Stream->ApplyLegacyLoadDefaults();
	TestTrue(TEXT("Legacy input-mode label (hidden, ignored before) is cleared"), Stream->AssetLabel.IsEmpty());
	TestTrue(TEXT("New nodes prefer bake settings"), GetDefault<UPCGGetActorBakeSaveParametersSettings>()->SaveParametersSource == EPCGUtilsSaveParametersSource::PreferBakeSettings);
#if WITH_EDITOR
	FWriteSaveParamsFixture Legacy(false);
	TestEqual(TEXT("Legacy preset title"), Legacy.Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("Param | Get Actor Bake Save Parameters")));
	TestTrue(TEXT("Legacy preset has no input"), Legacy.Settings->InputPinProperties().IsEmpty());
	TestTrue(TEXT("Legacy preset requires bake settings"), Legacy.Settings->SaveParametersSource == EPCGUtilsSaveParametersSource::RequireBakeSettings);
	FWriteSaveParamsFixture Write;
	TestEqual(TEXT("Write preset title"), Write.Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("Param | Write Save Parameters")));
	TestTrue(TEXT("Write preset subtitle empty by default"), Write.Settings->GetAdditionalTitleInformation().IsEmpty());
	Write.Settings->SaveParametersSource = EPCGUtilsSaveParametersSource::NodeSettings;
	TestEqual(TEXT("Write subtitle shows a non-default source"), Write.Settings->GetAdditionalTitleInformation(), FString(TEXT("Node Settings")));
	const TArray<FPCGPreConfiguredSettingsInfo> Presets = GetDefault<UPCGGetActorBakeSaveParametersSettings>()->GetPreconfiguredInfo();
	if (TestEqual(TEXT("Two palette entries"), Presets.Num(), 2))
	{
		TestEqual(TEXT("Entry 0 label"), Presets[0].Label.ToString(), FString(TEXT("Param | Get Actor Bake Save Parameters")));
		TestEqual(TEXT("Entry 1 label"), Presets[1].Label.ToString(), FString(TEXT("Param | Write Save Parameters")));
	}
#endif
	return true;
}

#endif
