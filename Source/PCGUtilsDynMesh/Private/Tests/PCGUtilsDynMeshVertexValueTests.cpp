// Copyright Max Harris

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Deform/PCGDynMeshDisplace.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Engine/Texture2D.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Tests/PCGUtilsDynMeshVertexValueTestSource.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshVertexValueTests
{
	constexpr EAutomationTestFlags VertexValueTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const FName VertexValueIn = TEXT("In");

	/** A flat 100 x 100 grid at Z = 0 facing +Z (X and Y from -50 to 50), 10 x 10 steps. */
	UPCGDynamicMeshData* MakeVertexValueGrid()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, 100.0f, 100.0f, 10, 10);
		return Data;
	}

	const UE::Geometry::FDynamicMesh3& VertexValueMeshOf(const UPCGData* Data)
	{
		const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		const UPCGDynamicMeshData* Mesh = Selection ? Selection->GetSourceMeshData() : CastChecked<UPCGDynamicMeshData>(Data);
		return *Mesh->GetDynamicMesh()->GetMeshPtr();
	}

	/** A transient 4 x 4 texture with every channel at V. */
	UTexture2D* MakeVertexValueTexture(uint8 V)
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor(V, V, V, 255), 16);
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
		Texture->Source.Init(4, 4, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
		Texture->SRGB = false;
		Texture->CompressionNone = true;
		Texture->MipGenSettings = TMGS_NoMipmaps;
		Texture->UpdateResource();
		return Texture;
	}

	/** Displace with a white texture: every vertex moves (1 - 0.5) x Magnitude along +Z before the per-vertex value. */
	UPCGDynMeshDisplaceSettings* MakeVertexValueDisplace(double Magnitude)
	{
		UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
		Settings->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Asset;
		Settings->TextureAsset = MakeVertexValueTexture(255);
		Settings->Magnitude.Constant = Magnitude;
		Settings->bRecomputeNormals = false;
		Settings->bAverageCoincidentVertices = false;
		return Settings;
	}

	UPCGUtilsDynMeshVertexValueTestSourceData* MakeVertexValueSource(TFunction<float(const FVector3d&)> ValueAt)
	{
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		Source->ValueAt = MoveTemp(ValueAt);
		return Source;
	}

	void UseVertexValueSource(FPCGUtilsDynMeshVertexScaleModifier& Modifier)
	{
		Modifier.bEnabled = true;
		Modifier.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
	}

	struct FVertexValueTestInput
	{
		FName Pin;
		const UPCGData* Data = nullptr;
	};

	TArray<FPCGTaggedData> RunVertexValueNode(UPCGSettings* Settings, const TArray<FVertexValueTestInput>& Inputs, FName OutputPin = TEXT("Out"))
	{
		FPCGDataCollection Input;
		for (const FVertexValueTestInput& Entry : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = Entry.Pin;
			Tagged.Data = Entry.Data;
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
				return Context->OutputData.GetInputsByPin(OutputPin);
			}
		}
		return {};
	}

	/** Labels of a settings object's data input pins (In, Texture, Selector, Painter), in order; override pins are left out. */
	TArray<FName> VertexValuePinLabels(const UPCGSettings* Settings, TArray<FPCGPinProperties>* OutPins = nullptr)
	{
		const TSet<FName> DataPins = {TEXT("In"), TEXT("Texture"), TEXT("Selector"), TEXT("Painter")};
		TArray<FName> Labels;
		if (OutPins) { OutPins->Reset(); }
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
		{
			if (DataPins.Contains(Pin.Label))
			{
				Labels.Add(Pin.Label);
				if (OutPins) { OutPins->Add(Pin); }
			}
		}
		return Labels;
	}

	/** Every triangle of Data, as face selection data (Extrude requires a selection). */
	UPCGDynamicMeshSelectionData* SelectAllVertexValueFaces(UPCGDynamicMeshData* Data)
	{
		const UE::Geometry::FDynamicMesh3& Mesh = *Data->GetDynamicMesh()->GetMeshPtr();
		UE::Geometry::FGeometrySelection Selection;
		Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Data, MoveTemp(Selection));
		return SelectionData;
	}

	/** Gives every vertex one colour element (R = G = B = Value(Position)). */
	void PaintVertexValueGrid(UPCGDynamicMeshData* Data, TFunctionRef<float(const FVector3d&)> Value)
	{
		Data->GetMutableDynamicMesh()->EditMesh([&Value](UE::Geometry::FDynamicMesh3& Mesh)
		{
			Mesh.Attributes()->EnablePrimaryColors();
			UE::Geometry::FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
			Colors->ClearElements();
			TArray<int32> Element;
			Element.Init(INDEX_NONE, Mesh.MaxVertexID());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				const float V = Value(Mesh.GetVertex(VertexID));
				Element[VertexID] = Colors->AppendElement(FVector4f(V, V, V, 1.0f));
			}
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				const UE::Geometry::FIndex3i T = Mesh.GetTriangle(TriangleID);
				Colors->SetTriangle(TriangleID, UE::Geometry::FIndex3i(Element[T.A], Element[T.B], Element[T.C]));
			}
		});
	}

	/** The pre-Painter MapValue, kept verbatim so a saved node's numbers can be compared. */
	float LegacyVertexScaleMapValue(const FPCGUtilsDynMeshVertexScaleModifier& Modifier, float Value)
	{
		const double InLow = Modifier.InputRange.X;
		const double InHigh = Modifier.InputRange.Y;
		double V = Value;
		if (Modifier.bInvert) { V = InLow + InHigh - V; }
		if (!Modifier.bRemap || FMath::IsNearlyEqual(InLow, InHigh)) { return static_cast<float>(V); }
		const double Alpha = FMath::Clamp((V - InLow) / (InHigh - InLow), 0.0, 1.0);
		return static_cast<float>(FMath::Lerp(Modifier.OutputRange.X, Modifier.OutputRange.Y, Alpha));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValuePinsTest, "PCGUtils.DynMesh.VertexValue.PainterPinFollowsSource",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValuePinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	UPCGDynMeshDisplaceSettings* Displace = MakeVertexValueDisplace(10.0);
	TestTrue(TEXT("Displace (Vertex Color source) has no Painter pin: In, Selector"), VertexValuePinLabels(Displace) ==
		TArray<FName>({TEXT("In"), TEXT("Selector")}));

	// Enabled does not matter: the pin follows Source alone, so overriding Enabled never needs a pin change.
	Displace->VertexScale.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
	TArray<FPCGPinProperties> Pins;
	TestTrue(TEXT("Displace (Painter source): the optional Painter pin comes after the Selector"), VertexValuePinLabels(Displace, &Pins) ==
		TArray<FName>({TEXT("In"), TEXT("Selector"), TEXT("Painter")}));
	if (Pins.Num() == 3)
	{
		TestTrue(TEXT("The Painter pin is typed to the vertex value base"),
			Pins[2].AllowedTypes.IsSameType(FPCGDataTypeIdentifier(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId())));
		TestFalse(TEXT("The Painter pin is optional"), Pins[2].IsRequiredPin());
		TestFalse(TEXT("The Painter pin takes one connection"), Pins[2].AllowsMultipleConnections());
		TestFalse(TEXT("The pin tooltip never says Factory"), Pins[2].Tooltip.ToString().Contains(TEXT("Factory")));
	}
	Displace->TextureSource = EPCGUtilsDynMeshDisplaceTextureSource::Pin;
	TestTrue(TEXT("Displace (Texture pin, Painter source): mutated, required, then optional pins"), VertexValuePinLabels(Displace) ==
		TArray<FName>({TEXT("In"), TEXT("Texture"), TEXT("Selector"), TEXT("Painter")}));

	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	TArray<FName> ExtrudeLabels = VertexValuePinLabels(Extrude);
	TestFalse(TEXT("Extrude (Vertex Color source) has no Painter pin"), ExtrudeLabels.Contains(TEXT("Painter")));
	Extrude->VertexScale.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
	ExtrudeLabels = VertexValuePinLabels(Extrude);
	TestTrue(TEXT("Extrude (Painter source): the Painter pin is last"), !ExtrudeLabels.IsEmpty() && ExtrudeLabels.Last() == TEXT("Painter"));

	FProperty* SourceProperty = FPCGUtilsDynMeshVertexScaleModifier::StaticStruct()->FindPropertyByName(
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, Source));
	TestTrue(TEXT("Source is not overridable (it changes pins)"), SourceProperty && !SourceProperty->HasMetaData(TEXT("PCG_Overridable")));
	for (const FName Name : {GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, ApplyMode),
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, bClampToOutputRange),
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, bUseExternalRemapCurve),
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, ExternalRemapCurve)})
	{
		const FProperty* Property = FPCGUtilsDynMeshVertexScaleModifier::StaticStruct()->FindPropertyByName(Name);
		TestTrue(FString::Printf(TEXT("%s is overridable"), *Name.ToString()), Property && Property->HasMetaData(TEXT("PCG_Overridable")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueApplyModesTest, "PCGUtils.DynMesh.VertexValue.ApplyModes",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueApplyModesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	using EMode = EPCGUtilsDynMeshVertexScaleApplyMode;
	// Magnitude 10 with a white texture is an amount of 10 moving (1 - 0.5) x amount; every vertex's value is 2.
	const struct { EMode Mode; double Amount; const TCHAR* Name; } Cases[] = {
		{EMode::Multiply, 20.0, TEXT("Multiply: 10 x 2")},
		{EMode::Add, 12.0, TEXT("Add: 10 + 2")},
		{EMode::Subtract, 8.0, TEXT("Subtract: 10 - 2")},
		{EMode::Max, 10.0, TEXT("Max: max(10, 2)")},
		{EMode::Min, 2.0, TEXT("Min: min(10, 2)")}};
	for (const auto& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("ApplyValue %s"), Case.Name), PCGUtilsDynMeshVertexScale::ApplyValue(Case.Mode, 10.0, 2.0), Case.Amount);

		UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
		UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
		UseVertexValueSource(Settings->VertexScale);
		Settings->VertexScale.ApplyMode = Case.Mode;
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource([](const FVector3d&) { return 2.0f; });
		const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, Grid}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}});
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), Case.Name), Outputs.Num(), 1)) { continue; }
		const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
		int32 Wrong = 0;
		for (const int32 VertexID : Out.VertexIndicesItr())
		{
			Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, 0.5 * Case.Amount, 1e-3) ? 0 : 1;
		}
		TestEqual(FString::Printf(TEXT("%s: every vertex moved 0.5 x %.0f"), Case.Name, Case.Amount), Wrong, 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueRemapTest, "PCGUtils.DynMesh.VertexValue.RemapClampAndCurve",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueRemapTest::RunTest(const FString&)
{
	FPCGUtilsDynMeshVertexScaleModifier Modifier;
	Modifier.bEnabled = true;
	Modifier.bRemap = true;
	Modifier.InputRange = FVector2D(0.0, 1.0);
	Modifier.OutputRange = FVector2D(0.0, 10.0);
	TestEqual(TEXT("Default curve is a straight line: 0.5 -> 5"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 0.5f), 5.0f, 1e-4f);
	TestEqual(TEXT("Clamp on: 2 (above Input Range) -> 10"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 2.0f), 10.0f, 1e-4f);
	TestEqual(TEXT("Clamp on: -1 (below Input Range) -> 0"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, -1.0f), 0.0f, 1e-4f);
	Modifier.bClampToOutputRange = false;
	TestEqual(TEXT("Clamp off: 2 extrapolates along the default curve -> 20"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 2.0f), 20.0f, 1e-3f);
	TestEqual(TEXT("Clamp off: -1 extrapolates -> -10"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, -1.0f), -10.0f, 1e-3f);

	// A curve through (0.5, 0.25): the 0..1 position is shaped before Output Range.
	FRichCurve* Curve = Modifier.RemapCurve.GetRichCurve();
	Curve->SetKeyInterpMode(Curve->AddKey(0.5f, 0.25f), RCIM_Linear);
	Modifier.bClampToOutputRange = true;
	TestEqual(TEXT("Curve: 0.5 -> 0.25 of Output Range -> 2.5"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 0.5f), 2.5f, 1e-4f);
	TestEqual(TEXT("Curve: 0.75 -> 0.625 -> 6.25"), PCGUtilsDynMeshVertexScale::MapValue(Modifier, 0.75f), 6.25f, 1e-4f);

	// A curve overshooting 1 is cut at Output Range while clamping, kept when not.
	FPCGUtilsDynMeshVertexScaleModifier Overshoot = Modifier;
	FRichCurve* Steep = Overshoot.RemapCurve.GetRichCurve();
	Steep->Reset();
	Steep->SetKeyInterpMode(Steep->AddKey(0.0f, 0.0f), RCIM_Linear);
	Steep->SetKeyInterpMode(Steep->AddKey(1.0f, 2.0f), RCIM_Linear);
	TestEqual(TEXT("Overshooting curve, clamp on: 1 -> 10"), PCGUtilsDynMeshVertexScale::MapValue(Overshoot, 1.0f), 10.0f, 1e-4f);
	Overshoot.bClampToOutputRange = false;
	TestEqual(TEXT("Overshooting curve, clamp off: 1 -> 20"), PCGUtilsDynMeshVertexScale::MapValue(Overshoot, 1.0f), 20.0f, 1e-4f);

	// Invert flips within Input Range before the remap; a reversed Output Range reverses the mapping.
	FPCGUtilsDynMeshVertexScaleModifier Reversed;
	Reversed.bEnabled = true;
	Reversed.bRemap = true;
	Reversed.OutputRange = FVector2D(1.0, 0.0);
	TestEqual(TEXT("Reversed Output Range: 0.25 -> 0.75"), PCGUtilsDynMeshVertexScale::MapValue(Reversed, 0.25f), 0.75f, 1e-4f);
	Reversed.bInvert = true;
	TestEqual(TEXT("Inverted and reversed: 0.25 -> 0.25"), PCGUtilsDynMeshVertexScale::MapValue(Reversed, 0.25f), 0.25f, 1e-4f);

	// End to end through Displace with an external curve asset.
	using namespace PCGUtilsDynMeshVertexValueTests;
	UCurveFloat* Asset = NewObject<UCurveFloat>(GetTransientPackage(), NAME_None, RF_Transient);
	Asset->FloatCurve.SetKeyInterpMode(Asset->FloatCurve.AddKey(0.0f, 0.0f), RCIM_Linear);
	Asset->FloatCurve.SetKeyInterpMode(Asset->FloatCurve.AddKey(1.0f, 0.5f), RCIM_Linear);
	UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
	PaintVertexValueGrid(Grid, [](const FVector3d&) { return 1.0f; });
	UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
	Settings->VertexScale.bEnabled = true;
	Settings->VertexScale.bRemap = true;
	Settings->VertexScale.OutputRange = FVector2D(0.0, 4.0);
	Settings->VertexScale.bUseExternalRemapCurve = true;
	Settings->VertexScale.ExternalRemapCurve = Asset;
	const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, Grid}});
	UTEST_EQUAL(TEXT("External curve: one output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
	int32 Wrong = 0;
	for (const int32 VertexID : Out.VertexIndicesItr())
	{
		// White colour 1 -> curve 0.5 -> 2 of Output Range 0..4; Magnitude 10 x 2 = 20, moved 0.5 x 20.
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, 10.0, 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("External curve shapes the remap (every vertex moved 10)"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueExternalCurveErrorTest, "PCGUtils.DynMesh.VertexValue.MissingExternalCurveIsAnError",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueExternalCurveErrorTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
	Settings->VertexScale.bEnabled = true;
	Settings->VertexScale.bRemap = true;
	Settings->VertexScale.bUseExternalRemapCurve = true;

	AddExpectedErrorPlain(TEXT("Vertex Scale: Use External Remap Curve is on but External Remap Curve is empty"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("Empty external curve: no output"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 0);

	Settings->VertexScale.ExternalRemapCurve = TSoftObjectPtr<UCurveFloat>(FSoftObjectPath(TEXT("/Game/PCGUtilsTests/NoSuchVertexValueCurve.NoSuchVertexValueCurve")));
	AddExpectedErrorPlain(TEXT("Vertex Scale: External Remap Curve '/Game/PCGUtilsTests/NoSuchVertexValueCurve.NoSuchVertexValueCurve' could not be loaded"),
		EAutomationExpectedErrorFlags::Contains, 1);
	// The engine may also report the missing package; accept any number of those.
	AddExpectedErrorPlain(TEXT("NoSuchVertexValueCurve"), EAutomationExpectedErrorFlags::Contains, 0);
	TestEqual(TEXT("Unloadable external curve: no output"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 0);

	// Off Remap, the curve is never read, so a missing asset is not an error.
	Settings->VertexScale.bRemap = false;
	TestEqual(TEXT("Without Remap the external curve is ignored"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 1);

	// Input Range with equal ends is its own error.
	Settings->VertexScale.bRemap = true;
	Settings->VertexScale.bUseExternalRemapCurve = false;
	Settings->VertexScale.InputRange = FVector2D(0.5, 0.5);
	AddExpectedErrorPlain(TEXT("Vertex Scale: Input Range is 0.5..0.5; with Remap on, its X and Y must differ."), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("Empty Input Range: no output"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValuePainterPinErrorsTest, "PCGUtils.DynMesh.VertexValue.PainterPinErrors",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValuePainterPinErrorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
	UseVertexValueSource(Settings->VertexScale);
	AddExpectedErrorPlain(TEXT("Vertex Scale: Source is Painter but nothing is connected to the Painter pin"), EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("No Painter connected: no output"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 0);

	// Disabled, the missing Painter does not matter.
	Settings->VertexScale.bEnabled = false;
	TestEqual(TEXT("Disabled modifier ignores the empty Painter pin"), RunVertexValueNode(Settings, {{VertexValueIn, MakeVertexValueGrid()}}).Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueDisplaceSourceTest, "PCGUtils.DynMesh.VertexValue.SourceVariesDisplacePerVertex",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueDisplaceSourceTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource([](const FVector3d& P) { return static_cast<float>(1.0 + P.X / 100.0); });

	// A grid without colours stays without colours; a coloured grid keeps its colours exactly.
	UPCGDynamicMeshData* Plain = MakeVertexValueGrid();
	UPCGDynamicMeshData* Coloured = MakeVertexValueGrid();
	PaintVertexValueGrid(Coloured, [](const FVector3d& P) { return P.Y > 0.0 ? 0.25f : 0.75f; });
	TestFalse(TEXT("The plain grid starts without vertex colours"), VertexValueMeshOf(Plain).Attributes()->HasPrimaryColors());

	UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
	UseVertexValueSource(Settings->VertexScale);
	const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings,
		{{VertexValueIn, Plain}, {VertexValueIn, Coloured}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}});
	UTEST_EQUAL(TEXT("Two outputs (one Painter serves both meshes)"), Outputs.Num(), 2);
	TestEqual(TEXT("One evaluator was prepared per mesh"), Source->PrepareCount.Get(), 2);

	for (int32 Index = 0; Index < 2; ++Index)
	{
		const UE::Geometry::FDynamicMesh3& In = VertexValueMeshOf(Index == 0 ? Plain : Coloured);
		const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[Index].Data);
		int32 Wrong = 0;
		TSet<int32> Heights;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			const double Expected = 5.0 * (1.0 + In.GetVertex(VertexID).X / 100.0);
			Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
			Heights.Add(FMath::RoundToInt(Out.GetVertex(VertexID).Z * 100.0));
		}
		TestEqual(FString::Printf(TEXT("Input %d: each vertex moved 5 x its own value"), Index), Wrong, 0);
		TestTrue(FString::Printf(TEXT("Input %d: the displacement differs per vertex"), Index), Heights.Num() >= 5);
	}

	TestFalse(TEXT("The Painter source wrote no colours to the plain mesh"), VertexValueMeshOf(Outputs[0].Data).Attributes()->HasPrimaryColors());
	const UE::Geometry::FDynamicMeshColorOverlay* Before = VertexValueMeshOf(Coloured).Attributes()->PrimaryColors();
	const UE::Geometry::FDynamicMeshColorOverlay* After = VertexValueMeshOf(Outputs[1].Data).Attributes()->PrimaryColors();
	if (TestTrue(TEXT("The coloured mesh keeps its colour overlay"), Before && After))
	{
		bool bSame = Before->ElementCount() == After->ElementCount();
		for (const int32 ElementID : Before->ElementIndicesItr())
		{
			bSame &= After->IsElement(ElementID) && After->GetElement(ElementID) == Before->GetElement(ElementID);
		}
		TestTrue(TEXT("The coloured mesh's colours are untouched"), bSame);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueOnlySelectedTest, "PCGUtils.DynMesh.VertexValue.OnlyAffectedVerticesAreEvaluated",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueOnlySelectedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;

	// Displace: a vertex selection; only those vertices are evaluated, each once.
	{
		UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
		const UE::Geometry::FDynamicMesh3& In = VertexValueMeshOf(Grid);
		UE::Geometry::FGeometrySelection Selection;
		Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Vertex, UE::Geometry::EGeometryTopologyType::Triangle);
		TSet<int32> Selected;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			if (In.GetVertex(VertexID).X > 10.0)
			{
				Selected.Add(VertexID);
				Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshVertex(VertexID).Encoded());
			}
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Grid, MoveTemp(Selection));

		UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource([](const FVector3d&) { return 2.0f; });
		UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
		UseVertexValueSource(Settings->VertexScale);
		const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, SelectionData}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}});
		UTEST_EQUAL(TEXT("Displace: one output"), Outputs.Num(), 1);
		const TArray<int32>& Evaluated = *Source->EvaluatedVertexIDs;
		TestEqual(TEXT("Displace: one evaluation per selected vertex"), Evaluated.Num(), Selected.Num());
		TestTrue(TEXT("Displace: exactly the selected vertices were evaluated"), TSet<int32>(Evaluated).Difference(Selected).IsEmpty() && Selected.Difference(TSet<int32>(Evaluated)).IsEmpty());
		const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
		int32 Wrong = 0;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Selected.Contains(VertexID) ? 10.0 : 0.0, 1e-3) ? 0 : 1;
		}
		TestEqual(TEXT("Displace: selected vertices moved 0.5 x 10 x 2, the rest stayed"), Wrong, 0);
	}

	// Extrude: a face selection; only the vertices of the selected faces are evaluated.
	{
		UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
		const UE::Geometry::FDynamicMesh3& In = VertexValueMeshOf(Grid);
		UE::Geometry::FGeometrySelection Selection;
		Selection.InitializeTypes(UE::Geometry::EGeometryElementType::Face, UE::Geometry::EGeometryTopologyType::Triangle);
		TSet<int32> FaceVertices;
		for (const int32 TriangleID : In.TriangleIndicesItr())
		{
			if (In.GetTriCentroid(TriangleID).X > 20.0)
			{
				Selection.Selection.Add(UE::Geometry::FGeoSelectionID::MeshTriangle(TriangleID).Encoded());
				const UE::Geometry::FIndex3i T = In.GetTriangle(TriangleID);
				FaceVertices.Append({T.A, T.B, T.C});
			}
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Grid, MoveTemp(Selection));

		UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource([](const FVector3d&) { return 1.0f; });
		UPCGDynMeshExtrudeSettings* Settings = NewObject<UPCGDynMeshExtrudeSettings>();
		Settings->Distance.Constant = 10.0;
		UseVertexValueSource(Settings->VertexScale);
		const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, SelectionData}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}});
		UTEST_EQUAL(TEXT("Extrude: one output"), Outputs.Num(), 1);
		const TArray<int32>& Evaluated = *Source->EvaluatedVertexIDs;
		TestEqual(TEXT("Extrude: one evaluation per vertex of the selected faces"), Evaluated.Num(), FaceVertices.Num());
		TestTrue(TEXT("Extrude: exactly the selected faces' vertices were evaluated"),
			TSet<int32>(Evaluated).Difference(FaceVertices).IsEmpty() && FaceVertices.Difference(TSet<int32>(Evaluated)).IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueBuilderRefusedTest, "PCGUtils.DynMesh.VertexValue.PainterSourceRefusesBuilders",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueBuilderRefusedTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	UPCGDynMeshExtrudeSettings* Settings = NewObject<UPCGDynMeshExtrudeSettings>();
	TestTrue(TEXT("Extrude accepts Builders with the modifier off"), Settings->SupportsDeferredBuilderProcessing());
	Settings->VertexScale.bEnabled = true;
	TestTrue(TEXT("Extrude accepts Builders with a Vertex Color source"), Settings->SupportsDeferredBuilderProcessing());
	Settings->VertexScale.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
	TestFalse(TEXT("Extrude refuses Builders with a Painter source"), Settings->SupportsDeferredBuilderProcessing());

	UPCGCreatePrimitiveBoxSettings* Primitive = NewObject<UPCGCreatePrimitiveBoxSettings>();
	UPCGPrimitiveBuilderFactoryData* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
	Builder->Primitive = Primitive;
	Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
	UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource(nullptr);
	AddExpectedErrorPlain(TEXT("A Builder input was skipped: Vertex Scale Source is Painter, and a Painter needs a realized mesh."),
		EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("The Builder input is refused with an error"),
		RunVertexValueNode(Settings, {{VertexValueIn, Builder}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}}).Num(), 0);
	TestEqual(TEXT("Nothing was evaluated for the refused Builder"), Source->EvaluatedVertexIDs->Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexValueSavedNodeTest, "PCGUtils.DynMesh.VertexValue.SavedNodeBehavesTheSame",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshVertexValueSavedNodeTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	// A node saved before this change only stored the original properties; every new one loads at its default.
	FPCGUtilsDynMeshVertexScaleModifier Defaults;
	TestTrue(TEXT("New Apply Mode defaults to Multiply (the old behaviour)"), Defaults.ApplyMode == EPCGUtilsDynMeshVertexScaleApplyMode::Multiply);
	TestTrue(TEXT("New Clamp To Output Range defaults on (the old behaviour)"), Defaults.bClampToOutputRange);
	TestFalse(TEXT("New Use External Remap Curve defaults off"), Defaults.bUseExternalRemapCurve);
	TestTrue(TEXT("Source defaults to Vertex Color"), Defaults.Source == EPCGUtilsDynMeshVertexScaleSource::VertexColor);

	int32 Mismatches = 0;
	for (const bool bInvert : {false, true})
	{
		for (const FVector2D Out : {FVector2D(0.0, 1.0), FVector2D(0.5, 1.0), FVector2D(2.0, -1.0)})
		{
			for (const FVector2D In : {FVector2D(0.0, 1.0), FVector2D(0.2, 0.8)})
			{
				for (const bool bRemap : {false, true})
				{
					FPCGUtilsDynMeshVertexScaleModifier Saved;
					Saved.bEnabled = true;
					Saved.bInvert = bInvert;
					Saved.bRemap = bRemap;
					Saved.InputRange = In;
					Saved.OutputRange = Out;
					for (float V = -0.5f; V <= 1.5f; V += 0.0625f)
					{
						Mismatches += FMath::IsNearlyEqual(PCGUtilsDynMeshVertexScale::MapValue(Saved, V), LegacyVertexScaleMapValue(Saved, V), 1e-5f) ? 0 : 1;
					}
				}
			}
		}
	}
	TestEqual(TEXT("MapValue with the new defaults equals the old formula everywhere"), Mismatches, 0);

	// And end to end: the old Vertex Color example (black 0.5x, white 1x) still moves the same.
	UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
	PaintVertexValueGrid(Grid, [](const FVector3d& P) { return P.X < -0.01 ? 0.0f : 1.0f; });
	UPCGDynMeshDisplaceSettings* Settings = MakeVertexValueDisplace(10.0);
	Settings->VertexScale.bEnabled = true;
	Settings->VertexScale.bRemap = true;
	Settings->VertexScale.OutputRange = FVector2D(0.5, 1.0);
	const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, Grid}});
	UTEST_EQUAL(TEXT("One output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& In = VertexValueMeshOf(Grid);
	const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
	int32 Wrong = 0;
	for (const int32 VertexID : In.VertexIndicesItr())
	{
		Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, In.GetVertex(VertexID).X < -0.01 ? 2.5 : 5.0, 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("Black vertices move 2.5, white 5, as before"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshExtrudeVertexScaleTest, "PCGUtils.DynMesh.Extrude.VertexScaleVariesDistance",
	PCGUtilsDynMeshVertexValueTests::VertexValueTestFlags)
bool FPCGUtilsDynMeshExtrudeVertexScaleTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexValueTests;
	const auto Value = [](const FVector3d& P) { return static_cast<float>(1.0 + P.X / 100.0); };
	for (const EPCGUtilsDynMeshExtrudeDirection Mode : {EPCGUtilsDynMeshExtrudeDirection::FixedDirection,
		EPCGUtilsDynMeshExtrudeDirection::AverageFaceNormal, EPCGUtilsDynMeshExtrudeDirection::FaceNormals})
	{
		const FString Name = UEnum::GetValueAsString(Mode);
		UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = MakeVertexValueSource(Value);
		UPCGDynMeshExtrudeSettings* Settings = NewObject<UPCGDynMeshExtrudeSettings>();
		Settings->Distance.Constant = 10.0;
		Settings->ExtrudeDirection = Mode;
		UseVertexValueSource(Settings->VertexScale);
		const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, SelectAllVertexValueFaces(Grid)}, {PCGUtilsDynMeshVertexScale::PainterPinLabel, Source}});
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
		const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
		int32 Raised = 0, Wrong = 0;
		for (const int32 VertexID : Out.VertexIndicesItr())
		{
			const FVector3d P = Out.GetVertex(VertexID);
			if (P.Z > 1e-3)
			{
				++Raised;
				// The flat grid's normal is +Z, so every mode moves along Z, by Distance x the vertex's value.
				Wrong += FMath::IsNearlyEqual(P.Z, 10.0 * Value(P), 1e-3) && FMath::Abs(P.X) <= 50.0 + 1e-3 ? 0 : 1;
			}
		}
		// Every grid vertex is in the cap, including the boundary ones the extrusion re-creates with new IDs.
		TestEqual(FString::Printf(TEXT("%s: every grid vertex is raised"), *Name), Raised, VertexValueMeshOf(Grid).VertexCount());
		TestEqual(FString::Printf(TEXT("%s: each cap vertex is 10 x its own value high"), *Name), Wrong, 0);
	}

	// Vertex Color source: the same numbers from painted colours (value = colour, remapped 0..1 -> 0.5..1.5).
	UPCGDynamicMeshData* Grid = MakeVertexValueGrid();
	PaintVertexValueGrid(Grid, [](const FVector3d& P) { return static_cast<float>(0.5 + P.X / 100.0); });
	UPCGDynMeshExtrudeSettings* Settings = NewObject<UPCGDynMeshExtrudeSettings>();
	Settings->Distance.Constant = 10.0;
	Settings->VertexScale.bEnabled = true;
	Settings->VertexScale.bRemap = true;
	Settings->VertexScale.OutputRange = FVector2D(0.5, 1.5);
	const TArray<FPCGTaggedData> Outputs = RunVertexValueNode(Settings, {{VertexValueIn, SelectAllVertexValueFaces(Grid)}});
	UTEST_EQUAL(TEXT("Vertex Color: one output"), Outputs.Num(), 1);
	const UE::Geometry::FDynamicMesh3& Out = VertexValueMeshOf(Outputs[0].Data);
	int32 Wrong = 0;
	for (const int32 VertexID : Out.VertexIndicesItr())
	{
		const FVector3d P = Out.GetVertex(VertexID);
		Wrong += P.Z <= 1e-3 || FMath::IsNearlyEqual(P.Z, 10.0 * Value(P), 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("Vertex Color: each cap vertex is 10 x its painted value high"), Wrong, 0);
	return true;
}

#endif
