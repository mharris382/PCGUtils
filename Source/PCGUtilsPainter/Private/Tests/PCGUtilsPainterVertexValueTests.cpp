// Copyright Max Harris

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Attributes/PCGDynMeshPaintVertexColor.h"
#include "Elements/Deform/PCGDynMeshDisplace.h"
#include "Elements/Painters/PCGDynMeshAxisGradientPainter.h"
#include "Elements/Painters/PCGDynMeshConstantPainter.h"
#include "Engine/Texture2D.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGModule.h"
#include "PCGPin.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"
#include "UDynamicMesh.h"

namespace PCGUtilsPainterVertexValueTests
{
	constexpr EAutomationTestFlags PainterVertexValueFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A flat 100 x 100 grid at Z = 0 facing +Z (X and Y from -50 to 50), 10 x 10 steps. */
	UPCGDynamicMeshData* MakePainterVertexValueGrid()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 10, 10);
		return Data;
	}

	const UE::Geometry::FDynamicMesh3& PainterVertexValueMeshOf(const UPCGData* Data)
	{
		return *CastChecked<UPCGDynamicMeshData>(Data)->GetDynamicMesh()->GetMeshPtr();
	}

	/** value = (x + 50) / 100: 0 at the grid's -X edge, 1 at its +X edge. */
	UPCGDynMeshAxisGradientPainterFactoryData* MakePainterVertexValueGradient()
	{
		UPCGDynMeshAxisGradientPainterFactoryData* Painter = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
		Painter->Axis = FVector::XAxisVector;
		Painter->StartDistance = -50.0f;
		Painter->EndDistance = 50.0f;
		return Painter;
	}

	UPCGDynMeshDisplaceSettings* MakePainterVertexValueDisplace(double Magnitude)
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor(255, 255, 255, 255), 16);
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->SRGB = false;
		Texture->CompressionNone = true;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->UpdateResource();

		UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
		Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Asset;
		Settings->TextureAsset = Texture;
		Settings->Magnitude.Constant = Magnitude;
		Settings->bRecomputeNormals = false;
		Settings->bAverageCoincidentVertices = false;
		Settings->VertexScale.bEnabled = true;
		Settings->VertexScale.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
		return Settings;
	}

	TArray<FPCGTaggedData> RunPainterVertexValueNode(UPCGSettings* Settings, const TArray<TPair<FName, const UPCGData*>>& Inputs)
	{
		FPCGDataCollection Input;
		for (const TPair<FName, const UPCGData*>& Entry : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = Entry.Key;
			Tagged.Data = Entry.Value;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.GetInputsByPin(TEXT("Out"));
			}
		}
		return {};
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterVertexValuePinTypeTest, "PCGUtils.DynMesh.VertexValue.PainterFitsVertexValuePin",
	PCGUtilsPainterVertexValueTests::PainterVertexValueFlags)
bool FPCGUtilsPainterVertexValuePinTypeTest::RunTest(const FString&)
{
	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeIdentifier PainterType(FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId());
	const FPCGDataTypeIdentifier VertexValueType(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId());

	TestTrue(TEXT("The Painter data class derives from the vertex value base"),
		UPCGUtilsDynMeshPainterFactoryData::StaticClass()->IsChildOf(UPCGUtilsDynMeshVertexValueFactoryData::StaticClass()));
	TestTrue(TEXT("The Painter type info derives from the vertex value type info"),
		FPCGUtilsDynMeshPainterFactoryDataTypeInfo::StaticStruct()->IsChildOf(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::StaticStruct()));
	TestTrue(TEXT("A Painter output connects to a vertex value pin as-is"),
		Registry.IsCompatible(PainterType, VertexValueType) == EPCGDataTypeCompatibilityResult::Compatible);
	TestTrue(TEXT("A Painter output still connects to a Painter pin as-is"),
		Registry.IsCompatible(PainterType, PainterType) == EPCGDataTypeCompatibilityResult::Compatible);
	TestTrue(TEXT("Every concrete Painter is a vertex value source"),
		UPCGDynMeshAxisGradientPainterFactoryData::StaticClass()->IsChildOf(UPCGUtilsDynMeshVertexValueFactoryData::StaticClass()));

	// Painter pins keep their colour and display name; the vertex value pin looks like a Painter pin.
	const FLinearColor PainterViolet = FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("9B7BFFFF")));
	TestTrue(TEXT("The Painter pin colour is unchanged (9B7BFF)"), Registry.GetPinColor(PainterType).Equals(PainterViolet));
	TestTrue(TEXT("The vertex value pin uses the Painter colour"), Registry.GetPinColor(VertexValueType).Equals(PainterViolet));
	TestEqual(TEXT("The Painter display name is unchanged"),
		FPCGUtilsDynMeshPainterFactoryDataTypeInfo::StaticStruct()->GetMetaData(TEXT("PCG_DataTypeDisplayName")), FString(TEXT("DynMesh Painter")));
	const FString VertexValueName = FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::StaticStruct()->GetMetaData(TEXT("PCG_DataTypeDisplayName"));
	TestFalse(TEXT("The vertex value display name never says Factory"), VertexValueName.IsEmpty() || VertexValueName.Contains(TEXT("Factory")));

	// Existing Painter pins are untouched: Paint Vertex Color still declares a required Painter-typed pin.
	UPCGDynMeshPaintVertexColorSettings* Paint = NewObject<UPCGDynMeshPaintVertexColorSettings>();
	bool bFound = false;
	for (const FPCGPinProperties& Pin : Paint->AllInputPinProperties())
	{
		if (Pin.Label == PCGUtilsDynMeshPainterConstants::OutputPin)
		{
			bFound = true;
			TestTrue(TEXT("Paint Vertex Color's Painter pin is still Painter-typed"), Pin.AllowedTypes.IsSameType(PainterType));
		}
	}
	TestTrue(TEXT("Paint Vertex Color still has its Painter pin"), bFound);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterVertexValueEvaluatorTest, "PCGUtils.DynMesh.VertexValue.PainterEvaluatorReducesColour",
	PCGUtilsPainterVertexValueTests::PainterVertexValueFlags)
