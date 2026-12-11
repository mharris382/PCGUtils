// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"
#include "Elements/Deform/PCGDynMeshDisplace.h"
#include "Elements/Deform/PCGSmoothDynamicMesh.h"
#include "Elements/Deform/PCGTransformDynMesh.h"
#include "Elements/Topology/PCGBevelEdges.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Elements/Topology/PCGDynMeshInset.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "GeometryScript/MeshPrimitiveFunctions.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Tests/PCGUtilsDynMeshVertexValueTestSource.h"
#include "Types/PCGUtilsDynMeshVertexScaleModifier.h"
#include "UDynamicMesh.h"

/**
 * The Vertex Scale opt-in on the process base (UPCGUtilsDynMeshProcessBaseSettings::GetVertexScaleModifier) and the
 * nodes adopting it: Transform, Inset Faces, Bevel Edges, and Displace's Painter source. Extrude and Displace's own
 * Vertex Scale behaviour is covered, unchanged, by PCGUtils.DynMesh.VertexValue.* and PCGUtils.DynMesh.Displace.*.
 */
namespace PCGUtilsDynMeshVertexScaleAdoptionTests
{
	using namespace UE::Geometry;
	constexpr EAutomationTestFlags AdoptionTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;
	const FName AdoptionIn = TEXT("In");
	const FName AdoptionPainter = PCGUtilsDynMeshVertexScale::PainterPinLabel;

	const FDynamicMesh3& AdoptionMeshOf(const UPCGData* Data)
	{
		const UPCGDynamicMeshSelectionData* Selection = Cast<UPCGDynamicMeshSelectionData>(Data);
		const UPCGDynamicMeshData* Mesh = Selection ? Selection->GetSourceMeshData() : CastChecked<UPCGDynamicMeshData>(Data);
		return *Mesh->GetDynamicMesh()->GetMeshPtr();
	}

