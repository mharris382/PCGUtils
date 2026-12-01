// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGPointArrayData.h"
#include "Elements/PCGUtilsCaptureRestorePointProperty.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"

namespace PCGUtilsCaptureRestoreTests
{
	const UPCGBasePointData* RunCaptureRestore(UPCGUtilsCaptureRestorePointPropertySettings* Settings, const UPCGData* Input)
	{
		FPCGDataCollection Collection;
		FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
		Tagged.Data = Input;
		Tagged.Pin = PCGPinConstants::DefaultInputLabel;
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData.Num() == 1 ? Cast<UPCGBasePointData>(Context->OutputData.TaggedData[0].Data) : nullptr;
			}
		}
		return nullptr;
	}

	bool HasCapturedAttribute(const UPCGData* Data, FName Name)
	{
		const FPCGMetadataDomain* Domain = Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
		return Domain && Domain->HasAttribute(Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCaptureRestoreMultiTest, "PCGUtils.Points.CaptureRestore.MultipleProperties",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsCaptureRestoreMultiTest::RunTest(const FString&)
{
	using namespace PCGUtilsCaptureRestoreTests;
	UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
	Points->SetNumPoints(2);
	{
		auto Transforms = Points->GetTransformValueRange();
		auto Densities = Points->GetDensityValueRange();
		auto Colors = Points->GetColorValueRange();
		Transforms[0] = FTransform(FRotator(10, 20, 30), FVector(1, 2, 3), FVector(2, 2, 2));
		Transforms[1] = FTransform(FRotator(0, 90, 0), FVector(-4, 5, 60), FVector(1, 3, 1));
		Densities[0] = 0.25f;
		Densities[1] = 0.75f;
		Colors[0] = FVector4(1, 0, 0, 1);
		Colors[1] = FVector4(0, 1, 0, 0.5);
	}

	const EPCGUtilsCapturedPointProperties Flags = EPCGUtilsCapturedPointProperties::Density
		| EPCGUtilsCapturedPointProperties::PositionZ | EPCGUtilsCapturedPointProperties::Rotation | EPCGUtilsCapturedPointProperties::Color;

	UPCGUtilsCaptureRestorePointPropertySettings* Capture = NewObject<UPCGUtilsCaptureRestorePointPropertySettings>();
	Capture->Configure(EPCGUtilsPointPropertyOperation::Capture, Flags);
	Capture->bSetDensity = true;
	Capture->DensityValue = 1.0f;
	Capture->bSetZ = true;
	Capture->ZValue = 0.0f;
	const UPCGBasePointData* Captured = RunCaptureRestore(Capture, Points);
	if (!TestNotNull(TEXT("Capture output"), Captured)) { return false; }
	TestTrue(TEXT("Density attribute"), HasCapturedAttribute(Captured, TEXT("PrevDensity")));
	TestTrue(TEXT("Z attribute"), HasCapturedAttribute(Captured, TEXT("PrevZ")));
	TestTrue(TEXT("Rotation attribute"), HasCapturedAttribute(Captured, TEXT("PrevRotation")));
	TestTrue(TEXT("Color attribute"), HasCapturedAttribute(Captured, TEXT("PrevColor")));
	TestFalse(TEXT("Scale was not chosen: no attribute"), HasCapturedAttribute(Captured, TEXT("PrevScale")));
	TestEqual(TEXT("Set Density applied after capture"), Captured->GetConstDensityValueRange()[0], 1.0f);
	TestEqual(TEXT("Set Z applied after capture"), Captured->GetConstTransformValueRange()[1].GetLocation().Z, 0.0);
	TestEqual(TEXT("X is untouched by Set Z"), Captured->GetConstTransformValueRange()[1].GetLocation().X, -4.0);

	UPCGUtilsCaptureRestorePointPropertySettings* Restore = NewObject<UPCGUtilsCaptureRestorePointPropertySettings>();
	Restore->Configure(EPCGUtilsPointPropertyOperation::Restore, Flags);
	const UPCGBasePointData* Restored = RunCaptureRestore(Restore, Captured);
	if (!TestNotNull(TEXT("Restore output"), Restored)) { return false; }
	TestEqual(TEXT("Density restored"), Restored->GetConstDensityValueRange()[0], 0.25f);
	TestEqual(TEXT("Density restored (second point)"), Restored->GetConstDensityValueRange()[1], 0.75f);
	TestEqual(TEXT("Z restored"), Restored->GetConstTransformValueRange()[1].GetLocation().Z, 60.0);
	TestTrue(TEXT("Rotation restored"), Restored->GetConstTransformValueRange()[0].GetRotation().Equals(FRotator(10, 20, 30).Quaternion(), 1e-4));
	TestTrue(TEXT("Color restored"), Restored->GetConstColorValueRange()[1].Equals(FVector4(0, 1, 0, 0.5), 1e-6));
	TestFalse(TEXT("Attributes are deleted after restore by default"), HasCapturedAttribute(Restored, TEXT("PrevDensity")));
	TestFalse(TEXT("Every restored attribute is deleted"), HasCapturedAttribute(Restored, TEXT("PrevColor")));
	return true;
}

#endif