bool FPCGUtilsPainterVertexValueEvaluatorTest::RunTest(const FString&)
{
	using namespace PCGUtilsPainterVertexValueTests;
	UPCGDynamicMeshData* Grid = MakePainterVertexValueGrid();
	const UE::Geometry::FDynamicMesh3& Mesh = PainterVertexValueMeshOf(Grid);
	FPCGUtilsDynMeshVertexValueContext Context;
	Context.MeshData = Grid;
	Context.Mesh = &Mesh;
	const TArray<int32> VertexIDs = {0, 5, 60};
	TArray<float> Values;
	TArray<bool> HasValue;
	Values.SetNum(VertexIDs.Num());
	HasValue.SetNum(VertexIDs.Num());

	// A scalar Painter gives its value whatever the channel.
	{
		const TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> Evaluator = MakePainterVertexValueGradient()->CreateVertexValueEvaluator(nullptr);
		UTEST_TRUE(TEXT("Scalar Painter evaluator prepares"), Evaluator.IsValid() && Evaluator->Prepare(Context));
		Evaluator->Evaluate(VertexIDs, EPCGUtilsDynMeshVertexValueChannel::Alpha, Values, HasValue);
		int32 Wrong = 0;
		for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
		{
			const double Expected = (Mesh.GetVertex(VertexIDs[Index]).X + 50.0) / 100.0;
			Wrong += HasValue[Index] && FMath::IsNearlyEqual(Values[Index], Expected, 1e-4) ? 0 : 1;
		}
		TestEqual(TEXT("Scalar Painter: (x + 50) / 100 at each requested vertex"), Wrong, 0);
	}

	// A colour Painter gives the requested channel when it marks it valid, and no value otherwise.
	{
		UPCGDynMeshConstantPainterFactoryData* Painter = NewObject<UPCGDynMeshConstantPainterFactoryData>();
		Painter->ValueType = EPCGUtilsDynMeshPainterValueType::Color;
		Painter->Color = FPCGUtilsInputShorthandVector4(FVector4(0.1, 0.2, 0.3, 0.4), TEXT("PathColor"));
		Painter->ColorChannels.bRed = false;
		Painter->ColorChannels.bGreen = true;
		Painter->ColorChannels.bBlue = false;
		Painter->ColorChannels.bAlpha = false;
		const TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> Evaluator = Painter->CreateVertexValueEvaluator(nullptr);
		UTEST_TRUE(TEXT("Colour Painter evaluator prepares"), Evaluator.IsValid() && Evaluator->Prepare(Context));
		Evaluator->Evaluate(VertexIDs, EPCGUtilsDynMeshVertexValueChannel::Green, Values, HasValue);
		TestTrue(TEXT("Colour Painter, G (written): 0.2"), HasValue[0] && FMath::IsNearlyEqual(Values[0], 0.2f, 1e-5f));
		Evaluator->Evaluate(VertexIDs, EPCGUtilsDynMeshVertexValueChannel::Red, Values, HasValue);
		TestFalse(TEXT("Colour Painter, R (not written): no value"), HasValue[0]);
	}
	TestFalse(TEXT("Evaluating wrote no colours to the mesh"), Mesh.Attributes()->HasPrimaryColors());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterVertexValueDisplaceTest, "PCGUtils.DynMesh.VertexValue.PainterDrivesDisplace",
	PCGUtilsPainterVertexValueTests::PainterVertexValueFlags)
bool FPCGUtilsPainterVertexValueDisplaceTest::RunTest(const FString&)
{
	using namespace PCGUtilsPainterVertexValueTests;
	UPCGDynamicMeshData* Grid = MakePainterVertexValueGrid();
	UPCGDynMeshDisplaceSettings* Settings = MakePainterVertexValueDisplace(10.0);
	const TArray<FPCGTaggedData> Outputs = RunPainterVertexValueNode(Settings,
		{{TEXT("In"), Grid}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, MakePainterVertexValueGradient()}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& In = PainterVertexValueMeshOf(Grid);
	const UE::Geometry::FDynamicMesh3& Out = PainterVertexValueMeshOf(Outputs[0].Data);
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		// White texture: (1 - 0.5) x Magnitude 10 x the gradient value.
		const double Expected = 5.0 * (In.GetVertex(VertexID).X + 50.0) / 100.0;
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("Each vertex moves 5 x the gradient Painter's value at it"), Wrong, 0);
	TestFalse(TEXT("The Painter left no vertex colours on the mesh"), Out.Attributes()->HasPrimaryColors());
	return true;
}

#endif