	/** A flat Size x Size grid at Z = 0 facing +Z, centred on the origin, Steps x Steps vertices ((Steps - 1)^2 quads). */
	UPCGDynamicMeshData* MakeAdoptionGrid(float Size, int32 Steps)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendRectangleXY(Data->GetMutableDynamicMesh(),
			FGeometryScriptPrimitiveOptions(), FTransform::Identity, Size, Size, Steps, Steps);
		return Data;
	}

	/** A 100 cm cube centred on the origin, no subdivisions. */
	UPCGDynamicMeshData* MakeAdoptionBox()
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(Data->GetMutableDynamicMesh(), FGeometryScriptPrimitiveOptions(),
			FTransform::Identity, 100.0, 100.0, 100.0, 0, 0, 0, EGeometryScriptPrimitiveOriginMode::Center);
		return Data;
	}

	/** Gives every vertex one colour element, R = G = B = Value(Position). */
	void PaintAdoptionMesh(UPCGDynamicMeshData* Data, TFunctionRef<float(const FVector3d&)> Value)
	{
		Data->GetMutableDynamicMesh()->EditMesh([&Value](FDynamicMesh3& Mesh)
		{
			if (!Mesh.HasAttributes()) { Mesh.EnableAttributes(); }
			Mesh.Attributes()->EnablePrimaryColors();
			FDynamicMeshColorOverlay* Colors = Mesh.Attributes()->PrimaryColors();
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
				const FIndex3i T = Mesh.GetTriangle(TriangleID);
				Colors->SetTriangle(TriangleID, FIndex3i(Element[T.A], Element[T.B], Element[T.C]));
			}
		});
	}

	UPCGDynamicMeshSelectionData* SelectAdoptionFaces(UPCGDynamicMeshData* Data, TFunctionRef<bool(const FVector3d& Centroid)> Keep)
	{
		const FDynamicMesh3& Mesh = AdoptionMeshOf(Data);
		FGeometrySelection Selection;
		Selection.InitializeTypes(EGeometryElementType::Face, EGeometryTopologyType::Triangle);
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (Keep(Mesh.GetTriCentroid(TriangleID))) { Selection.Selection.Add(FGeoSelectionID::MeshTriangle(TriangleID).Encoded()); }
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Data, MoveTemp(Selection));
		return SelectionData;
	}

	int32 FindAdoptionVertex(const FDynamicMesh3& Mesh, const FVector3d& Position)
	{
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			if (Mesh.GetVertex(VertexID).Equals(Position, 1e-3)) { return VertexID; }
		}
		return INDEX_NONE;
	}

	/** Edge selection data holding the one mesh edge between the vertices at A and B. */
	UPCGDynamicMeshSelectionData* SelectAdoptionEdge(UPCGDynamicMeshData* Data, const FVector3d& A, const FVector3d& B)
	{
		const FDynamicMesh3& Mesh = AdoptionMeshOf(Data);
		const int32 EdgeID = Mesh.FindEdge(FindAdoptionVertex(Mesh, A), FindAdoptionVertex(Mesh, B));
		FGeometrySelection Selection;
		Selection.InitializeTypes(EGeometryElementType::Edge, EGeometryTopologyType::Triangle);
		if (Mesh.IsEdge(EdgeID)) { Selection.Selection.Add(FGeoSelectionID::MeshEdge(Mesh.GetTriEdgeIDFromEdgeID(EdgeID)).Encoded()); }
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Data, MoveTemp(Selection));
		return SelectionData;
	}

	struct FAdoptionInput
	{
		FName Pin;
		const UPCGData* Data = nullptr;
	};

	TArray<FPCGTaggedData> RunAdoptionNode(UPCGSettings* Settings, const TArray<FAdoptionInput>& Inputs, FName OutputPin = TEXT("Out"))
	{
		FPCGDataCollection Input;
		for (const FAdoptionInput& Entry : Inputs)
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
			if (Element->Execute(Context.Get())) { return Context->OutputData.GetInputsByPin(OutputPin); }
		}
		return {};
	}

	/** Labels of the data input pins (In or Mesh, Texture, Selector, Painter), in order; override pins are left out. */
	TArray<FName> AdoptionPinLabels(const UPCGSettings* Settings, TArray<FPCGPinProperties>* OutPins = nullptr)
	{
		const TSet<FName> DataPins = {TEXT("In"), TEXT("Mesh"), TEXT("Texture"), TEXT("Selector"), TEXT("Painter")};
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

	FString AdoptionLabelsText(const TArray<FName>& Labels)
	{
		return FString::JoinBy(Labels, TEXT(", "), [](const FName& Label) { return Label.ToString(); });
	}

	UPCGPrimitiveBuilderFactoryData* MakeAdoptionBuilder()
	{
		UPCGCreatePrimitiveBoxSettings* Primitive = NewObject<UPCGCreatePrimitiveBoxSettings>();
		UPCGPrimitiveBuilderFactoryData* Builder = NewObject<UPCGPrimitiveBuilderFactoryData>();
		Builder->Primitive = Primitive;
		Builder->Fitting.ScaleToFit.ScaleToFitMode = EPCGUtilsFitMode::None;
		return Builder;
	}

	bool AdoptionHasDegenerateFace(const FDynamicMesh3& Mesh, double MinArea = 1e-4)
	{
		for (const int32 TriangleID : Mesh.TriangleIndicesItr())
		{
			if (!(Mesh.GetTriArea(TriangleID) > MinArea)) { return true; }
		}
		return false;
	}

	/** Weight per corner sign for the Inset tests: (-,-) 0, (+,+) 1, the other two 0.5. */
	float AdoptionCornerWeight(const FVector3d& P)
	{
		if (P.X < 0.0 && P.Y < 0.0) { return 0.0f; }
		if (P.X > 0.0 && P.Y > 0.0) { return 1.0f; }
		return 0.5f;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexScaleAdoptionPinsTest, "PCGUtils.DynMesh.VertexValue.Adoption.PinsPerNodeAndMode",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshVertexScaleAdoptionPinsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	using EVSSource = EPCGUtilsDynMeshVertexScaleSource;

	auto Expect = [this](const UPCGSettings* Settings, const TArray<FName>& Expected, const TCHAR* What)
	{
		const TArray<FName> Actual = AdoptionPinLabels(Settings);
		TestTrue(FString::Printf(TEXT("%s: pins are [%s] (got [%s])"), What, *AdoptionLabelsText(Expected), *AdoptionLabelsText(Actual)), Actual == Expected);
	};

	// The four nodes that only add the optional pin: it is last, and only while Source is Painter.
	struct FOptInCase { UPCGUtilsDynMeshProcessBaseSettings* Settings; FPCGUtilsDynMeshVertexScaleModifier* Modifier; FName Main; const TCHAR* Name; };
	UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
	UPCGDynMeshInsetSettings* Inset = NewObject<UPCGDynMeshInsetSettings>();
	UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
	UPCGTransformDynMeshSettings* Transform = NewObject<UPCGTransformDynMeshSettings>();
	const FOptInCase Cases[] = {
		{Extrude, &Extrude->VertexScale, TEXT("In"), TEXT("Extrude Faces")},
		{Inset, &Inset->VertexScale, TEXT("In"), TEXT("Inset Faces")},
		{Bevel, &Bevel->VertexScale, TEXT("Mesh"), TEXT("Bevel Edges")},
		{Transform, &Transform->VertexScale, TEXT("In"), TEXT("Transform")}};
	for (const FOptInCase& Case : Cases)
	{
		TestTrue(FString::Printf(TEXT("%s opts in (GetVertexScaleModifier is its member)"), Case.Name), Case.Settings->GetVertexScaleModifier() == Case.Modifier);
		TestFalse(FString::Printf(TEXT("%s: Vertex Scale defaults off, so saved nodes load unchanged"), Case.Name), Case.Modifier->bEnabled);
		Expect(Case.Settings, {Case.Main, TEXT("Selector")}, *FString::Printf(TEXT("%s, Vertex Color source"), Case.Name));
		Case.Modifier->Source = EVSSource::Painter;
		TArray<FPCGPinProperties> Pins;
		AdoptionPinLabels(Case.Settings, &Pins);
		Expect(Case.Settings, {Case.Main, TEXT("Selector"), TEXT("Painter")}, *FString::Printf(TEXT("%s, Painter source (Enabled off)"), Case.Name));
		if (Pins.Num() == 3)
		{
			TestFalse(FString::Printf(TEXT("%s: the Vertex Scale Painter pin is optional"), Case.Name), Pins[2].IsRequiredPin());
			TestTrue(FString::Printf(TEXT("%s: the Painter pin is typed to the vertex value base"), Case.Name),
				Pins[2].AllowedTypes.IsSameType(FPCGDataTypeIdentifier(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId())));
		}
		Case.Modifier->bEnabled = true;
		Expect(Case.Settings, {Case.Main, TEXT("Selector"), TEXT("Painter")}, *FString::Printf(TEXT("%s, Painter source (Enabled on)"), Case.Name));
	}

	// Displace: the Texture pin is a required dependency (index 1), the Vertex Scale Painter optional (last); Source
	// Painter makes one required Painter pin at index 1 and no Texture pin.
	UPCGDynMeshDisplaceSettings* Displace = NewObject<UPCGDynMeshDisplaceSettings>();
	TestTrue(TEXT("Displace opts in"), Displace->GetVertexScaleModifier() == &Displace->VertexScale);
	Expect(Displace, {TEXT("In"), TEXT("Texture"), TEXT("Selector")}, TEXT("Displace, Source Texture (pin), Vertex Color"));
	Displace->VertexScale.Source = EVSSource::Painter;
	Expect(Displace, {TEXT("In"), TEXT("Texture"), TEXT("Selector"), TEXT("Painter")}, TEXT("Displace, Source Texture (pin), Vertex Scale Painter"));
	Displace->DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Random;
	Expect(Displace, {TEXT("In"), TEXT("Selector"), TEXT("Painter")}, TEXT("Displace, Source Random, Vertex Scale Painter"));
	Displace->DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Painter;
	TArray<FPCGPinProperties> DisplacePins;
	AdoptionPinLabels(Displace, &DisplacePins);
	Expect(Displace, {TEXT("In"), TEXT("Painter"), TEXT("Selector")}, TEXT("Displace, Source Painter, Vertex Scale Painter (one Painter pin)"));
	Displace->VertexScale.Source = EVSSource::VertexColor;
	Expect(Displace, {TEXT("In"), TEXT("Painter"), TEXT("Selector")}, TEXT("Displace, Source Painter, Vertex Color"));
	AdoptionPinLabels(Displace, &DisplacePins);
	if (TestEqual(TEXT("Displace, Source Painter: three data pins"), DisplacePins.Num(), 3))
	{
		TestTrue(TEXT("Displace, Source Painter: the Painter pin is required"), DisplacePins[1].IsRequiredPin());
		TestTrue(TEXT("Displace, Source Painter: the Painter pin has the Painter pin type"),
			DisplacePins[1].AllowedTypes.IsSameType(FPCGDataTypeIdentifier(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId())));
		TestFalse(TEXT("Displace, Source Painter: the pin tooltip never says Factory"), DisplacePins[1].Tooltip.ToString().Contains(TEXT("Factory")));
	}

	// A node that does not opt in gets no pin and nothing else.
	UPCGSmoothDynamicMeshSettings* Smooth = NewObject<UPCGSmoothDynamicMeshSettings>();
	TestTrue(TEXT("Smooth does not opt in"), Smooth->GetVertexScaleModifier() == nullptr);
	Expect(Smooth, {TEXT("In"), TEXT("Selector")}, TEXT("Smooth (no opt-in)"));
	TestFalse(TEXT("Smooth never reports a Vertex Scale Painter"), Smooth->UsesVertexScalePainter());

	// The base reports a Source (or Enabled) change on an opted-in node as structural: the pin and Builder types change.
	FStructProperty* MemberProperty = CastField<FStructProperty>(UPCGTransformDynMeshSettings::StaticClass()->FindPropertyByName(
		GET_MEMBER_NAME_CHECKED(UPCGTransformDynMeshSettings, VertexScale)));
	FProperty* SourceProperty = FPCGUtilsDynMeshVertexScaleModifier::StaticStruct()->FindPropertyByName(
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, Source));
	FProperty* ApplyModeProperty = FPCGUtilsDynMeshVertexScaleModifier::StaticStruct()->FindPropertyByName(
		GET_MEMBER_NAME_CHECKED(FPCGUtilsDynMeshVertexScaleModifier, ApplyMode));
	if (TestTrue(TEXT("Found the Vertex Scale and Source properties"), MemberProperty && SourceProperty && ApplyModeProperty))
	{
		FPropertyChangedEvent SourceEvent(SourceProperty);
		SourceEvent.SetActiveMemberProperty(MemberProperty);
		TestTrue(TEXT("Changing Vertex Scale Source on Transform is structural"),
			EnumHasAnyFlags(Transform->GetChangeTypeForProperty(SourceEvent), EPCGChangeType::Structural));
		FPropertyChangedEvent ApplyModeEvent(ApplyModeProperty);
		ApplyModeEvent.SetActiveMemberProperty(MemberProperty);
		TestFalse(TEXT("Changing Apply Mode is not structural"),
			EnumHasAnyFlags(Transform->GetChangeTypeForProperty(ApplyModeEvent), EPCGChangeType::Structural));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexScaleAdoptionBuilderTest, "PCGUtils.DynMesh.VertexValue.Adoption.PainterRefusesBuilders",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshVertexScaleAdoptionBuilderTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	UPCGTransformDynMeshSettings* Transform = NewObject<UPCGTransformDynMeshSettings>();
	UPCGDynMeshInsetSettings* Inset = NewObject<UPCGDynMeshInsetSettings>();
	UPCGBevelEdgesSettings* Bevel = NewObject<UPCGBevelEdgesSettings>();
	struct FCase { UPCGUtilsDynMeshProcessBaseSettings* Settings; FPCGUtilsDynMeshVertexScaleModifier* Modifier; FName Main; const TCHAR* Name; };
	const FCase Cases[] = {
		{Transform, &Transform->VertexScale, TEXT("In"), TEXT("Transform")},
		{Inset, &Inset->VertexScale, TEXT("In"), TEXT("Inset Faces")},
		{Bevel, &Bevel->VertexScale, TEXT("Mesh"), TEXT("Bevel Edges")}};
	for (const FCase& Case : Cases)
	{
		TestTrue(FString::Printf(TEXT("%s accepts Builders with Vertex Scale off"), Case.Name), Case.Settings->AcceptsBuilderInputs());
		Case.Modifier->bEnabled = true;
		TestTrue(FString::Printf(TEXT("%s accepts Builders with a Vertex Color source"), Case.Name), Case.Settings->AcceptsBuilderInputs());
		Case.Modifier->Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
		TestFalse(FString::Printf(TEXT("%s: SupportsDeferredBuilderProcessing is false with a Painter source"), Case.Name), Case.Settings->SupportsDeferredBuilderProcessing());
		TestFalse(FString::Printf(TEXT("%s: AcceptsBuilderInputs is false with a Painter source"), Case.Name), Case.Settings->AcceptsBuilderInputs());
		TestEqual(FString::Printf(TEXT("%s: the rejection reason is the Vertex Scale Painter one"), Case.Name),
			Case.Settings->GetBuilderInputRejectionReason().ToString(), PCGUtilsDynMeshVertexScale::GetBuilderRejectionReason().ToString());

		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		AddExpectedErrorPlain(TEXT("A Builder input was skipped: Vertex Scale Source is Painter, and a Painter needs a realized mesh."),
			EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(FString::Printf(TEXT("%s: the Builder input is refused with an error"), Case.Name),
			RunAdoptionNode(Case.Settings, {{Case.Main, MakeAdoptionBuilder()}, {AdoptionPainter, Source}}).Num(), 0);
		TestEqual(FString::Printf(TEXT("%s: nothing was evaluated for the refused Builder"), Case.Name), Source->EvaluatedVertexIDs->Num(), 0);
	}

	// Displace Source Painter refuses Builders with its own reason.
	UPCGDynMeshDisplaceSettings* Displace = NewObject<UPCGDynMeshDisplaceSettings>();
	Displace->DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Painter;
	TestFalse(TEXT("Displace, Source Painter: no Builders"), Displace->AcceptsBuilderInputs());
	UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
	AddExpectedErrorPlain(TEXT("A Builder input was skipped: Displace with Source Painter reads the Painter on the node's Painter pin, and a Painter needs a realized mesh."),
		EAutomationExpectedErrorFlags::Contains, 1);
	TestEqual(TEXT("Displace, Source Painter: the Builder input is refused with an error"),
		RunAdoptionNode(Displace, {{AdoptionIn, MakeAdoptionBuilder()}, {AdoptionPainter, Source}}).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexScaleTransformTest, "PCGUtils.DynMesh.VertexValue.Adoption.TransformBlendsPerVertex",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshVertexScaleTransformTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	// Colour 0 for X < -25, 0.5 for -25..25, 1 above: three bands on a 100 x 100 grid.
	const auto Weight = [](const FVector3d& P) { return P.X < -25.0 ? 0.0f : (P.X > 25.0 ? 1.0f : 0.5f); };
	const FVector Translation(0.0, 0.0, 10.0);
	const double AngleDegrees = 90.0;
	const double Scale = 2.0;

	for (const bool bSelection : {false, true})
	{
		UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 10);
		PaintAdoptionMesh(Grid, Weight);
		UPCGTransformDynMeshSettings* Settings = NewObject<UPCGTransformDynMeshSettings>();
		Settings->Transform = FTransform(FQuat(FVector::UpVector, FMath::DegreesToRadians(AngleDegrees)), Translation, FVector(Scale));
		Settings->VertexScale.bEnabled = true;
		const UPCGData* Input = Grid;
		if (bSelection)
		{
			Input = SelectAdoptionFaces(Grid, [](const FVector3d&) { return true; });
		}
		const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{AdoptionIn, Input}});
		const TCHAR* Mode = bSelection ? TEXT("Selection") : TEXT("Whole mesh");
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), Mode), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& In = AdoptionMeshOf(Grid);
		const FDynamicMesh3& Out = AdoptionMeshOf(Outputs[0].Data);
		int32 Wrong = 0;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			// Hand-computed: scale 1 + (2 - 1) w, then rotate w x 90 degrees about Z, then translate w x (0, 0, 10).
			const FVector3d P = In.GetVertex(VertexID);
			const double W = Weight(P);
			const FVector3d Scaled = P * (1.0 + (Scale - 1.0) * W);
			const double Angle = FMath::DegreesToRadians(AngleDegrees * W);
			const FVector3d Rotated(Scaled.X * FMath::Cos(Angle) - Scaled.Y * FMath::Sin(Angle), Scaled.X * FMath::Sin(Angle) + Scaled.Y * FMath::Cos(Angle), Scaled.Z);
			const FVector3d Expected = Rotated + FVector3d(Translation) * W;
			if (!Out.GetVertex(VertexID).Equals(Expected, 1e-3))
			{
				if (++Wrong <= 3) { AddInfo(FString::Printf(TEXT("%s: vertex at %s (w %.2f) is at %s, expected %s"), Mode, *P.ToString(), W, *Out.GetVertex(VertexID).ToString(), *Expected.ToString())); }
			}
		}
		TestEqual(FString::Printf(TEXT("%s: every vertex has the transform blended by its colour (0, 0.5, 1)"), Mode), Wrong, 0);
	}

	// Weight 2 extrapolates: twice the translation.
	UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 2);
	PaintAdoptionMesh(Grid, [](const FVector3d&) { return 1.0f; });
	UPCGTransformDynMeshSettings* Settings = NewObject<UPCGTransformDynMeshSettings>();
	Settings->Transform = FTransform(Translation);
	Settings->VertexScale.bEnabled = true;
	Settings->VertexScale.ApplyMode = EPCGUtilsDynMeshVertexScaleApplyMode::Add; // 1 + colour 1 = weight 2
	const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{AdoptionIn, Grid}});
	UTEST_EQUAL(TEXT("Extrapolation: one output"), Outputs.Num(), 1);
	int32 Wrong = 0;
	for (const int32 VertexID : AdoptionMeshOf(Outputs[0].Data).VertexIndicesItr())
	{
		Wrong += FMath::IsNearlyEqual(AdoptionMeshOf(Outputs[0].Data).GetVertex(VertexID).Z, 20.0, 1e-3) ? 0 : 1;
	}
	TestEqual(TEXT("Weight 2 (Add: 1 + 1) moves twice the translation, unclamped"), Wrong, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexScaleInsetTest, "PCGUtils.DynMesh.VertexValue.Adoption.InsetScalesPerVertex",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshVertexScaleInsetTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	// Two layouts: the single quad (its corners are on the mesh boundary, so the inner corner keeps its vertex ID), and
	// the centre quad of a 3 x 3 quad grid (its corners are interior, so the engine splits them and the inner corner gets a
	// new ID). The square of half-size A is inset by D: uniformly, a corner (sx A, sy A) goes to (sx (A - D), sy (A - D)).
	struct FLayout { int32 Steps; double HalfSize; double Distance; const TCHAR* Name; };
	const FLayout Layouts[] = {{2, 50.0, 10.0, TEXT("Boundary quad")}, {4, 50.0 / 3.0, 5.0, TEXT("Interior quad")}};
	struct FWeights { TFunction<float(const FVector3d&)> Value; const TCHAR* Name; };
	const FWeights WeightCases[] = {
		{[](const FVector3d&) { return 1.0f; }, TEXT("weight 1")},
		{[](const FVector3d&) { return 0.5f; }, TEXT("weight 0.5")},
		{[](const FVector3d&) { return 0.0f; }, TEXT("weight 0")},
		{[](const FVector3d& P) { return AdoptionCornerWeight(P); }, TEXT("mixed 0 / 0.5 / 1")}};

	for (const FLayout& Layout : Layouts)
	{
		for (const FWeights& Weights : WeightCases)
		{
			const FString Name = FString::Printf(TEXT("%s, %s"), Layout.Name, Weights.Name);
			UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, Layout.Steps);
			PaintAdoptionMesh(Grid, [&Weights](const FVector3d& P) { return Weights.Value(P); });
			const FDynamicMesh3& In = AdoptionMeshOf(Grid);
			const int32 InVertices = In.VertexCount();
			const int32 InTriangles = In.TriangleCount();
			UPCGDynMeshInsetSettings* Settings = NewObject<UPCGDynMeshInsetSettings>();
			Settings->Distance.Constant = Layout.Distance;
			Settings->VertexScale.bEnabled = true;
			const double A = Layout.HalfSize;
			UPCGDynamicMeshSelectionData* Selection = SelectAdoptionFaces(Grid, [A](const FVector3d& C) { return FMath::Abs(C.X) < A && FMath::Abs(C.Y) < A; });
			const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{AdoptionIn, Selection}});
			if (!TestEqual(FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
			const FDynamicMesh3& Out = AdoptionMeshOf(Outputs[0].Data);

			TestTrue(FString::Printf(TEXT("%s: the mesh is valid"), *Name), Out.CheckValidity(FDynamicMesh3::FValidityOptions(), EValidityCheckFailMode::ReturnOnly));
			TestFalse(FString::Printf(TEXT("%s: no degenerate face"), *Name), AdoptionHasDegenerateFace(Out));
			// The inner corners against the hand-computed positions (the output mesh, whatever the result selection holds).
			int32 Found = 0;
			for (const double SX : {-1.0, 1.0})
			{
				for (const double SY : {-1.0, 1.0})
				{
					const FVector3d Pre(SX * A, SY * A, 0.0);
					const FVector3d Uniform(SX * (A - Layout.Distance), SY * (A - Layout.Distance), 0.0);
					const double W = Weights.Value(Pre);
					const FVector3d Expected = Pre + W * (Uniform - Pre);
					bool bCorner = false;
					for (const int32 VertexID : Out.VertexIndicesItr()) { bCorner |= Out.GetVertex(VertexID).Equals(Expected, 1e-3); }
					if (bCorner) { ++Found; }
					else { AddInfo(FString::Printf(TEXT("%s: no inner corner at %s (w %.2f)"), *Name, *Expected.ToString(), W)); }
				}
			}
			TestEqual(FString::Printf(TEXT("%s: every inner corner is at Pre + w (Uniform - Pre)"), *Name), Found, 4);
			if (Weights.Value(FVector3d(A, A, 0)) == 0.0f && Weights.Value(FVector3d(-A, -A, 0)) == 0.0f)
			{
				// Every corner at weight 0: the zero-width ring is welded away, leaving the input mesh.
				TestEqual(FString::Printf(TEXT("%s: the vertex count is unchanged"), *Name), Out.VertexCount(), InVertices);
				TestEqual(FString::Printf(TEXT("%s: the triangle count is unchanged"), *Name), Out.TriangleCount(), InTriangles);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshVertexScaleBevelTest, "PCGUtils.DynMesh.VertexValue.Adoption.BevelScalesPerEndpoint",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshVertexScaleBevelTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	// One top edge of a 100 cm cube, from A = (-50, 50, 50) to B = (50, 50, 50), beveled 10 cm scaled by each end's colour.
	// Hand-computed: the generated vertices at each end lie on the two faces meeting that corner, at the end's distance
	// from it (10 x its colour), and nothing else moves.
	const FVector3d A(-50.0, 50.0, 50.0), B(50.0, 50.0, 50.0);
	struct FCase { float WA; float WB; const TCHAR* Name; };
	const FCase Cases[] = {{1.0f, 1.0f, TEXT("both ends 1")}, {0.5f, 0.5f, TEXT("both ends 0.5")}, {0.5f, 1.0f, TEXT("A 0.5, B 1 (taper)")}};
	for (const bool bClamp : {true, false})
	{
		for (const FCase& Case : Cases)
		{
			const FString Name = FString::Printf(TEXT("%s, Clamp Overlap %s"), Case.Name, bClamp ? TEXT("on") : TEXT("off"));
			UPCGDynamicMeshData* Box = MakeAdoptionBox();
			PaintAdoptionMesh(Box, [&](const FVector3d& P) { return P.Equals(A, 1e-3) ? Case.WA : (P.Equals(B, 1e-3) ? Case.WB : 1.0f); });
			const FDynamicMesh3& In = AdoptionMeshOf(Box);
			UPCGBevelEdgesSettings* Settings = NewObject<UPCGBevelEdgesSettings>();
			Settings->BevelDistance.Constant = 10.0;
			Settings->bClampOverlap = bClamp;
			Settings->VertexScale.bEnabled = true;
			const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{TEXT("Mesh"), SelectAdoptionEdge(Box, A, B)}});
			if (!TestEqual(FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
			const FDynamicMesh3& Out = AdoptionMeshOf(Outputs[0].Data);
			TestTrue(FString::Printf(TEXT("%s: the edge was beveled (more vertices)"), *Name), Out.VertexCount() > In.VertexCount());
			TestFalse(FString::Printf(TEXT("%s: no degenerate face"), *Name), AdoptionHasDegenerateFace(Out));
			int32 NearA = 0, NearB = 0, Wrong = 0;
			for (const int32 VertexID : Out.VertexIndicesItr())
			{
				const FVector3d P = Out.GetVertex(VertexID);
				const bool bOriginal = FindAdoptionVertex(In, P) != INDEX_NONE;
				if (bOriginal) { continue; }
				const double DA = FVector3d::Dist(P, A), DB = FVector3d::Dist(P, B);
				const bool bAtA = DA < DB;
				const double Expected = 10.0 * (bAtA ? Case.WA : Case.WB);
				const double Actual = bAtA ? DA : DB;
				// On the top face (Z = 50) or the side face (Y = 50).
				const bool bOnFace = FMath::IsNearlyEqual(P.Z, 50.0, 1e-3) || FMath::IsNearlyEqual(P.Y, 50.0, 1e-3);
				if (!FMath::IsNearlyEqual(Actual, Expected, 1e-3) || !bOnFace)
				{
					if (++Wrong <= 4) { AddInfo(FString::Printf(TEXT("%s: new vertex %s is %.4f from its end, expected %.4f"), *Name, *P.ToString(), Actual, Expected)); }
				}
				(bAtA ? NearA : NearB) += 1;
			}
			TestTrue(FString::Printf(TEXT("%s: both ends generated vertices"), *Name), NearA > 0 && NearB > 0);
			TestEqual(FString::Printf(TEXT("%s: every generated vertex is 10 x its end's colour from that end"), *Name), Wrong, 0);
		}
	}

	// Weight 0 at one end: the edge cannot be beveled there, so it is omitted with a warning and the mesh is unchanged.
	UPCGDynamicMeshData* Box = MakeAdoptionBox();
	PaintAdoptionMesh(Box, [&](const FVector3d& P) { return P.Equals(A, 1e-3) ? 0.0f : 1.0f; });
	const int32 InVertices = AdoptionMeshOf(Box).VertexCount();
	UPCGBevelEdgesSettings* Settings = NewObject<UPCGBevelEdgesSettings>();
	Settings->BevelDistance.Constant = 10.0;
	Settings->VertexScale.bEnabled = true;
	AddExpectedErrorPlain(TEXT("Vertex Scale gave 1 selected edges an endpoint with a distance of 0 or less; those edges were not beveled."),
		EAutomationExpectedErrorFlags::Contains, 1);
	const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{TEXT("Mesh"), SelectAdoptionEdge(Box, A, B)}});
	UTEST_EQUAL(TEXT("Weight 0: one output"), Outputs.Num(), 1);
	TestEqual(TEXT("Weight 0: the edge is skipped, so the mesh keeps its vertices"), AdoptionMeshOf(Outputs[0].Data).VertexCount(), InVertices);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsDynMeshDisplacePainterSourceTest, "PCGUtils.DynMesh.VertexValue.Adoption.DisplacePainterSource",
	PCGUtilsDynMeshVertexScaleAdoptionTests::AdoptionTestFlags)
