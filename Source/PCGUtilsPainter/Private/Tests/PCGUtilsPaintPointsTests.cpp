// Copyright Max Harris
//
// Point | Paint: the Painter library evaluated once per point, written to $Color or to a point attribute.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGPointArrayData.h"
#include "Elements/Painters/PCGDynMeshAxisGradientPainter.h"
#include "Elements/Painters/PCGDynMeshConstantPainter.h"
#include "Elements/Painters/PCGDynMeshRandomValueByIslandPainter.h"
#include "Elements/Points/PCGPaintPoints.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"

namespace PCGUtilsPaintPointsTests
{
	struct FPaintPointsTestPoint
	{
		FTransform Transform = FTransform::Identity;
		FVector BoundsMin = FVector(-1.0);
		FVector BoundsMax = FVector(1.0);
		FVector4 Color = FVector4(0.1, 0.1, 0.1, 0.1);
	};

	/** Point data with a per-point int32 "Keep" (= index) and an @Data double "Shade" (0.3). */
	UPCGPointArrayData* MakePaintPointsData(TConstArrayView<FPaintPointsTestPoint> Points)
	{
		UPCGPointArrayData* Data = NewObject<UPCGPointArrayData>();
		Data->SetNumPoints(Points.Num());
		Data->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::BoundsMin
			| EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::Color | EPCGPointNativeProperties::Density
			| EPCGPointNativeProperties::MetadataEntry);

		FPCGMetadataDomain* Elements = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int32>* Keep = Elements->CreateAttribute<int32>(TEXT("Keep"), -1, false);
		FPCGMetadataDomain* DataDomain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		DataDomain->CreateAttribute<double>(TEXT("Shade"), 0.0, false)->SetValue(DataDomain->AddEntry(), 0.3);

