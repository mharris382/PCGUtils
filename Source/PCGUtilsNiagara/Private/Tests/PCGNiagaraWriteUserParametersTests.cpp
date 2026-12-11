// Copyright Max Harris

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/PCGNiagaraWriteUserParameters.h"

#include "PCGContext.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"

#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceArrayFloat.h"
#include "NiagaraDataInterfaceArrayFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"

#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace PCGNiagaraWriteUserParametersTests
{
	constexpr EAutomationTestFlags NiagaraWriteTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	const TCHAR* TestTexturePath = TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture");

	struct FNiagaraWriteExposedElement : FPCGNiagaraWriteUserParametersElement
	{
		using FPCGNiagaraWriteUserParametersElement::ExecuteInternal;
	};

	FNiagaraTypeDefinition NiagaraVectorArrayDef()
	{
		return FNiagaraTypeDefinition(UNiagaraDataInterfaceArrayFloat3::StaticClass());
	}

	/** A transient system with user parameters Speed (float), Offset (vec3), Tint (color), Tex (texture), Points (vector array), PointCount (int). */
	UNiagaraSystem* MakeNiagaraTestSystem()
	{
		UNiagaraSystem* System = NewObject<UNiagaraSystem>(GetTransientPackage(), NAME_None, RF_Transient);
		FNiagaraUserRedirectionParameterStore& Params = System->GetExposedParameters();
		Params.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Speed")), true);
		Params.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.Offset")), true);
		Params.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetColorDef(), TEXT("User.Tint")), true);
		Params.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetUTextureDef(), TEXT("User.Tex")), true);
		Params.AddParameter(FNiagaraVariable(NiagaraVectorArrayDef(), TEXT("User.Points")), true);
		Params.AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(), TEXT("User.PointCount")), true);
		return System;
	}

	/** An editor-type world holding one actor with an unregistered, inactive Niagara component using the test system. */
	struct FNiagaraWriteFixture
	{
		UWorld* World = nullptr;
		UNiagaraComponent* Component = nullptr;

		FNiagaraWriteFixture()
		{
			World = UWorld::CreateWorld(EWorldType::Editor, false);
			FActorSpawnParameters Spawn;
			Spawn.Name = TEXT("NiagaraTestActor");
			AActor* Actor = World->SpawnActor<AActor>(Spawn);
			Component = NewObject<UNiagaraComponent>(Actor, TEXT("FX"), RF_Transactional);
			Component->SetAutoActivate(false);
			Component->SetAsset(MakeNiagaraTestSystem());
		}

		~FNiagaraWriteFixture()
		{
			World->DestroyWorld(false);
		}

		FSoftObjectPath Path() const { return FSoftObjectPath(Component); }
	};

	/** An attribute set with one entry per component path, under the attribute ComponentReference. */
	UPCGParamData* MakeNiagaraTargets(const TArray<FSoftObjectPath>& Paths)
	{
		UPCGParamData* Param = NewObject<UPCGParamData>();
		FPCGMetadataAttribute<FSoftObjectPath>* Attribute = Param->Metadata->CreateAttribute<FSoftObjectPath>(TEXT("ComponentReference"), FSoftObjectPath(), false, false);
		for (const FSoftObjectPath& Path : Paths)
		{
			Attribute->SetValue(Param->Metadata->AddEntry(), Path);
		}
		return Param;
	}

	template <typename T>
	void SetNiagaraTestValue(UPCGParamData* Param, FName Name, const T& Value)
	{
		FPCGMetadataAttribute<T>* Attribute = Param->Metadata->FindOrCreateAttribute<T>(Name, T(), false, false);
		Attribute->SetValue(0, Value);
	}

	UPCGPointArrayData* MakeNiagaraTestPoints(const TArray<FVector>& Positions)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Positions.Num());
		TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Positions[Index]);
		}
		return Points;
	}

	struct FNiagaraWriteInput
	{
		const UPCGData* Data = nullptr;
		FName Pin;
		TArray<FString> Tags;
	};

	TArray<FPCGTaggedData> RunNiagaraWrite(UPCGNiagaraWriteUserParametersSettings* Settings, const TArray<FNiagaraWriteInput>& Inputs)
	{
		FPCGContext Context;
		Context.InputData.TaggedData.Emplace_GetRef().Data = Settings;
		for (const FNiagaraWriteInput& Input : Inputs)
		{
			FPCGTaggedData& Tagged = Context.InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Input.Data;
			Tagged.Pin = Input.Pin;
			Tagged.Tags = TSet<FString>(Input.Tags);
		}
		FNiagaraWriteExposedElement().ExecuteInternal(&Context);
		return Context.OutputData.TaggedData;
	}

	FPCGNiagaraUserParameterMapping NiagaraMapping(const TCHAR* Source, FName Parameter, EPCGNiagaraUserParameterType Type = EPCGNiagaraUserParameterType::Auto)
	{
		FPCGNiagaraUserParameterMapping Mapping;
		Mapping.Source.Update(Source);
		Mapping.UserParameterName = Parameter;
		Mapping.Type = Type;
		return Mapping;
	}

	FNiagaraVariant NiagaraOverride(const UNiagaraComponent* Component, const FNiagaraTypeDefinition& Type, const TCHAR* Name)
	{
		return Component->FindParameterOverride(FNiagaraVariableBase(Type, Name));
	}

	bool ReadNiagaraOverrideFloat(const UNiagaraComponent* Component, const TCHAR* Name, float& Out)
	{
		const FNiagaraVariant Value = NiagaraOverride(Component, FNiagaraTypeDefinition::GetFloatDef(), Name);
		if (Value.GetNumBytes() != sizeof(float))
		{
			return false;
		}
		FMemory::Memcpy(&Out, Value.GetBytes(), sizeof(float));
		return true;
	}

	bool ReadNiagaraOverrideInt(const UNiagaraComponent* Component, const TCHAR* Name, int32& Out)
	{
		const FNiagaraVariant Value = NiagaraOverride(Component, FNiagaraTypeDefinition::GetIntDef(), Name);
		if (Value.GetNumBytes() != sizeof(int32))
		{
			return false;
		}
		FMemory::Memcpy(&Out, Value.GetBytes(), sizeof(int32));
		return true;
	}

	bool ReadNiagaraOverrideVec3(const UNiagaraComponent* Component, const TCHAR* Name, FVector3f& Out)
	{
		const FNiagaraVariant Value = NiagaraOverride(Component, FNiagaraTypeDefinition::GetVec3Def(), Name);
		if (Value.GetNumBytes() != sizeof(FVector3f))
		{
			return false;
		}
		FMemory::Memcpy(&Out, Value.GetBytes(), sizeof(FVector3f));
		return true;
	}

	/** The persisted (override) vector array, as the editor would save it. */
	TArray<FVector> ReadNiagaraOverrideVectorArray(const UNiagaraComponent* Component, const TCHAR* Name)
	{
		const FNiagaraVariant Value = NiagaraOverride(Component, NiagaraVectorArrayDef(), Name);
		const UNiagaraDataInterfaceArrayFloat3* Array = Cast<UNiagaraDataInterfaceArrayFloat3>(Value.GetDataInterface());
		return Array ? Array->FloatData : TArray<FVector>();
	}

	void TestNiagaraVectors(FAutomationTestBase& Test, const TCHAR* What, const TArray<FVector>& Actual, const TArray<FVector>& Expected)
	{
		auto Describe = [](const TArray<FVector>& Values)
		{
			FString Text;
			for (const FVector& Value : Values)
			{
				Text += FString::Printf(TEXT("(%g, %g, %g) "), Value.X, Value.Y, Value.Z);
			}
			return Text;
		};
		Test.TestTrue(*FString::Printf(TEXT("%s: got [%s], expected [%s]"), What, *Describe(Actual), *Describe(Expected)), Actual == Expected);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWriteScalarsTest, "PCGUtils.Niagara.WriteUserParameters.Scalars", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWriteScalarsTest::RunTest(const FString&)
{
	using namespace PCGNiagaraWriteUserParametersTests;
	FNiagaraWriteFixture Fixture;
	if (!TestNotNull(TEXT("The test system's Speed parameter reached the component"),
		Fixture.Component->GetOverrideParameters().FindParameterOffset(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Speed")))))
	{
		return false;
	}

	UPCGParamData* Targets = MakeNiagaraTargets({Fixture.Path()});
	SetNiagaraTestValue<double>(Targets, TEXT("SpeedValue"), 2.5);
	SetNiagaraTestValue<FVector>(Targets, TEXT("OffsetValue"), FVector(1, 2, 3));
	SetNiagaraTestValue<FVector4>(Targets, TEXT("TintValue"), FVector4(0.25, 0.5, 0.75, 1.0));
	SetNiagaraTestValue<FSoftObjectPath>(Targets, TEXT("TexturePath"), FSoftObjectPath(TestTexturePath));

	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	Settings->Parameters.Add(NiagaraMapping(TEXT("SpeedValue"), TEXT("Speed")));
	// The "User." prefix is accepted.
	Settings->Parameters.Add(NiagaraMapping(TEXT("OffsetValue"), TEXT("User.Offset"), EPCGNiagaraUserParameterType::Vector3));
	// Auto writes a Vector4 into a LinearColor parameter.
	Settings->Parameters.Add(NiagaraMapping(TEXT("TintValue"), TEXT("Tint")));
	Settings->Parameters.Add(NiagaraMapping(TEXT("TexturePath"), TEXT("Tex"), EPCGNiagaraUserParameterType::Texture));

	const TArray<FPCGTaggedData> Outputs = RunNiagaraWrite(Settings, {{Targets, PCGPinConstants::DefaultInputLabel}});
	TestEqual(TEXT("Out passes In through"), Outputs.Num(), 1);
	if (Outputs.Num() == 1)
	{
		TestTrue(TEXT("Out is the In data itself"), Outputs[0].Data == Targets);
		TestEqual(TEXT("Out is on the Out pin"), Outputs[0].Pin, PCGPinConstants::DefaultOutputLabel);
	}

	float Speed = 0;
	TestTrue(TEXT("Speed is stored as a parameter override"), ReadNiagaraOverrideFloat(Fixture.Component, TEXT("User.Speed"), Speed));
	TestEqual(TEXT("Speed value"), Speed, 2.5f);

	FVector3f Offset = FVector3f::ZeroVector;
	TestTrue(TEXT("Offset (written as User.Offset) is stored as an override"), ReadNiagaraOverrideVec3(Fixture.Component, TEXT("User.Offset"), Offset));
	TestTrue(TEXT("Offset value is (1, 2, 3)"), Offset.Equals(FVector3f(1, 2, 3)));

	const FNiagaraVariant Tint = NiagaraOverride(Fixture.Component, FNiagaraTypeDefinition::GetColorDef(), TEXT("User.Tint"));
	if (TestEqual(TEXT("Tint is stored as a color override"), Tint.GetNumBytes(), int32(sizeof(FLinearColor))))
	{
		FLinearColor Color;
		FMemory::Memcpy(&Color, Tint.GetBytes(), sizeof(FLinearColor));
		TestTrue(TEXT("Tint value is (0.25, 0.5, 0.75, 1)"), Color.Equals(FLinearColor(0.25f, 0.5f, 0.75f, 1.0f)));
	}

	const UObject* Texture = NiagaraOverride(Fixture.Component, FNiagaraTypeDefinition::GetUTextureDef(), TEXT("User.Tex")).GetUObject();
	TestNotNull(TEXT("Texture is stored as an override"), Texture);
	TestTrue(TEXT("Texture is the asset the path names"), Texture && FSoftObjectPath(Texture) == FSoftObjectPath(TestTexturePath));

	// The live parameter store holds the same values (what a running system reads).
	const FNiagaraVariant Current = Fixture.Component->GetCurrentParameterValue(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Speed")));
	if (TestEqual(TEXT("Speed is in the live parameter store"), Current.GetNumBytes(), int32(sizeof(float))))
	{
		float Live = 0;
		FMemory::Memcpy(&Live, Current.GetBytes(), sizeof(float));
		TestEqual(TEXT("Live Speed value"), Live, 2.5f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWriteUnknownParameterTest, "PCGUtils.Niagara.WriteUserParameters.UnknownParameterWarns", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWriteUnknownParameterTest::RunTest(const FString&)
{
	using namespace PCGNiagaraWriteUserParametersTests;
	FNiagaraWriteFixture Fixture;
	UPCGParamData* Targets = MakeNiagaraTargets({Fixture.Path()});
	SetNiagaraTestValue<double>(Targets, TEXT("SpeedValue"), 7.0);

	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	Settings->Parameters.Add(NiagaraMapping(TEXT("SpeedValue"), TEXT("Missing")));
	Settings->Parameters.Add(NiagaraMapping(TEXT("SpeedValue"), TEXT("Offset")));
	Settings->Parameters.Add(NiagaraMapping(TEXT("SpeedValue"), TEXT("Speed")));

	AddExpectedMessage(TEXT("Parameters[0]: user parameter 'User.Missing' does not exist on Niagara System"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("Parameters[1]: user parameter 'User.Offset' on component 'NiagaraTestActor.FX' has type Vector3f, but the value is Float"),ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	RunNiagaraWrite(Settings, {{Targets, PCGPinConstants::DefaultInputLabel}});

	float Speed = 0;
	TestTrue(TEXT("The valid parameter is still written"), ReadNiagaraOverrideFloat(Fixture.Component, TEXT("User.Speed"), Speed));
	TestEqual(TEXT("Speed value"), Speed, 7.0f);
	TestTrue(TEXT("The unknown parameter is not added to the component"),
		Fixture.Component->GetOverrideParameters().FindParameterOffset(FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Missing"))) == nullptr);
	FVector3f Offset;
	TestFalse(TEXT("The mistyped parameter is not written"), ReadNiagaraOverrideVec3(Fixture.Component, TEXT("User.Offset"), Offset));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWriteMissingReferenceTest, "PCGUtils.Niagara.WriteUserParameters.MissingComponentReference", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWriteMissingReferenceTest::RunTest(const FString&)
{
	using namespace PCGNiagaraWriteUserParametersTests;
	FNiagaraWriteFixture Fixture;

	// No ComponentReference attribute at all.
	UPCGParamData* NoReference = NewObject<UPCGParamData>();
	NoReference->Metadata->AddEntry();
	SetNiagaraTestValue<double>(NoReference, TEXT("SpeedValue"), 1.0);

	// An empty reference on entry 1, a good one on entry 0, and a missing source attribute.
	UPCGParamData* Mixed = MakeNiagaraTargets({Fixture.Path(), FSoftObjectPath()});
	SetNiagaraTestValue<double>(Mixed, TEXT("SpeedValue"), 3.0);

	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	Settings->Parameters.Add(NiagaraMapping(TEXT("SpeedValue"), TEXT("Speed")));
	Settings->Parameters.Add(NiagaraMapping(TEXT("NotThere"), TEXT("Offset")));

	AddExpectedError(TEXT("In[0]: Component Reference Attribute 'ComponentReference' was not found on the input."), EAutomationExpectedErrorFlags::Contains, 1, false);
	AddExpectedError(TEXT("In[1] entry 1: Component Reference Attribute 'ComponentReference' is empty."), EAutomationExpectedErrorFlags::Contains, 1, false);
	AddExpectedError(TEXT("In[1] Parameters[1]: Source attribute 'NotThere' was not found on the input."), EAutomationExpectedErrorFlags::Contains, 1, false);
	const TArray<FPCGTaggedData> Outputs = RunNiagaraWrite(Settings, {{NoReference, PCGPinConstants::DefaultInputLabel}, {Mixed, PCGPinConstants::DefaultInputLabel}});
	TestEqual(TEXT("Both inputs pass through even with errors"), Outputs.Num(), 2);

	float Speed = 0;
	TestTrue(TEXT("The good entry is still written"), ReadNiagaraOverrideFloat(Fixture.Component, TEXT("User.Speed"), Speed));
	TestEqual(TEXT("Speed value"), Speed, 3.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWriteArraysTest, "PCGUtils.Niagara.WriteUserParameters.ArrayFromPositions", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWriteArraysTest::RunTest(const FString&)
{
	using namespace PCGNiagaraWriteUserParametersTests;
	FNiagaraWriteFixture Fixture;
	UPCGParamData* Targets = MakeNiagaraTargets({Fixture.Path()});
	const TArray<FVector> Positions = {FVector(10, 0, 0), FVector(0, 20, 0), FVector(0, 0, 30)};
	UPCGPointArrayData* Points = MakeNiagaraTestPoints(Positions);

	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	Settings->bWriteArrays = true;
	FPCGNiagaraArraySet& Set = Settings->ArraySets.AddDefaulted_GetRef();
	Set.bWriteCount = true;
	Set.CountParameterName = TEXT("PointCount");
	FPCGNiagaraArrayParameterMapping& Array = Set.Arrays.AddDefaulted_GetRef();
	Array.UserParameterName = TEXT("Points");
	Array.ArrayType = EPCGNiagaraArrayType::Vector;
	TestEqual(TEXT("Array source defaults to $Position"), Array.Source.ToString(), FString(TEXT("$Position")));

	RunNiagaraWrite(Settings, {{Targets, PCGPinConstants::DefaultInputLabel}, {Points, UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel}});

	TestNiagaraVectors(*this, TEXT("The vector array override holds the point positions"), ReadNiagaraOverrideVectorArray(Fixture.Component, TEXT("User.Points")), Positions);
	const TArray<FVector> Live = UNiagaraDataInterfaceArrayFunctionLibrary::GetNiagaraArrayVector(Fixture.Component, TEXT("User.Points"));
	TestNiagaraVectors(*this, TEXT("The live array holds the point positions"), Live, Positions);

	int32 Count = 0;
	TestTrue(TEXT("Count is stored as an override"), ReadNiagaraOverrideInt(Fixture.Component, TEXT("User.PointCount"), Count));
	TestEqual(TEXT("Count is the number of points"), Count, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWriteArrayMatchTest, "PCGUtils.Niagara.WriteUserParameters.FirstVsCombine", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWriteArrayMatchTest::RunTest(const FString&)
{
	using namespace PCGNiagaraWriteUserParametersTests;
	FNiagaraWriteFixture Fixture;
	UPCGParamData* Targets = MakeNiagaraTargets({Fixture.Path()});
	UPCGPointArrayData* First = MakeNiagaraTestPoints({FVector(1, 0, 0), FVector(2, 0, 0)});
	UPCGPointArrayData* Untagged = MakeNiagaraTestPoints({FVector(99, 0, 0)});
	UPCGPointArrayData* Second = MakeNiagaraTestPoints({FVector(3, 0, 0), FVector(4, 0, 0), FVector(5, 0, 0)});

	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	Settings->bWriteArrays = true;
	FPCGNiagaraArraySet& Set = Settings->ArraySets.AddDefaulted_GetRef();
	Set.SourceTag = TEXT("Sparks");
	Set.bWriteCount = true;
	Set.CountParameterName = TEXT("PointCount");
	Set.Arrays.AddDefaulted_GetRef().UserParameterName = TEXT("Points");

	const TArray<FNiagaraWriteInput> Inputs = {
		{Targets, PCGPinConstants::DefaultInputLabel},
		{First, UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel, {TEXT("Sparks")}},
		{Untagged, UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel},
		{Second, UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel, {TEXT("Sparks")}}};

	Set.Match = EPCGNiagaraArraySetMatch::Combine;
	RunNiagaraWrite(Settings, Inputs);
	TestNiagaraVectors(*this, TEXT("Combine appends every tagged data in pin order, skipping untagged"), ReadNiagaraOverrideVectorArray(Fixture.Component, TEXT("User.Points")),
		TArray<FVector>({FVector(1, 0, 0), FVector(2, 0, 0), FVector(3, 0, 0), FVector(4, 0, 0), FVector(5, 0, 0)}));
	int32 Count = 0;
	ReadNiagaraOverrideInt(Fixture.Component, TEXT("User.PointCount"), Count);
	TestEqual(TEXT("Combine count"), Count, 5);

	Settings->ArraySets[0].Match = EPCGNiagaraArraySetMatch::First;
	AddExpectedMessage(TEXT("ArraySets[0]: Source Tag 'Sparks' matched 2 data and Match is First"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	RunNiagaraWrite(Settings, Inputs);
	TestNiagaraVectors(*this, TEXT("First reads only the first tagged data"), ReadNiagaraOverrideVectorArray(Fixture.Component, TEXT("User.Points")),
		TArray<FVector>({FVector(1, 0, 0), FVector(2, 0, 0)}));
	ReadNiagaraOverrideInt(Fixture.Component, TEXT("User.PointCount"), Count);
	TestEqual(TEXT("First count"), Count, 2);

	// A tag nothing carries is a warning naming the tag.
	Settings->ArraySets[0].SourceTag = TEXT("Nothing");
	AddExpectedMessage(TEXT("ArraySets[0]: Source Tag 'Nothing' matched no data on the Arrays pin"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	RunNiagaraWrite(Settings, Inputs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGNiagaraWritePinsTest, "PCGUtils.Niagara.WriteUserParameters.Pins", PCGNiagaraWriteUserParametersTests::NiagaraWriteTestFlags)
bool FPCGNiagaraWritePinsTest::RunTest(const FString&)
{
	UPCGNiagaraWriteUserParametersSettings* Settings = NewObject<UPCGNiagaraWriteUserParametersSettings>();
	TArray<FPCGPinProperties> Pins = Settings->AllInputPinProperties();
	const bool bHasArraysOff = Pins.ContainsByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel; });
	TestFalse(TEXT("No Arrays pin while Write Arrays is off"), bHasArraysOff);
	TestTrue(TEXT("In is the first pin"), Pins.Num() > 0 && Pins[0].Label == PCGPinConstants::DefaultInputLabel);

	Settings->bWriteArrays = true;
	Pins = Settings->AllInputPinProperties();
	const int32 InIndex = Pins.IndexOfByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == PCGPinConstants::DefaultInputLabel; });
	const int32 ArraysIndex = Pins.IndexOfByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == UPCGNiagaraWriteUserParametersSettings::ArraysPinLabel; });
	TestTrue(TEXT("Arrays pin appears with Write Arrays"), ArraysIndex != INDEX_NONE);
	TestTrue(TEXT("In comes before Arrays"), InIndex == 0 && ArraysIndex > InIndex);
	if (ArraysIndex != INDEX_NONE)
	{
		TestTrue(TEXT("Arrays takes several data"), Pins[ArraysIndex].bAllowMultipleData);
	}
	TestTrue(TEXT("Main thread only"), FPCGNiagaraWriteUserParametersElement().CanExecuteOnlyOnMainThread(nullptr));
	TestFalse(TEXT("Not cacheable"), FPCGNiagaraWriteUserParametersElement().IsCacheable(Settings));
	TestEqual(TEXT("Component reference default"), Settings->ComponentReferenceAttribute.ToString(), FString(TEXT("ComponentReference")));
	return true;
}

#endif