bool FPCGUtilsDynMeshDisplacePainterSourceTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshVertexScaleAdoptionTests;
	const auto Value = [](const FVector3d& P) { return static_cast<float>(0.5 + P.X / 100.0); };
	auto MakeSettings = []()
	{
		UPCGDynMeshDisplaceSettings* Settings = NewObject<UPCGDynMeshDisplaceSettings>();
		Settings->DisplaceSource = EPCGUtilsDynMeshDisplaceSource::Painter;
		Settings->Magnitude.Constant = 10.0;
		Settings->Center = 0.5;
		Settings->bRecomputeNormals = false;
		Settings->bAverageCoincidentVertices = false;
		return Settings;
	};

	// The Painter value goes through the texture path: offset = (value - Center) x Magnitude along the normal (+Z).
	for (const EPCGUtilsDynMeshDisplaceChannel Channel : {EPCGUtilsDynMeshDisplaceChannel::Red, EPCGUtilsDynMeshDisplaceChannel::Luminance})
	{
		const FString Name = UEnum::GetValueAsString(Channel);
		UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 10);
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		Source->ValueAt = Value;
		UPCGDynMeshDisplaceSettings* Settings = MakeSettings();
		Settings->Channel = Channel;
		const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{AdoptionIn, Grid}, {AdoptionPainter, Source}});
		if (!TestEqual(FString::Printf(TEXT("%s: one output"), *Name), Outputs.Num(), 1)) { continue; }
		const FDynamicMesh3& In = AdoptionMeshOf(Grid);
		const FDynamicMesh3& Out = AdoptionMeshOf(Outputs[0].Data);
		int32 Wrong = 0;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			const double Expected = (Value(In.GetVertex(VertexID)) - 0.5) * 10.0;
			Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Expected, 1e-3) ? 0 : 1;
		}
		TestEqual(FString::Printf(TEXT("%s: each vertex moved (value - Center) x Magnitude (a scalar Painter ignores the channel)"), *Name), Wrong, 0);
	}

	// Vertex Scale with a vertex colour source still scales Magnitude per vertex.
	{
		UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 4);
		PaintAdoptionMesh(Grid, [](const FVector3d&) { return 0.5f; });
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		Source->ValueAt = [](const FVector3d&) { return 1.5f; };
		UPCGDynMeshDisplaceSettings* Settings = MakeSettings();
		Settings->VertexScale.bEnabled = true;
		const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(Settings, {{AdoptionIn, Grid}, {AdoptionPainter, Source}});
		UTEST_EQUAL(TEXT("Painter source with Vertex Color scale: one output"), Outputs.Num(), 1);
		int32 Wrong = 0;
		for (const int32 VertexID : AdoptionMeshOf(Outputs[0].Data).VertexIndicesItr())
		{
			Wrong += FMath::IsNearlyEqual(AdoptionMeshOf(Outputs[0].Data).GetVertex(VertexID).Z, (1.5 - 0.5) * 10.0 * 0.5, 1e-3) ? 0 : 1;
		}
		TestEqual(TEXT("Painter source with Vertex Color scale: (1.5 - 0.5) x 10 x 0.5 = 5"), Wrong, 0);
	}

	// A selection: only the selected vertices are evaluated and moved.
	{
		UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 10);
		const FDynamicMesh3& In = AdoptionMeshOf(Grid);
		FGeometrySelection Selection;
		Selection.InitializeTypes(EGeometryElementType::Vertex, EGeometryTopologyType::Triangle);
		TSet<int32> Selected;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			if (In.GetVertex(VertexID).X > 10.0) { Selected.Add(VertexID); Selection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded()); }
		}
		UPCGDynamicMeshSelectionData* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
		SelectionData->Initialize(Grid, MoveTemp(Selection));
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		Source->ValueAt = [](const FVector3d&) { return 1.0f; };
		const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(MakeSettings(), {{AdoptionIn, SelectionData}, {AdoptionPainter, Source}});
		UTEST_EQUAL(TEXT("Selection: one output"), Outputs.Num(), 1);
		TestTrue(TEXT("Selection: exactly the selected vertices were evaluated"), TSet<int32>(*Source->EvaluatedVertexIDs).Difference(Selected).IsEmpty()
			&& Selected.Difference(TSet<int32>(*Source->EvaluatedVertexIDs)).IsEmpty());
		const FDynamicMesh3& Out = AdoptionMeshOf(Outputs[0].Data);
		int32 Wrong = 0;
		for (const int32 VertexID : In.VertexIndicesItr())
		{
			Wrong += FMath::IsNearlyEqual(Out.GetVertex(VertexID).Z, Selected.Contains(VertexID) ? 5.0 : 0.0, 1e-3) ? 0 : 1;
		}
		TestEqual(TEXT("Selection: selected vertices moved (1 - 0.5) x 10, the rest stayed"), Wrong, 0);
	}

	// No value: those vertices are not moved, with a warning giving the count.
	{
		UPCGDynamicMeshData* Grid = MakeAdoptionGrid(100.0f, 2);
		UPCGUtilsDynMeshVertexValueTestSourceData* Source = NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>();
		Source->bNoValue = true;
		AddExpectedErrorPlain(TEXT("Painter (input 0): the Painter gave 4 vertices no value under channel R; they were not moved."), EAutomationExpectedErrorFlags::Contains, 1);
		const TArray<FPCGTaggedData> Outputs = RunAdoptionNode(MakeSettings(), {{AdoptionIn, Grid}, {AdoptionPainter, Source}});
		UTEST_EQUAL(TEXT("No value: one output"), Outputs.Num(), 1);
		int32 Moved = 0;
		for (const int32 VertexID : AdoptionMeshOf(Outputs[0].Data).VertexIndicesItr())
		{
			Moved += FMath::IsNearlyZero(AdoptionMeshOf(Outputs[0].Data).GetVertex(VertexID).Z, 1e-6) ? 0 : 1;
		}
		TestEqual(TEXT("No value: nothing moved"), Moved, 0);
	}

	// Errors, each naming its one invariant.
	{
		AddExpectedErrorPlain(TEXT("Painter: Source is Painter but nothing is connected to the Painter pin."), EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(TEXT("No Painter connected: no output"), RunAdoptionNode(MakeSettings(), {{AdoptionIn, MakeAdoptionGrid(100.0f, 2)}}).Num(), 0);

		UPCGDynMeshDisplaceSettings* Clash = MakeSettings();
		Clash->VertexScale.bEnabled = true;
		Clash->VertexScale.Source = EPCGUtilsDynMeshVertexScaleSource::Painter;
		AddExpectedErrorPlain(TEXT("Vertex Scale Source is Painter while Source is Painter; the one Painter pin carries the displacement value."),
			EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(TEXT("Vertex Scale Painter with Source Painter: no output"),
			RunAdoptionNode(Clash, {{AdoptionIn, MakeAdoptionGrid(100.0f, 2)}, {AdoptionPainter, NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>()}}).Num(), 0);

		UPCGDynMeshDisplaceSettings* PerAxis = MakeSettings();
		PerAxis->DirectionMode = EPCGUtilsDynMeshDisplaceDirection::PerAxis;
		AddExpectedErrorPlain(TEXT("Direction Mode is Per Axis, which needs Source Random; with Source Painter use Vertex Normal or Fixed Direction."),
			EAutomationExpectedErrorFlags::Contains, 1);
		TestEqual(TEXT("Per Axis with Source Painter: no output"),
			RunAdoptionNode(PerAxis, {{AdoptionIn, MakeAdoptionGrid(100.0f, 2)}, {AdoptionPainter, NewObject<UPCGUtilsDynMeshVertexValueTestSourceData>()}}).Num(), 0);
	}
	return true;
}

#endif