		auto Transforms = Data->GetTransformValueRange();
		auto Mins = Data->GetBoundsMinValueRange();
		auto Maxs = Data->GetBoundsMaxValueRange();
		auto Colors = Data->GetColorValueRange();
		auto Densities = Data->GetDensityValueRange();
		auto Keys = Data->GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			Transforms[Index] = Points[Index].Transform;
			Mins[Index] = Points[Index].BoundsMin;
			Maxs[Index] = Points[Index].BoundsMax;
			Colors[Index] = Points[Index].Color;
			Densities[Index] = 0.5f + 0.1f * Index;
			Keys[Index] = Elements->AddEntry();
			Keep->SetValue(Keys[Index], Index);
		}
		return Data;
	}

	TArray<FPaintPointsTestPoint> PointsAlongX()
	{
		TArray<FPaintPointsTestPoint> Points;
		for (const double X : {0.0, 50.0, 100.0})
		{
			FPaintPointsTestPoint& Point = Points.AddDefaulted_GetRef();
			Point.Transform.SetLocation(FVector(X, 0.0, 0.0));
		}
		return Points;
	}

	TArray<FPCGTaggedData> RunPaintPoints(UPCGPaintPointsSettings* Settings, const UPCGData* Points, const UPCGData* Painter, FName Tag = NAME_None)
	{
		FPCGDataCollection Input;
		FPCGTaggedData& PointInput = Input.TaggedData.Emplace_GetRef();
		PointInput.Data = Points;
		PointInput.Pin = PCGPinConstants::DefaultInputLabel;
		if (!Tag.IsNone())
		{
			PointInput.Tags.Add(Tag.ToString());
		}
		FPCGTaggedData& PainterInput = Input.TaggedData.Emplace_GetRef();
		PainterInput.Data = Painter;
		PainterInput.Pin = TEXT("Painter");
		Input.TaggedData.Emplace_GetRef().Data = Settings;

		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	const UPCGBasePointData* OnlyPointOutput(FAutomationTestBase& Test, const TArray<FPCGTaggedData>& Outputs)
	{
		if (!Test.TestEqual(TEXT("One output"), Outputs.Num(), 1))
		{
			return nullptr;
		}
		Test.TestTrue(TEXT("Output is on Out"), Outputs[0].Pin == PCGPinConstants::DefaultOutputLabel);
		return Cast<const UPCGBasePointData>(Outputs[0].Data);
	}

	UPCGDynMeshConstantPainterFactoryData* MakePaintPointsScalar(float Value)
	{
		UPCGDynMeshConstantPainterFactoryData* Factory = NewObject<UPCGDynMeshConstantPainterFactoryData>();
		Factory->ValueType = EPCGUtilsDynMeshPainterValueType::Scalar;
		Factory->Value = FPCGUtilsInputShorthandFloat(Value, TEXT("Value"));
		return Factory;
	}

	UPCGDynMeshAxisGradientPainterFactoryData* MakePaintPointsGradient(const FVector& Axis)
	{
		UPCGDynMeshAxisGradientPainterFactoryData* Factory = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
		Factory->Axis = Axis;
		Factory->StartDistance = 0.0f;
		Factory->EndDistance = 100.0f;
		return Factory;
	}

	template <typename T>
	TArray<T> ReadPaintPointsAttribute(const UPCGBasePointData* Data, FName Name)
	{
		TArray<T> Values;
		const FPCGMetadataAttribute<T>* Attribute = Data->ConstMetadata()->GetConstTypedAttribute<T>(FPCGAttributeIdentifier(Name, PCGMetadataDomainID::Elements));
		if (!Attribute)
		{
			return Values;
		}
		const auto Keys = Data->GetConstMetadataEntryValueRange();
		for (int32 Index = 0; Index < Data->GetNumPoints(); ++Index)
		{
			Values.Add(Attribute->GetValueFromItemKey(Keys[Index]));
		}
		return Values;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsColorMaskTest,
	"PCGUtils.Painter.PaintPoints.ConstantToColorWithMask",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsColorMaskTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	Settings->WriteChannels.bGreen = false;
	Settings->WriteChannels.bAlpha = false;

	const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), MakePaintPointsScalar(0.5f));
	const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
	if (!TestNotNull(TEXT("Point output"), Out))
	{
		return false;
	}
	const auto Colors = Out->GetConstColorValueRange();
	for (int32 Index = 0; Index < Out->GetNumPoints(); ++Index)
	{
		TestTrue(TEXT("R is painted"), FMath::IsNearlyEqual(Colors[Index].X, 0.5));
		TestTrue(TEXT("G keeps the existing color"), FMath::IsNearlyEqual(Colors[Index].Y, 0.1));
		TestTrue(TEXT("B is painted"), FMath::IsNearlyEqual(Colors[Index].Z, 0.5));
		TestTrue(TEXT("A keeps the existing color"), FMath::IsNearlyEqual(Colors[Index].W, 0.1));
	}

	// Constant Base Color replaces the start color; the masked channels take it.
	Settings->BaseColorMode = EPCGPaintPointsBaseColor::Constant;
	Settings->ConstantBaseColor = FLinearColor(0.9f, 0.8f, 0.7f, 0.6f);
	const TArray<FPCGTaggedData> ConstantOutputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), MakePaintPointsScalar(0.5f));
	const UPCGBasePointData* ConstantOut = OnlyPointOutput(*this, ConstantOutputs);
	if (TestNotNull(TEXT("Constant base output"), ConstantOut))
	{
		const FVector4 Color = ConstantOut->GetConstColorValueRange()[1];
		TestTrue(TEXT("Constant base: R painted"), FMath::IsNearlyEqual(Color.X, 0.5));
		TestTrue(TEXT("Constant base: G from the base color"), FMath::IsNearlyEqual(Color.Y, 0.8, 1e-5));
		TestTrue(TEXT("Constant base: A from the base color"), FMath::IsNearlyEqual(Color.W, 0.6, 1e-5));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsGradientVectorTest,
	"PCGUtils.Painter.PaintPoints.GradientToVectorAttribute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsGradientVectorTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	Settings->Output = EPCGPaintPointsOutput::Attribute;
	Settings->OutputAttribute = TEXT("Gradient");
	Settings->AttributeType = EPCGPaintPointsAttributeType::Vector;

	const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), MakePaintPointsGradient(FVector::XAxisVector));
	const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
	if (!TestNotNull(TEXT("Point output"), Out))
	{
		return false;
	}
	const TArray<FVector> Values = ReadPaintPointsAttribute<FVector>(Out, TEXT("Gradient"));
	if (!TestEqual(TEXT("A Vector attribute with one value per point"), Values.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("x = 0 paints 0, broadcast"), Values[0].Equals(FVector(0.0), 1e-4));
	TestTrue(TEXT("x = 50 paints 0.5, broadcast"), Values[1].Equals(FVector(0.5), 1e-4));
	TestTrue(TEXT("x = 100 paints 1, broadcast"), Values[2].Equals(FVector(1.0), 1e-4));
	TestTrue(TEXT("$Color is untouched in attribute mode"), FMath::IsNearlyEqual(Out->GetConstColorValueRange()[1].X, 0.1));
	TestEqual(TEXT("Subtitle names the attribute"), Settings->GetAdditionalTitleInformation(), FString(TEXT("Gradient")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsScalarFloatTest,
	"PCGUtils.Painter.PaintPoints.ScalarAndColorToFloat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsScalarFloatTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	Settings->Output = EPCGPaintPointsOutput::Attribute;
	Settings->OutputAttribute = TEXT("Mask");
	Settings->AttributeType = EPCGPaintPointsAttributeType::Float;

	{
		const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), MakePaintPointsScalar(0.25f));
		const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
		if (!TestNotNull(TEXT("Scalar output"), Out))
		{
			return false;
		}
		const TArray<float> Values = ReadPaintPointsAttribute<float>(Out, TEXT("Mask"));
		TestEqual(TEXT("A float attribute with one value per point"), Values.Num(), 3);
		for (const float Value : Values)
		{
			TestTrue(TEXT("Scalar value written"), FMath::IsNearlyEqual(Value, 0.25f));
		}
	}

	// A color Painter written to a Float takes Float Channel.
	{
		UPCGDynMeshConstantPainterFactoryData* Color = NewObject<UPCGDynMeshConstantPainterFactoryData>();
		Color->ValueType = EPCGUtilsDynMeshPainterValueType::Color;
		Color->Color = FPCGUtilsInputShorthandVector4(FVector4(0.1, 0.7, 0.3, 0.9), TEXT("Color"));
		Settings->FloatChannel = EPCGPaintPointsFloatChannel::G;
		const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), Color);
		const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
		if (TestNotNull(TEXT("Color output"), Out))
		{
			const TArray<float> Values = ReadPaintPointsAttribute<float>(Out, TEXT("Mask"));
			TestTrue(TEXT("Float Channel G is written"), Values.Num() == 3 && FMath::IsNearlyEqual(Values[2], 0.7f, 1e-5f));
		}
	}

	// @Data shorthands read the point data's own @Data domain.
	{
		UPCGDynMeshConstantPainterFactoryData* FromData = MakePaintPointsScalar(0.0f);
		FromData->Value.Input = EPCGUtilsInputValueType::Attribute;
		FromData->Value.Attribute.Update(TEXT("@Data.Shade"));
		const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), FromData);
		const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
		if (TestNotNull(TEXT("@Data output"), Out))
		{
			const TArray<float> Values = ReadPaintPointsAttribute<float>(Out, TEXT("Mask"));
			TestTrue(TEXT("@Data.Shade (0.3) is painted"), Values.Num() == 3 && FMath::IsNearlyEqual(Values[0], 0.3f, 1e-5f));
		}
	}

	// Output Attribute None is an error naming the setting, and nothing is emitted.
	Settings->OutputAttribute = NAME_None;
	AddExpectedError(TEXT("Output Attribute is None"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("No output without an attribute name"),
		RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), MakePaintPointsScalar(0.25f)).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsAlignmentTest,
	"PCGUtils.Painter.PaintPoints.BoundsAlignmentMovesSample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsAlignmentTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	// Two points at z = 50 with bounds -50..50 on Z. The second is turned upside down (180 degrees about X), so the
	// bottom of its local bounds is at world z = 100.
	TArray<FPaintPointsTestPoint> Points;
	for (const double Roll : {0.0, 180.0})
	{
		FPaintPointsTestPoint& Point = Points.AddDefaulted_GetRef();
		Point.Transform = FTransform(FRotator(0.0, 0.0, Roll), FVector(0.0, 0.0, 50.0));
		Point.BoundsMin = FVector(-10.0, -10.0, -50.0);
		Point.BoundsMax = FVector(10.0, 10.0, 50.0);
	}

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	Settings->Output = EPCGPaintPointsOutput::Attribute;
	Settings->OutputAttribute = TEXT("Height");
	const UPCGUtilsDynMeshPainterFactoryData* ZGradient = MakePaintPointsGradient(FVector::ZAxisVector);

	{
		const UPCGBasePointData* Out = OnlyPointOutput(*this, RunPaintPoints(Settings, MakePaintPointsData(Points), ZGradient));
		const TArray<float> Values = Out ? ReadPaintPointsAttribute<float>(Out, TEXT("Height")) : TArray<float>();
		TestTrue(TEXT("Point Position samples the pivot (z = 50)"), Values.Num() == 2
			&& FMath::IsNearlyEqual(Values[0], 0.5f, 1e-4f) && FMath::IsNearlyEqual(Values[1], 0.5f, 1e-4f));
	}

	Settings->SamplePosition = EPCGPaintPointsSamplePosition::BoundsRelative; // defaults: center X/Y, bottom Z
	{
		const UPCGBasePointData* Out = OnlyPointOutput(*this, RunPaintPoints(Settings, MakePaintPointsData(Points), ZGradient));
		const TArray<float> Values = Out ? ReadPaintPointsAttribute<float>(Out, TEXT("Height")) : TArray<float>();
		if (TestEqual(TEXT("Two bounds-relative values"), Values.Num(), 2))
		{
			TestTrue(TEXT("Bottom of the bounds on Z is at world z = 0"), FMath::IsNearlyEqual(Values[0], 0.0f, 1e-4f));
			TestTrue(TEXT("The turned point's local bottom is at world z = 100"), FMath::IsNearlyEqual(Values[1], 1.0f, 1e-4f));
		}
	}

	Settings->SampleAlignment.JustifyZ.To = EPCGUtilsJustifyTo::Max;
	{
		const UPCGBasePointData* Out = OnlyPointOutput(*this, RunPaintPoints(Settings, MakePaintPointsData(Points), ZGradient));
		const TArray<float> Values = Out ? ReadPaintPointsAttribute<float>(Out, TEXT("Height")) : TArray<float>();
		TestTrue(TEXT("Top of the bounds on Z is at world z = 100"), Values.Num() == 2 && FMath::IsNearlyEqual(Values[0], 1.0f, 1e-4f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsPreservesInputTest,
	"PCGUtils.Painter.PaintPoints.KeepsMetadataAndTags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsPreservesInputTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	const UPCGPointArrayData* In = MakePaintPointsData(PointsAlongX());
	const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, In, MakePaintPointsScalar(0.5f), TEXT("KeepThisTag"));
	const UPCGBasePointData* Out = OnlyPointOutput(*this, Outputs);
	if (!TestNotNull(TEXT("Point output"), Out))
	{
		return false;
	}
	TestTrue(TEXT("Tag kept"), Outputs[0].Tags.Contains(TEXT("KeepThisTag")));
	TestTrue(TEXT("Output is a new object (the input is not mutated)"), Out != In);
	TestTrue(TEXT("Input color unchanged"), FMath::IsNearlyEqual(In->GetConstColorValueRange()[0].X, 0.1));
	TestEqual(TEXT("Point count kept"), Out->GetNumPoints(), 3);

	const TArray<int32> Keep = ReadPaintPointsAttribute<int32>(Out, TEXT("Keep"));
	TestTrue(TEXT("Per-point attribute kept"), Keep.Num() == 3 && Keep[0] == 0 && Keep[1] == 1 && Keep[2] == 2);

	const FPCGMetadataAttribute<double>* Shade = Out->ConstMetadata()->GetConstTypedAttribute<double>(
		FPCGAttributeIdentifier(TEXT("Shade"), PCGMetadataDomainID::Data));
	TestTrue(TEXT("@Data attribute kept"), Shade && FMath::IsNearlyEqual(Shade->GetValueFromItemKey(PCGFirstEntryKey), 0.3));

	const auto Densities = Out->GetConstDensityValueRange();
	const auto Transforms = Out->GetConstTransformValueRange();
	TestTrue(TEXT("Density kept"), FMath::IsNearlyEqual(Densities[2], 0.7f, 1e-5f));
	TestTrue(TEXT("Transform kept"), Transforms[1].GetLocation().Equals(FVector(50.0, 0.0, 0.0)));
	TestTrue(TEXT("Color painted"), FMath::IsNearlyEqual(Out->GetConstColorValueRange()[0].X, 0.5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPaintPointsTopologyRefusedTest,
	"PCGUtils.Painter.PaintPoints.TopologyPainterFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPaintPointsTopologyRefusedTest::RunTest(const FString&)
{
	using namespace PCGUtilsPaintPointsTests;

	UPCGPaintPointsSettings* Settings = NewObject<UPCGPaintPointsSettings>();
	UPCGDynMeshRandomValueByIslandPainterFactoryData* Island = NewObject<UPCGDynMeshRandomValueByIslandPainterFactoryData>();

	AddExpectedError(TEXT("Random Value by Mesh Island needs a target with triangles"), EAutomationExpectedErrorFlags::Contains, 1, false);
	AddExpectedError(TEXT("could not complete its preparation pass"), EAutomationExpectedErrorFlags::Contains, 1, false);
	AddExpectedError(TEXT("Point | Paint: input 0 (3 points) was not painted"), EAutomationExpectedErrorFlags::Contains, 1, false);

	const TArray<FPCGTaggedData> Outputs = RunPaintPoints(Settings, MakePaintPointsData(PointsAlongX()), Island);
	TestEqual(TEXT("A refused Painter paints nothing and emits nothing"), Outputs.Num(), 0);
	return true;
}

#endif
