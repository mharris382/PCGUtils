// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/PCGUtilsDynMeshAttributeHelpers.h"
#include "Data/PCGPointArrayData.h"
#include "Elements/Painters/PCGDynMeshAxisGradientPainter.h"
#include "Elements/Painters/PCGDynMeshCombinePainters.h"
#include "Elements/Painters/PCGDynMeshPainterFromPoints.h"
#include "Elements/Painters/PCGDynMeshPainterMath.h"
#include "Elements/Painters/PCGDynMeshPointsToPainter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPainterCompositionTest,
	"PCGUtils.DynMesh.Painter.NestedComposition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPainterCompositionTest::RunTest(const FString&)
{
	using namespace UE::Geometry;

	UPCGDynMeshAxisGradientPainterFactoryData* Gradient =
		NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
	Gradient->Origin = FVector::ZeroVector;
	Gradient->Axis = FVector::UpVector;
	Gradient->StartDistance = 0.0f;
	Gradient->EndDistance = 100.0f;

	UPCGDynMeshPainterFromPointsFactoryData* Brush =
		NewObject<UPCGDynMeshPainterFromPointsFactoryData>();
	Brush->Falloff = EPCGUtilsDynMeshPainterFalloff::Smooth;
	Brush->Reduction = EPCGUtilsDynMeshPainterPointReduction::Max;
	Brush->bClampValue = true;
	FPCGUtilsDynMeshPreparedPaintPoint& Point = Brush->Points.Emplace_GetRef();
	Point.bUseBoundsShape = false;
	Point.OuterRadius = 100.0f;
	Point.Value = 1.0f;
	FPCGUtilsDynMeshPreparedPaintPoint& WeakerOverlappingPoint = Brush->Points.Emplace_GetRef();
	WeakerOverlappingPoint.bUseBoundsShape = false;
	WeakerOverlappingPoint.OuterRadius = 100.0f;
	WeakerOverlappingPoint.Value = 0.25f;

	const UPCGDynMeshPainterFromPointsProviderSettings* PointProviderDefaults =
		NewObject<UPCGDynMeshPainterFromPointsProviderSettings>();
	TestEqual(TEXT("Bounds Brush Painter defaults its value selector to $Density"),
		PointProviderDefaults->ValueSelector.GetPointProperty(), EPCGPointProperties::Density);
	TestEqual(TEXT("Bounds Brush Painter defaults to fitted point bounds"),
		PointProviderDefaults->RadiusSource, EPCGUtilsDynMeshPainterRadiusSource::Bounds);
	TestEqual(TEXT("Bounds Brush Painter defaults its falloff power to $Steepness"),
		PointProviderDefaults->FalloffPowerSelector.GetPointProperty(), EPCGPointProperties::Steepness);
	TestTrue(TEXT("Bounds Brush Painter exposes Clamp Value enabled by default"),
		PointProviderDefaults->bClampValue);

	UPCGDynMeshPainterMathFactoryData* Multiply = NewObject<UPCGDynMeshPainterMathFactoryData>();
	Multiply->Operation = EPCGUtilsDynMeshPainterMathOperation::Multiply;
	Multiply->A = Gradient;
	Multiply->B = Brush;

	FDynamicMesh3 Mesh;
	const FPCGUtilsDynMeshPainterEvaluationContext EvaluationContext(nullptr, Mesh, FTransform::Identity);
	const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Multiply->CreateOperation(nullptr);
	TestTrue(TEXT("Nested Painter operation is created"), Operation.IsValid());
	if (!Operation || !Operation->Initialize(EvaluationContext))
	{
		AddError(TEXT("Nested Painter operation did not initialize."));
		return false;
	}

	FPCGUtilsDynMeshPainterSample Sample;
	Sample.LocalPosition = FVector(0.0, 0.0, 50.0);
	Sample.WorldPosition = Sample.LocalPosition;
	Sample.VertexID = 7;

	// The Gradient and strongest overlapping brush both evaluate to 0.5 here. Max keeps the stronger brush,
	// then Painter Math evaluates the two children directly and multiplies them.
	TestTrue(TEXT("Axis Gradient multiplied by smooth point brush evaluates to 0.25"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 0.25f, KINDA_SMALL_NUMBER));

	Sample.WorldPosition = FVector(0.0, 0.0, 200.0);
	TestTrue(TEXT("Point brush contributes zero outside its radius"),
		FMath::IsNearlyZero(Operation->Evaluate(Sample).Scalar));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPainterColorResolutionTest,
	"PCGUtils.DynMesh.Painter.ColorResolution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPainterColorResolutionTest::RunTest(const FString&)
{
	using namespace UE::Geometry;

	FVector4f Destination(0.0f, 0.1f, 0.2f, 0.3f);
	PCGUtilsDynMeshPainters::ResolveValueToColor(
		FPCGUtilsDynMeshPainterValue::MakeScalar(0.75f),
		EPCGUtilsDynMeshPainterColorChannel::Red |
			EPCGUtilsDynMeshPainterColorChannel::Blue,
		Destination);
	TestTrue(TEXT("Scalar Painter broadcasts only to requested channels"),
		Destination.Equals(FVector4f(0.75f, 0.1f, 0.75f, 0.3f)));

	Destination = FVector4f(0.0f, 0.1f, 0.2f, 0.3f);
	PCGUtilsDynMeshPainters::ResolveValueToColor(
		FPCGUtilsDynMeshPainterValue::MakeColor(
			FVector4f(0.4f, 0.5f, 0.6f, 0.7f),
			EPCGUtilsDynMeshPainterColorChannel::Red |
				EPCGUtilsDynMeshPainterColorChannel::Alpha),
		EPCGUtilsDynMeshPainterColorChannel::Green |
			EPCGUtilsDynMeshPainterColorChannel::Alpha,
		Destination);
	TestTrue(TEXT("Color Painter writes only requested channels that it defines"),
		Destination.Equals(FVector4f(0.0f, 0.1f, 0.2f, 0.7f)));

	UPCGDynMeshAxisGradientPainterFactoryData* Gradient =
		NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
	Gradient->Axis = FVector::UpVector;
	Gradient->StartDistance = 0.0f;
	Gradient->EndDistance = 100.0f;

	UPCGDynMeshPainterFromPointsFactoryData* Brush =
		NewObject<UPCGDynMeshPainterFromPointsFactoryData>();
	Brush->Falloff = EPCGUtilsDynMeshPainterFalloff::Hard;
	FPCGUtilsDynMeshPreparedPaintPoint& Point = Brush->Points.Emplace_GetRef();
	Point.bUseBoundsShape = false;
	Point.OuterRadius = 100.0f;
	Point.Value = 0.8f;

	UPCGDynMeshCombinePaintersFactoryData* Combine =
		NewObject<UPCGDynMeshCombinePaintersFactoryData>();
	Combine->ChannelPainters.SetNumZeroed(4);
	Combine->ChannelPainters[0] = Gradient;
	Combine->ChannelPainters[3] = Brush;

	FDynamicMesh3 Mesh;
	const FPCGUtilsDynMeshPainterEvaluationContext EvaluationContext(nullptr, Mesh, FTransform::Identity);
	const TSharedPtr<FPCGUtilsDynMeshPainterOperation> CombineOperation =
		Combine->CreateOperation(nullptr);
	const bool bCombineInitialized =
		CombineOperation && CombineOperation->Initialize(EvaluationContext);
	TestTrue(TEXT("Combine Painters initializes"), bCombineInitialized);
	if (!bCombineInitialized)
	{
		return false;
	}

	FPCGUtilsDynMeshPainterSample Sample;
	Sample.LocalPosition = FVector(0.0, 0.0, 50.0);
	Sample.WorldPosition = Sample.LocalPosition;
	const FPCGUtilsDynMeshPainterValue CombinedValue = CombineOperation->Evaluate(Sample);
	TestEqual(TEXT("Combine Painters returns a color Painter"),
		CombinedValue.Type, EPCGUtilsDynMeshPainterValueType::Color);
	TestTrue(TEXT("Combine Painters maps scalar children into their R and A targets"),
		CombinedValue.Color.Equals(FVector4f(0.5f, 0.0f, 0.0f, 0.8f)));
	TestEqual(TEXT("Combine Painters marks only connected output channels"),
		static_cast<uint8>(CombinedValue.ColorChannels),
		static_cast<uint8>(EPCGUtilsDynMeshPainterColorChannel::Red |
			EPCGUtilsDynMeshPainterColorChannel::Alpha));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshRadialPainterShapeTest,
	"PCGUtils.DynMesh.Painter.RadialBrushShape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshRadialPainterShapeTest::RunTest(const FString&)
{
	using namespace UE::Geometry;

	UPCGDynMeshPainterFromPointsFactoryData* Brush =
		NewObject<UPCGDynMeshPainterFromPointsFactoryData>();
	Brush->Falloff = EPCGUtilsDynMeshPainterFalloff::Linear;
	Brush->Reduction = EPCGUtilsDynMeshPainterPointReduction::Max;
	Brush->bClampValue = true;
	FPCGUtilsDynMeshPreparedPaintPoint& Point = Brush->Points.Emplace_GetRef();
	Point.bUseBoundsShape = true;
	Point.LocalOuterRadii = FVector(100.0, 50.0, 25.0);
	Point.InnerRadiusFraction = 0.5f;
	Point.FalloffPower = 2.0f;
	Point.Value = 1.0f;

	FDynamicMesh3 Mesh;
	const FPCGUtilsDynMeshPainterEvaluationContext EvaluationContext(nullptr, Mesh, FTransform::Identity);
	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Brush->CreateOperation(nullptr);
	const bool bInitialized = Operation && Operation->Initialize(EvaluationContext);
	TestTrue(TEXT("Bounds-fitted radial Painter initializes"), bInitialized);
	if (!bInitialized)
	{
		return false;
	}

	FPCGUtilsDynMeshPainterSample Sample;
	Sample.WorldPosition = FVector(25.0, 0.0, 0.0);
	TestTrue(TEXT("Inner radius produces a solid core"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 1.0f));
	Sample.WorldPosition = FVector(75.0, 0.0, 0.0);
	TestTrue(TEXT("Falloff starts at the inner radius and applies its point power"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 0.25f));
	Sample.WorldPosition = FVector(0.0, 40.0, 0.0);
	TestTrue(TEXT("Non-uniform bounds produce ellipsoidal distance"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 0.16f, KINDA_SMALL_NUMBER));
	Sample.WorldPosition = FVector(0.0, 0.0, 30.0);
	TestTrue(TEXT("Samples outside the fitted ellipsoid contribute zero"),
		FMath::IsNearlyZero(Operation->Evaluate(Sample).Scalar));

	Brush->Falloff = EPCGUtilsDynMeshPainterFalloff::Hard;
	Brush->Reduction = EPCGUtilsDynMeshPainterPointReduction::Add;
	Point.Value = 0.75f;
	const FPCGUtilsDynMeshPreparedPaintPoint SecondPoint = Point;
	Brush->Points.Add(SecondPoint);
	Sample.WorldPosition = FVector::ZeroVector;
	Operation = Brush->CreateOperation(nullptr);
	Operation->Initialize(EvaluationContext);
	TestTrue(TEXT("Clamp Value clamps the reduced result to one"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 1.0f));
	Brush->bClampValue = false;
	Operation = Brush->CreateOperation(nullptr);
	Operation->Initialize(EvaluationContext);
	TestTrue(TEXT("Disabling Clamp Value preserves values above one"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 1.5f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPointsToPainterTest,
	"PCGUtils.DynMesh.Painter.PointsToPainter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPointsToPainterTest::RunTest(const FString&)
{
	using namespace UE::Geometry;

	const UPCGDynMeshPointsToPainterProviderSettings* Defaults =
		NewObject<UPCGDynMeshPointsToPainterProviderSettings>();
	TestEqual(TEXT("Scalar mode defaults to $Density"),
		Defaults->ScalarValueSelector.GetPointProperty(), EPCGPointProperties::Density);
	TestEqual(TEXT("Color mode defaults to $Color"),
		Defaults->ColorValueSelector.GetPointProperty(), EPCGPointProperties::Color);

	UPCGPointArrayData* FirstPoints = NewObject<UPCGPointArrayData>();
	UPCGPointArrayData* SecondPoints = NewObject<UPCGPointArrayData>();
	FirstPoints->SetNumPoints(3);
	SecondPoints->SetNumPoints(3);
	FirstPoints->GetDensityValueRange()[1] = 0.2f;
	SecondPoints->GetDensityValueRange()[1] = 0.8f;
	FirstPoints->GetColorValueRange()[1] = FVector4(0.1, 0.2, 0.3, 0.4);
	SecondPoints->GetColorValueRange()[1] = FVector4(0.5, 0.6, 0.7, 0.8);

	FDynamicMesh3 Mesh;
	Mesh.AppendVertex(FVector3d::Zero());
	Mesh.AppendVertex(FVector3d::UnitX());
	Mesh.AppendVertex(FVector3d::UnitY());
	Mesh.AppendVertex(FVector3d::UnitZ());
	Mesh.RemoveVertex(1);
	const FPCGUtilsDynMeshPainterEvaluationContext EvaluationContext(
		nullptr, Mesh, FTransform::Identity, 1, 2);
	FPCGUtilsDynMeshPainterSample Sample;
	// DynMesh To Points emits valid vertices in iterator order. With vertex ID 1 removed, vertex 2 maps to
	// point index 1 rather than being used directly as a point-array index.
	Sample.VertexID = 2;

	UPCGDynMeshPointsToPainterFactoryData* Factory =
		NewObject<UPCGDynMeshPointsToPainterFactoryData>();
	Factory->PointDataSets = {FirstPoints, SecondPoints};
	Factory->bUseVertexIDs = false; // Explicit compatibility coverage for old point-order graphs.
	Factory->Mode = EPCGUtilsDynMeshPointsToPainterMode::Scalar;
	Factory->ValueSelector.SetPointProperty(EPCGPointProperties::Density);
	TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Factory->CreateOperation(nullptr);
	const bool bScalarInitialized = Operation && Operation->Initialize(EvaluationContext);
	TestTrue(TEXT("Painter by Vertex ID initializes against the matching second dataset"), bScalarInitialized);
	if (!bScalarInitialized)
	{
		return false;
	}
	TestTrue(TEXT("Scalar Painter reads point index matching the vertex index"),
		FMath::IsNearlyEqual(Operation->Evaluate(Sample).Scalar, 0.8f));

	Factory->Mode = EPCGUtilsDynMeshPointsToPainterMode::Color;
	Factory->ValueSelector.SetPointProperty(EPCGPointProperties::Color);
	Operation = Factory->CreateOperation(nullptr);
	const bool bColorInitialized = Operation && Operation->Initialize(EvaluationContext);
	TestTrue(TEXT("Color Painter by Vertex ID initializes"), bColorInitialized);
	if (!bColorInitialized)
	{
		return false;
	}
	const FPCGUtilsDynMeshPainterValue ColorValue = Operation->Evaluate(Sample);
	TestEqual(TEXT("Color mode returns a color Painter"),
		ColorValue.Type, EPCGUtilsDynMeshPainterValueType::Color);
	TestTrue(TEXT("Color Painter reads $Color from the paired dataset"),
		ColorValue.Color.Equals(FVector4f(0.5f, 0.6f, 0.7f, 0.8f)));
	TestEqual(TEXT("Color Painter defines all RGBA channels"),
		static_cast<uint8>(ColorValue.ColorChannels),
		static_cast<uint8>(EPCGUtilsDynMeshPainterColorChannel::All));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPCGUtilsDynMeshPainterSplitOverlayTest,
	"PCGUtils.DynMesh.Painter.SplitColorOverlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsDynMeshPainterSplitOverlayTest::RunTest(const FString&)
{
	using namespace UE::Geometry;

	FDynamicMesh3 Mesh;
	const int32 V0 = Mesh.AppendVertex(FVector3d(0.0, 0.0, 0.0));
	const int32 V1 = Mesh.AppendVertex(FVector3d(1.0, 0.0, 0.0));
	const int32 V2 = Mesh.AppendVertex(FVector3d(1.0, 1.0, 0.0));
	const int32 V3 = Mesh.AppendVertex(FVector3d(0.0, 1.0, 0.0));
	const int32 T0 = Mesh.AppendTriangle(V0, V1, V2);
	const int32 T1 = Mesh.AppendTriangle(V0, V2, V3);
	Mesh.EnableAttributes();
	Mesh.Attributes()->EnablePrimaryColors();
	FDynamicMeshColorOverlay* Overlay = Mesh.Attributes()->PrimaryColors();

	const FVector4f OldColor(0.1f, 0.2f, 0.3f, 0.4f);
	const FIndex3i FirstElements(
		Overlay->AppendElement(OldColor),
		Overlay->AppendElement(OldColor),
		Overlay->AppendElement(OldColor));
	const FIndex3i SecondElements(
		Overlay->AppendElement(OldColor),
		Overlay->AppendElement(OldColor),
		Overlay->AppendElement(OldColor));
	Overlay->SetTriangle(T0, FirstElements);
	Overlay->SetTriangle(T1, SecondElements);

	const FVector4f Painted(0.9f, 0.8f, 0.7f, 0.6f);
	PCGUtilsDynMeshAttributeHelpers::SetVertexColor(Mesh, *Overlay, V0, Painted);

	TestTrue(TEXT("First split color element is painted"),
		Overlay->GetElement(FirstElements.A).Equals(Painted));
	TestTrue(TEXT("Second split color element is painted consistently"),
		Overlay->GetElement(SecondElements.A).Equals(Painted));
	TestTrue(TEXT("Unrelated overlay elements are preserved"),
		Overlay->GetElement(FirstElements.B).Equals(OldColor));
	TestTrue(TEXT("Existing base-color lookup reads an attached overlay element"),
		PCGUtilsDynMeshAttributeHelpers::GetVertexColor(Mesh, *Overlay, V0, FVector4f::Zero()).Equals(Painted));
	return true;
}


// Painters in Builder chains (2026-12-07). Paint Vertex Color on a Builder paints at realisation, with the chain's
// Selectors deciding which vertices are written: the realised mesh must carry the same colour at every corner as the
// same nodes run on the realised mesh. Painters that cannot be evaluated deferred refuse with the exact reason.
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Elements/Attributes/PCGDynMeshPaintVertexColor.h"
#include "Data/PCGDynamicMeshData.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "PCGContext.h"
#include "UDynamicMesh.h"
#include "Elements/Painters/PCGDynMeshBlurPainter.h"
#include "Elements/Painters/PCGDynMeshConstantPainter.h"
#include "Elements/Painters/PCGDynMeshDistancePainter.h"
#include "Elements/Painters/PCGDynMeshRandomValueByIslandPainter.h"
#include "Elements/Painters/PCGDynMeshSelectionPainterSwitch.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Elements/Selections/PCGDynMeshNormalSelectionFactory.h"
#include "Elements/Topology/PCGDynMeshExtrude.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "Tests/PCGUtilsDynMeshBuilderParity.h"

namespace PCGUtilsPainterBuilderTests
{
	using namespace PCGUtilsDynMeshBuilderParity;

	const UPCGUtilsDynMeshBuilderFactoryData* PainterTestStar()
	{
		return Cast<UPCGUtilsDynMeshBuilderFactoryData>(NewObject<UPCGStarBuilderSettings>()->CreateFactory(nullptr));
	}

	UPCGDynMeshNormalSelectionFactoryData* PainterTestFacingUp(bool bInvert = false)
	{
		UPCGDynMeshNormalSelectionFactoryData* Factory = NewObject<UPCGDynMeshNormalSelectionFactoryData>();
		Factory->ReferenceDirection = FVector::UpVector;
		Factory->Comparison.Domain = EPCGUtilsDynMeshAngularDomain::Scalar;
		Factory->Comparison.Comparison = EPCGUtilsDynMeshDistanceComparison::EqualOrGreater;
		Factory->Comparison.DotConstant = 0.9;
		Factory->bInvertSelection = bInvert;
		return Factory;
	}

	UPCGDynMeshAxisGradientPainterFactoryData* PainterTestGradient()
	{
		UPCGDynMeshAxisGradientPainterFactoryData* Gradient = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
		Gradient->Axis = FVector(0.3, 0.2, 1.0).GetSafeNormal();
		Gradient->StartDistance = -60.0f;
		Gradient->EndDistance = 80.0f;
		Gradient->CoordinateSpace = EPCGUtilsDynMeshPainterCoordinateSpace::World;
		return Gradient;
	}

	UPCGDynMeshPainterFromPointsFactoryData* PainterTestBrush()
	{
		UPCGDynMeshPainterFromPointsFactoryData* Brush = NewObject<UPCGDynMeshPainterFromPointsFactoryData>();
		Brush->Falloff = EPCGUtilsDynMeshPainterFalloff::Smooth;
		Brush->bClampValue = true;
		FPCGUtilsDynMeshPreparedPaintPoint& Point = Brush->Points.Emplace_GetRef();
		Point.bUseBoundsShape = false;
		Point.WorldTransform = FTransform(FVector(20.0, 10.0, 0.0));
		Point.OuterRadius = 120.0f;
		Point.Value = 1.0f;
		return Brush;
	}

	struct FPainterCase { const TCHAR* Name; TFunction<const UPCGUtilsDynMeshPainterFactoryData*()> Make; };

	/** Every Painter type that can be evaluated deferred, each with settings that give varied colours on a Star. */
	TArray<FPainterCase> DeferredPainterCases()
	{
		return {
			{ TEXT("Axis Gradient"), [] { return PainterTestGradient(); } },
			{ TEXT("Axis Gradient (bounds range, Min fit, centred)"), []
				{
					UPCGDynMeshAxisGradientPainterFactoryData* Gradient = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
					Gradient->OriginMode = EPCGUtilsAxisGradientOriginMode::BoundsRelative;
					Gradient->OriginAlignment = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>()->OriginAlignment;
					Gradient->Axis = FVector::UpVector;
					Gradient->bDistancesRelativeToBounds = true;
					Gradient->RangeFit = EPCGUtilsScaleToFit::Min;
					Gradient->RangeJustify = EPCGUtilsJustifyTo::Center;
					Gradient->StartDistance = 0.0f;
					Gradient->EndDistance = 1.0f;
					Gradient->CoordinateSpace = EPCGUtilsDynMeshPainterCoordinateSpace::World;
					return Gradient;
				} },
			{ TEXT("Axis Gradient (bounds range, Average fit, Max)"), []
				{
					UPCGDynMeshAxisGradientPainterFactoryData* Gradient = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
					Gradient->OriginMode = EPCGUtilsAxisGradientOriginMode::BoundsRelative;
					Gradient->OriginAlignment = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>()->OriginAlignment;
					Gradient->Axis = FVector(1.0, 0.0, 0.5).GetSafeNormal();
					Gradient->bDistancesRelativeToBounds = true;
					Gradient->RangeFit = EPCGUtilsScaleToFit::Avg;
					Gradient->RangeJustify = EPCGUtilsJustifyTo::Max;
					Gradient->StartDistance = -0.2f;
					Gradient->EndDistance = 0.8f;
					return Gradient;
				} },
			{ TEXT("Bounds Brush"), [] { return PainterTestBrush(); } },
			{ TEXT("Distance"), []
				{
					UPCGDynMeshDistancePainterFactoryData* Distance = NewObject<UPCGDynMeshDistancePainterFactoryData>();
					Distance->Points.Emplace_GetRef().Transform = FTransform(FVector(60.0, -30.0, 10.0));
					Distance->MaxRadius = 150.0;
					return Distance;
				} },
			{ TEXT("Random Value By Island"), []
				{
					UPCGDynMeshRandomValueByIslandPainterFactoryData* Random = NewObject<UPCGDynMeshRandomValueByIslandPainterFactoryData>();
					Random->Seed = 7;
					return Random;
				} },
			{ TEXT("Constant"), []
				{
					UPCGDynMeshConstantPainterFactoryData* Constant = NewObject<UPCGDynMeshConstantPainterFactoryData>();
					Constant->Value.Constant = 0.4f;
					return Constant;
				} },
			{ TEXT("Blur (of Axis Gradient)"), []
				{
					UPCGDynMeshBlurPainterFactoryData* Blur = NewObject<UPCGDynMeshBlurPainterFactoryData>();
					Blur->Source = PainterTestGradient();
					Blur->Radius.Constant = 30.0;
					return Blur;
				} },
			{ TEXT("Math (Gradient x Brush)"), []
				{
					UPCGDynMeshPainterMathFactoryData* Math = NewObject<UPCGDynMeshPainterMathFactoryData>();
					Math->Operation = EPCGUtilsDynMeshPainterMathOperation::Multiply;
					Math->A = PainterTestGradient();
					Math->B = PainterTestBrush();
					return Math;
				} },
			{ TEXT("Combine (R Gradient, G Brush)"), []
				{
					UPCGDynMeshCombinePaintersFactoryData* Combine = NewObject<UPCGDynMeshCombinePaintersFactoryData>();
					Combine->ChannelPainters.SetNum(4);
					Combine->ChannelPainters[0] = PainterTestGradient();
					Combine->ChannelPainters[1] = PainterTestBrush();
					return Combine;
				} },
			{ TEXT("Selection Painter Switch (facing up)"), []
				{
					UPCGDynMeshSelectionPainterSwitchFactoryData* Switch = NewObject<UPCGDynMeshSelectionPainterSwitchFactoryData>();
					Switch->Selector = PainterTestFacingUp();
					Switch->SelectedSource = EPCGUtilsPainterBranchSource::Painter;
					Switch->SelectedPainter = PainterTestGradient();
					Switch->UnselectedConstant = 0.2f;
					return Switch;
				} },
		};
	}

	FStep PaintStep(const UPCGUtilsDynMeshPainterFactoryData* Painter, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr,
		int32 ResultOfStep = INDEX_NONE, UPCGDynMeshPaintVertexColorSettings* Settings = nullptr)
	{
		FStep Step;
		Step.Settings = Settings ? Settings : NewObject<UPCGDynMeshPaintVertexColorSettings>();
		Step.Selector = Selector;
		Step.SelectorFromResultOfStep = ResultOfStep;
		FPCGTaggedData& PainterInput = Step.ExtraInputs.Emplace_GetRef();
		PainterInput.Data = Painter;
		PainterInput.Pin = TEXT("Painter");
		return Step;
	}

	FStep PlainStep(UPCGSettings* Settings, const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr)
	{
		FStep Step;
		Step.Settings = Settings;
		Step.Selector = Selector;
		return Step;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterBuilderParityTest, "PCGUtils.DynMesh.Painter.BuilderParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsPainterBuilderParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsPainterBuilderTests;
	struct FSeedSet { const TCHAR* Name; TArray<FTransform> Seeds; };
	const TArray<FSeedSet> SeedSets = {
		{ TEXT("one plain seed"), { FTransform::Identity } },
		{ TEXT("one moved and turned seed"), { FTransform(FRotator(10.0, 37.0, -5.0), FVector(300.0, -120.0, 40.0)) } },
		{ TEXT("three seeds"), DefaultSeeds() },
	};
	for (const FPainterCase& Case : DeferredPainterCases())
	{
		// Without a Selector; with one on the node; with an Extrude's gold Result Selector; after Realize Selection.
		struct FChain { const TCHAR* Name; TFunction<TArray<FStep>()> Make; };
		const TArray<FChain> Chains = {
			{ TEXT("whole mesh"), [&] { return TArray<FStep>{ PaintStep(Case.Make()) }; } },
			{ TEXT("Selector facing up"), [&] { return TArray<FStep>{ PaintStep(Case.Make(), PainterTestFacingUp()) }; } },
			{ TEXT("Result of Extrude [up]"), [&]
				{
					UPCGDynMeshExtrudeSettings* Extrude = NewObject<UPCGDynMeshExtrudeSettings>();
					Extrude->bOutputResultSelector = true;
					return TArray<FStep>{ PlainStep(Extrude, PainterTestFacingUp()), PaintStep(Case.Make(), nullptr, 0) };
				} },
			{ TEXT("after Realize Selection [up]"), [&]
				{
					return TArray<FStep>{ PlainStep(NewObject<UPCGBuildDynMeshSelectionSettings>(), PainterTestFacingUp()), PaintStep(Case.Make()) };
				} },
		};
		for (const FChain& Chain : Chains)
		{
			const TArray<FStep> Steps = Chain.Make();
			if (!TestNotNull(FString::Printf(TEXT("%s, %s: Paint Vertex Color emits a Builder"), Case.Name, Chain.Name),
				BuildChain(PainterTestStar(), Steps)))
			{
				continue;
			}
			for (const FSeedSet& Seeds : SeedSets)
			{
				FOptions Options;
				Options.SeedTransforms = Seeds.Seeds;
				Options.bCompareVertexColors = true;
				const FReport Report = Run(PainterTestStar(), Steps, Options);
				TestFalse(FString::Printf(TEXT("%s, %s, %s: produced a mesh"), Case.Name, Chain.Name, Seeds.Name), Report.BothEmpty());
				TestTrue(FString::Printf(TEXT("%s, %s, %s: painted Builder = painted realised mesh (%s)"), Case.Name, Chain.Name, Seeds.Name,
					*Report.Summary()), Report.Matches());
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterBuilderPaintsTest, "PCGUtils.DynMesh.Painter.BuilderPaintsColours",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsPainterBuilderPaintsTest::RunTest(const FString&)
{
	// The parity test would pass if neither run painted. Realise a painted Builder and require varied colours.
	using namespace PCGUtilsPainterBuilderTests;
	const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(PainterTestStar(), { PaintStep(PainterTestGradient()) });
	if (!TestNotNull(TEXT("Paint Vertex Color emits a Builder"), Chain)) { return false; }
	FPCGContext Context;
	FPCGTaggedData& Seeds = Context.InputData.TaggedData.Emplace_GetRef();
	UPCGPointArrayData* SeedPoints = NewObject<UPCGPointArrayData>();
	SeedPoints->SetNumPoints(1);
	SeedPoints->SetBoundsMin(FVector(-50.0));
	SeedPoints->SetBoundsMax(FVector(50.0));
	Seeds.Data = SeedPoints;
	Seeds.Pin = PCGDynMeshRealizeBuildersConstants::SeedsPin;
	FPCGTaggedData& BuilderInput = Context.InputData.TaggedData.Emplace_GetRef();
	BuilderInput.Pin = PCGUtilsDynMeshBuilderFactoryConstants::BuildersInputPin;
	BuilderInput.Data = Chain;
	PCGUtilsDynMeshBuilderRealization::Realize(&Context, false, EPCGUtilsDynMeshBuilderOutputMode::PerSeed, FText::FromString(TEXT("Painter test")));
	const UPCGDynamicMeshData* Mesh = Context.OutputData.TaggedData.IsEmpty() ? nullptr : Cast<UPCGDynamicMeshData>(Context.OutputData.TaggedData[0].Data);
	const UE::Geometry::FDynamicMesh3* Geometry = Mesh && Mesh->GetDynamicMesh() ? Mesh->GetDynamicMesh()->GetMeshPtr() : nullptr;
	if (!TestNotNull(TEXT("The painted Builder realises"), Geometry)) { return false; }
	if (!TestTrue(TEXT("The realised mesh has a colour overlay"), Geometry->HasAttributes() && Geometry->Attributes()->HasPrimaryColors())) { return false; }
	const UE::Geometry::FDynamicMeshColorOverlay* Colors = Geometry->Attributes()->PrimaryColors();
	float Min = TNumericLimits<float>::Max(), Max = TNumericLimits<float>::Lowest();
	for (const int32 Element : Colors->ElementIndicesItr())
	{
		Min = FMath::Min(Min, Colors->GetElement(Element).X);
		Max = FMath::Max(Max, Colors->GetElement(Element).X);
	}
	TestTrue(FString::Printf(TEXT("The gradient varies across the realised mesh (red %.3f to %.3f)"), Min, Max), Max - Min > 0.1f);
	return true;
}

/** The refusals log on the graph (Error with an execution source, Verbose without); the reasons are checked directly. */
class FPCGUtilsPainterBuilderRefusalTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsPainterBuilderRefusalTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogErrors() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterBuilderRefusalTest, FPCGUtilsPainterBuilderRefusalTestBase,
	"PCGUtils.DynMesh.Painter.BuilderRefusals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsPainterBuilderRefusalTest::RunTest(const FString&)
{
	using namespace PCGUtilsPainterBuilderTests;
	struct FRefusal { const TCHAR* Name; const TCHAR* Expected; TFunction<FStep()> Make; };
	const TArray<FRefusal> Refusals = {
		{ TEXT("Constant Value from @Data"), TEXT("Painter | Constant reads its Value from the mesh's @Data"), []
			{
				UPCGDynMeshConstantPainterFactoryData* Constant = NewObject<UPCGDynMeshConstantPainterFactoryData>();
				Constant->Value.Input = EPCGUtilsInputValueType::Attribute;
				return PaintStep(Constant);
			} },
		{ TEXT("Blur Radius from @Data, inside Math"), TEXT("Painter | Blur reads its Radius from the mesh's @Data"), []
			{
				UPCGDynMeshBlurPainterFactoryData* Blur = NewObject<UPCGDynMeshBlurPainterFactoryData>();
				Blur->Source = PainterTestGradient();
				Blur->Radius.Input = EPCGUtilsInputValueType::Attribute;
				UPCGDynMeshPainterMathFactoryData* Math = NewObject<UPCGDynMeshPainterMathFactoryData>();
				Math->A = PainterTestBrush();
				Math->B = Blur;
				return PaintStep(Math);
			} },
		{ TEXT("By Vertex ID"), TEXT("Painter | By Vertex ID pairs each point dataset"), []
			{
				return PaintStep(NewObject<UPCGDynMeshPointsToPainterFactoryData>());
			} },
		{ TEXT("Paint LODs From Highest Detail"), TEXT("Paint LODs From Highest Detail is on"), []
			{
				UPCGDynMeshPaintVertexColorSettings* Settings = NewObject<UPCGDynMeshPaintVertexColorSettings>();
				Settings->bPaintLODsFromHighest = true;
				return PaintStep(PainterTestGradient(), nullptr, INDEX_NONE, Settings);
			} },
	};
	for (const FRefusal& Refusal : Refusals)
	{
		// The graph error is only Verbose without a PCG component, so the reason is read where the node gets it.
		const FStep Step = Refusal.Make();
		const UPCGDynMeshPaintVertexColorSettings* Paint = CastChecked<UPCGDynMeshPaintVertexColorSettings>(Step.Settings);
		const UPCGUtilsDynMeshPainterFactoryData* Painter = Cast<UPCGUtilsDynMeshPainterFactoryData>(Step.ExtraInputs[0].Data);
		FText Reason = Paint->GetBuilderInputRejectionReason();
		if (Reason.IsEmpty() && Painter) { Painter->CanEvaluateDeferred(Reason); }
		TestTrue(FString::Printf(TEXT("%s: the reason names the exact cause (\"%s\")"), Refusal.Name, *Reason.ToString()),
			Reason.ToString().Contains(Refusal.Expected));
		TestNull(FString::Printf(TEXT("%s: the Builder is refused"), Refusal.Name), BuildChain(PainterTestStar(), { Step }));
	}
	// The Painters that work deferred all say so.
	for (const FPainterCase& Case : DeferredPainterCases())
	{
		FText Reason;
		TestTrue(FString::Printf(TEXT("%s can be evaluated in a Builder"), Case.Name), Case.Make()->CanEvaluateDeferred(Reason));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPainterBuilderCrcTest, "PCGUtils.DynMesh.Painter.BuilderCacheIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsPainterBuilderCrcTest::RunTest(const FString&)
{
	// A changed Painter or Selector node emits a fresh object (factories cache their CRC), so each build duplicates them.
	using namespace PCGUtilsPainterBuilderTests;
	UPCGDynMeshAxisGradientPainterFactoryData* Gradient = PainterTestGradient();
	UPCGDynMeshNormalSelectionFactoryData* Selector = PainterTestFacingUp();
	UPCGDynMeshPaintVertexColorSettings* Paint = NewObject<UPCGDynMeshPaintVertexColorSettings>();
	auto Build = [&]() -> uint32
	{
		const UPCGUtilsDynMeshBuilderFactoryData* Chain = BuildChain(PainterTestStar(), { PaintStep(
			DuplicateObject(Gradient, GetTransientPackage()), DuplicateObject(Selector, GetTransientPackage()), INDEX_NONE, Paint) });
		return Chain ? Chain->GetOrComputeCrc(true).GetValue() : 0u;
	};
	const uint32 Base = Build();
	TestNotEqual(TEXT("The painted chain builds"), Base, 0u);
	TestEqual(TEXT("An unchanged rebuild has the same full CRC"), Build(), Base);
	struct FChange { const TCHAR* What; TFunction<void()> Apply; TFunction<void()> Undo; };
	const FChange Changes[] = {
		{ TEXT("Painter end distance"), [&] { Gradient->EndDistance = 50.0f; }, [&] { Gradient->EndDistance = 80.0f; } },
		{ TEXT("Painter axis"), [&] { Gradient->Axis = FVector::ForwardVector; }, [&] { Gradient->Axis = FVector(0.3, 0.2, 1.0).GetSafeNormal(); } },
		{ TEXT("Painter invert"), [&] { Gradient->bInvert = true; }, [&] { Gradient->bInvert = false; } },
		{ TEXT("Paint write channels"), [&] { Paint->WriteChannels.bRed = !Paint->WriteChannels.bRed; }, [&] { Paint->WriteChannels.bRed = !Paint->WriteChannels.bRed; } },
		{ TEXT("Paint base colour mode"), [&] { Paint->BaseColorMode = EPCGUtilsDynMeshPainterBaseColorMode::Constant; }, [&] { Paint->BaseColorMode = EPCGUtilsDynMeshPainterBaseColorMode::Existing; } },
		{ TEXT("Selector threshold"), [&] { Selector->Comparison.DotConstant = 0.5; }, [&] { Selector->Comparison.DotConstant = 0.9; } },
		{ TEXT("Selector invert"), [&] { Selector->bInvertSelection = true; }, [&] { Selector->bInvertSelection = false; } },
	};
	for (const FChange& Change : Changes)
	{
		Change.Apply();
		TestNotEqual(FString::Printf(TEXT("Changing %s changes the painted chain's full CRC"), Change.What), Build(), Base);
		Change.Undo();
	}
	TestEqual(TEXT("Back to the original settings: the original full CRC"), Build(), Base);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#endif // WITH_AUTOMATION_TESTS
