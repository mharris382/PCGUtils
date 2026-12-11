// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "PCGUtilsCurveControlsTestTypes.h"
#include "Details/PCGUtilsCurveControls.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Painters/PCGDynMeshAxisGradientPainter.h"
#include "Elements/Painters/PCGDynMeshBlurPainter.h"
#include "Elements/Painters/PCGDynMeshDistancePainter.h"
#include "Elements/Painters/PCGDynMeshPainterFromPoints.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"

namespace PCGUtilsCurveControlsTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FPCGUtilsCurveControlsResolved Resolved(EPCGUtilsFalloff Falloff, float Exponent = 2.0f, float Steepness = 4.0f)
	{
		FPCGUtilsCurveControls Controls(Falloff);
		Controls.Exponent = Exponent;
		Controls.Steepness = Steepness;
		FPCGUtilsCurveControlsResolved Out;
		FText Error;
		Controls.Resolve(Out, Error);
		return Out;
	}

	template <typename THolder>
	TArray<uint8> SaveHolder(THolder& Holder)
	{
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		FStructuredArchiveFromArchive Adapter(Writer);
		THolder::StaticStruct()->SerializeItem(Adapter.GetSlot(), &Holder, nullptr);
		return Bytes;
	}

	template <typename THolder>
	void LoadHolder(const TArray<uint8>& Bytes, THolder& Holder)
	{
		FObjectReader Reader(Bytes);
		FStructuredArchiveFromArchive Adapter(Reader);
		THolder::StaticStruct()->SerializeItem(Adapter.GetSlot(), &Holder, nullptr);
	}

	// --- The formulas as they were before 2026-12-10, verbatim. ---

	/** Distance painter, Alpha for T already clamped to 0..1. */
	double OldDistanceAlpha(EPCGUtilsFalloff Falloff, double T, float Exponent, float Steepness, const FRichCurve* Curve)
	{
		switch (Falloff)
		{
		case EPCGUtilsFalloff::Smooth: return FMath::SmoothStep(0.0, 1.0, T);
		case EPCGUtilsFalloff::Power: return FMath::Pow(T, static_cast<double>(FMath::Max(Exponent, UE_KINDA_SMALL_NUMBER)));
		case EPCGUtilsFalloff::Exponential:
		{
			const double K = Steepness;
			return FMath::Abs(K) < 1e-4 ? T : (1.0 - FMath::Exp(-K * T)) / (1.0 - FMath::Exp(-K));
		}
		case EPCGUtilsFalloff::Curve: return Curve ? Curve->Eval(static_cast<float>(T)) : T;
		case EPCGUtilsFalloff::Linear:
		default: return T;
		}
	}

	/** Bounds Brush, the weight before the per-point power; FD already clamped to 0..1. */
	float OldBrushWeight(EPCGUtilsFalloff Falloff, float FD)
	{
		switch (Falloff)
		{
		case EPCGUtilsFalloff::Hard: return 1.0f;
		case EPCGUtilsFalloff::Linear: return 1.0f - FD;
		case EPCGUtilsFalloff::Smooth:
		default: return 1.0f - FMath::SmoothStep(0.0f, 1.0f, FD);
		}
	}

	/** Blur, a neighbour's weight from its squared distance fraction (Uniform is now Hard). */
	double OldBlurWeight(EPCGUtilsFalloff Falloff, double TSq)
	{
		switch (Falloff)
		{
		case EPCGUtilsFalloff::Hard: return 1.0;
		case EPCGUtilsFalloff::Linear: return FMath::Max(0.0, 1.0 - FMath::Sqrt(TSq));
		case EPCGUtilsFalloff::Gaussian:
		default: return FMath::Exp(-4.5 * TSq);
		}
	}

	/** An axis-aligned box mesh: just its 8 corners. */
	UE::Geometry::FDynamicMesh3 BoxCorners(const FBox& Box)
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Mesh.AppendVertex(FVector3d(Corner & 1 ? Box.Max.X : Box.Min.X, Corner & 2 ? Box.Max.Y : Box.Min.Y, Corner & 4 ? Box.Max.Z : Box.Min.Z));
		}
		return Mesh;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCurveControlsEvaluateTest, "PCGUtils.CurveControls.Evaluate", PCGUtilsCurveControlsTests::Flags)
bool FPCGUtilsCurveControlsEvaluateTest::RunTest(const FString&)
{
	using namespace PCGUtilsCurveControlsTests;
	// Hand-computed at T = 0.25.
	TestEqual(TEXT("Hard below 1 is 0"), Resolved(EPCGUtilsFalloff::Hard).Evaluate(0.25), 0.0, 1e-12);
	TestEqual(TEXT("Hard at 0.999 is 0"), Resolved(EPCGUtilsFalloff::Hard).Evaluate(0.999), 0.0, 1e-12);
	TestEqual(TEXT("Hard at 1 is 1"), Resolved(EPCGUtilsFalloff::Hard).Evaluate(1.0), 1.0, 1e-12);
	TestEqual(TEXT("Linear 0.25"), Resolved(EPCGUtilsFalloff::Linear).Evaluate(0.25), 0.25, 1e-12);
	TestEqual(TEXT("Smooth 0.25 = 3t^2 - 2t^3 = 0.15625"), Resolved(EPCGUtilsFalloff::Smooth).Evaluate(0.25), 0.15625, 1e-12);
	TestEqual(TEXT("Power 2 at 0.25 = 0.0625"), Resolved(EPCGUtilsFalloff::Power, 2.0f).Evaluate(0.25), 0.0625, 1e-12);
	TestEqual(TEXT("Power 0.5 at 0.25 = 0.5"), Resolved(EPCGUtilsFalloff::Power, 0.5f).Evaluate(0.25), 0.5, 1e-7);
	TestEqual(TEXT("Exponential 4 at 0.25 = (1-e^-1)/(1-e^-4)"), Resolved(EPCGUtilsFalloff::Exponential, 2.0f, 4.0f).Evaluate(0.25), 0.6439142598879724, 1e-12);
	TestEqual(TEXT("Exponential 0 is Linear"), Resolved(EPCGUtilsFalloff::Exponential, 2.0f, 0.0f).Evaluate(0.25), 0.25, 1e-12);
	TestEqual(TEXT("Gaussian 0.25 = 1 - e^-0.28125"), Resolved(EPCGUtilsFalloff::Gaussian).Evaluate(0.25), 0.24516039801099265, 1e-12);
	TestEqual(TEXT("Gaussian at 1 = 1 - e^-4.5"), Resolved(EPCGUtilsFalloff::Gaussian).Evaluate(1.0), 0.9888910034617577, 1e-12);
	TestEqual(TEXT("Gaussian complement at 0.5 is the blur bell e^-1.125"), Resolved(EPCGUtilsFalloff::Gaussian).EvaluateComplement(0.5), FMath::Exp(-1.125), 1e-12);

	// Endpoints and clamping for the monotone shapes.
	for (const EPCGUtilsFalloff Falloff : { EPCGUtilsFalloff::Hard, EPCGUtilsFalloff::Linear, EPCGUtilsFalloff::Smooth, EPCGUtilsFalloff::Power, EPCGUtilsFalloff::Exponential })
	{
		const FString Name = StaticEnum<EPCGUtilsFalloff>()->GetNameStringByValue(static_cast<int64>(Falloff));
		const FPCGUtilsCurveControlsResolved R = Resolved(Falloff);
		TestEqual(*FString::Printf(TEXT("%s(0) = 0"), *Name), R.Evaluate(0.0), 0.0, 1e-12);
		TestEqual(*FString::Printf(TEXT("%s(1) = 1"), *Name), R.Evaluate(1.0), 1.0, 1e-12);
		TestEqual(*FString::Printf(TEXT("%s clamps below 0"), *Name), R.Evaluate(-3.0), 0.0, 1e-12);
		TestEqual(*FString::Printf(TEXT("%s clamps above 1"), *Name), R.Evaluate(7.0), 1.0, 1e-12);
	}

	// Curve: a local linear curve from (0,0) to (1,0.5).
	FPCGUtilsCurveControls Controls(EPCGUtilsFalloff::Curve);
	FRichCurve& Rich = *Controls.Curve.LocalCurve.GetRichCurve();
	Rich.Reset();
	Rich.SetKeyInterpMode(Rich.AddKey(0.0f, 0.0f), RCIM_Linear);
	Rich.SetKeyInterpMode(Rich.AddKey(1.0f, 0.5f), RCIM_Linear);
	TestEqual(TEXT("Curve reads the local curve at 0.25"), Controls.Evaluate(0.25), 0.125, 1e-6);
	FPCGUtilsCurveControlsResolved R;
	FText Error;
	TestTrue(TEXT("Curve resolves"), Controls.Resolve(R, Error));
	TestEqual(TEXT("Resolved curve matches"), R.Evaluate(0.25), 0.125, 1e-6);

	// The default Curve Controls (Linear) carry a (0,0)-(1,1) curve, so switching to Curve starts as the identity.
	FPCGUtilsCurveControls Default;
	TestEqual(TEXT("Default falloff is Linear"), Default.Falloff, EPCGUtilsFalloff::Linear);
	Default.Falloff = EPCGUtilsFalloff::Curve;
	TestEqual(TEXT("Default curve at 0"), Default.Evaluate(0.0), 0.0, 1e-6);
	TestEqual(TEXT("Default curve at 1"), Default.Evaluate(1.0), 1.0, 1e-6);

	// Validation names the failed invariant.
	FPCGUtilsCurveControls BadPower(EPCGUtilsFalloff::Power);
	BadPower.Exponent = 0.0f;
	TestFalse(TEXT("Exponent 0 fails Power"), BadPower.Resolve(R, Error));
	TestTrue(TEXT("The error names Exponent"), Error.ToString().Contains(TEXT("Exponent is 0")));
	FPCGUtilsCurveControls EmptyCurve(EPCGUtilsFalloff::Curve);
	EmptyCurve.Curve.LocalCurve.GetRichCurve()->Reset();
	TestFalse(TEXT("An empty local curve fails Curve"), EmptyCurve.Resolve(R, Error));
	TestFalse(TEXT("The empty-curve error is not empty"), Error.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCurveControlsParityTest, "PCGUtils.CurveControls.Parity", PCGUtilsCurveControlsTests::Flags)
bool FPCGUtilsCurveControlsParityTest::RunTest(const FString&)
{
	using namespace PCGUtilsCurveControlsTests;

	// Distance painter: every former falloff, bit for bit.
	FRichCurve Curve;
	Curve.AddKey(0.0f, 0.0f);
	Curve.AddKey(0.4f, 0.8f);
	Curve.AddKey(1.0f, 0.3f);
	for (const EPCGUtilsFalloff Falloff : { EPCGUtilsFalloff::Linear, EPCGUtilsFalloff::Smooth, EPCGUtilsFalloff::Power, EPCGUtilsFalloff::Exponential, EPCGUtilsFalloff::Curve })
	{
		for (const float Exponent : { 0.0f, 0.5f, 2.0f, 3.7f })
		{
			for (const float Steepness : { -3.0f, 0.0f, 0.00005f, 4.0f, 9.0f })
			{
				FPCGUtilsCurveControlsResolved R = Resolved(Falloff, FMath::Max(Exponent, 0.0001f), Steepness);
				R.Exponent = Exponent; // The old node clamped a non-positive exponent instead of failing.
				R.Curve = Curve;
				int32 Mismatches = 0;
				for (int32 Step = 0; Step <= 200; ++Step)
				{
					const double T = Step / 200.0;
					Mismatches += R.Evaluate(T) != OldDistanceAlpha(Falloff, T, Exponent, Steepness, &Curve) ? 1 : 0;
				}
				TestEqual(*FString::Printf(TEXT("Distance %s (exponent %g, steepness %g) matches bit for bit"),
					*StaticEnum<EPCGUtilsFalloff>()->GetNameStringByValue(static_cast<int64>(Falloff)), Exponent, Steepness), Mismatches, 0);
			}
		}
	}

	// Bounds Brush: Hard, Linear and Smooth weights, then the per-point power, in float as the brush computes them.
	for (const EPCGUtilsFalloff Falloff : { EPCGUtilsFalloff::Hard, EPCGUtilsFalloff::Linear, EPCGUtilsFalloff::Smooth })
	{
		const FPCGUtilsCurveControlsResolved R = Resolved(Falloff);
		int32 Mismatches = 0;
		for (const float Power : { 0.5f, 1.0f, 2.0f })
		{
			for (int32 Step = 0; Step <= 200; ++Step)
			{
				const float FD = Step / 200.0f;
				const float Old = Falloff == EPCGUtilsFalloff::Hard ? 1.0f : FMath::Pow(FMath::Clamp(OldBrushWeight(Falloff, FD), 0.0f, 1.0f), Power);
				const float New = Falloff == EPCGUtilsFalloff::Hard ? 1.0f : FMath::Pow(FMath::Clamp(R.EvaluateComplement(FD), 0.0f, 1.0f), Power);
				Mismatches += Old != New ? 1 : 0;
			}
		}
		TestEqual(*FString::Printf(TEXT("Bounds Brush %s matches bit for bit"),
			*StaticEnum<EPCGUtilsFalloff>()->GetNameStringByValue(static_cast<int64>(Falloff))), Mismatches, 0);
	}

	// Blur: Hard (was Uniform) and Linear are exact; Gaussian now squares sqrt(TSq), within 1e-12.
	for (const EPCGUtilsFalloff Falloff : { EPCGUtilsFalloff::Hard, EPCGUtilsFalloff::Linear, EPCGUtilsFalloff::Gaussian })
	{
		const FPCGUtilsCurveControlsResolved R = Resolved(Falloff);
		double Worst = 0.0;
		for (int32 Step = 0; Step <= 400; ++Step)
		{
			const double TSq = Step / 400.0;
			const double New = Falloff == EPCGUtilsFalloff::Hard ? 1.0 : R.EvaluateComplement(FMath::Sqrt(TSq));
			Worst = FMath::Max(Worst, FMath::Abs(New - OldBlurWeight(Falloff, TSq)));
		}
		const double Tolerance = Falloff == EPCGUtilsFalloff::Gaussian ? 1e-12 : 0.0;
		TestTrue(*FString::Printf(TEXT("Blur %s within %g (worst %g)"),
			*StaticEnum<EPCGUtilsFalloff>()->GetNameStringByValue(static_cast<int64>(Falloff)), Tolerance, Worst), Worst <= Tolerance);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCurveControlsMigrationTest, "PCGUtils.CurveControls.Migration", PCGUtilsCurveControlsTests::Flags)
bool FPCGUtilsCurveControlsMigrationTest::RunTest(const FString&)
{
	using namespace PCGUtilsCurveControlsTests;

	// An old falloff enum, saved under the name Falloff, loads as the matching Curve Controls value.
	const TPair<EPCGUtilsCurveControlsTestLegacyFalloff, EPCGUtilsFalloff> Cases[] = {
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Hard, EPCGUtilsFalloff::Hard },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Uniform, EPCGUtilsFalloff::Hard },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Linear, EPCGUtilsFalloff::Linear },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Smooth, EPCGUtilsFalloff::Smooth },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Power, EPCGUtilsFalloff::Power },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Exponential, EPCGUtilsFalloff::Exponential },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Gaussian, EPCGUtilsFalloff::Gaussian },
		{ EPCGUtilsCurveControlsTestLegacyFalloff::Curve, EPCGUtilsFalloff::Curve },
	};
	for (const TPair<EPCGUtilsCurveControlsTestLegacyFalloff, EPCGUtilsFalloff>& Case : Cases)
	{
		FPCGUtilsCurveControlsTestLegacyEnumHolder Legacy;
		Legacy.Falloff = Case.Key;
		const TArray<uint8> Bytes = SaveHolder(Legacy);
		FPCGUtilsCurveControlsTestCurrentHolder Loaded;
		Loaded.Falloff.Falloff = EPCGUtilsFalloff::Gaussian == Case.Value ? EPCGUtilsFalloff::Linear : EPCGUtilsFalloff::Gaussian;
		LoadHolder(Bytes, Loaded);
		TestEqual(*FString::Printf(TEXT("Old %s loads as %s"),
			*StaticEnum<EPCGUtilsCurveControlsTestLegacyFalloff>()->GetNameStringByValue(static_cast<int64>(Case.Key)),
			*StaticEnum<EPCGUtilsFalloff>()->GetNameStringByValue(static_cast<int64>(Case.Value))), Loaded.Falloff.Falloff, Case.Value);
	}

	// The Axis Gradient's old curve asset: set loads as Falloff Curve reading that asset; unset keeps Linear.
	UCurveFloat* Asset = NewObject<UCurveFloat>(GetTransientPackage());
	Asset->FloatCurve.AddKey(0.0f, 1.0f);
	Asset->FloatCurve.AddKey(1.0f, 0.0f);
	{
		FPCGUtilsCurveControlsTestLegacyCurveHolder Legacy;
		Legacy.Curve = Asset;
		const TArray<uint8> Bytes = SaveHolder(Legacy);
		FPCGUtilsCurveControlsTestCurrentHolder Loaded;
		LoadHolder(Bytes, Loaded);
		TestEqual(TEXT("A set curve asset selects Curve"), Loaded.Curve.Falloff, EPCGUtilsFalloff::Curve);
		TestFalse(TEXT("A set curve asset reads the asset, not a local curve"), Loaded.Curve.Curve.bUseLocalCurve);
		TestTrue(TEXT("The asset is kept"), Loaded.Curve.Curve.CurveAsset.Get() == Asset);
		TestEqual(TEXT("The loaded remap reads the asset"), Loaded.Curve.Evaluate(0.25), 0.75, 1e-5);
	}
	{
		FPCGUtilsCurveControlsTestLegacyCurveHolder Legacy;
		const TArray<uint8> Bytes = SaveHolder(Legacy);
		FPCGUtilsCurveControlsTestCurrentHolder Loaded;
		LoadHolder(Bytes, Loaded);
		TestEqual(TEXT("No curve asset stays Linear"), Loaded.Curve.Falloff, EPCGUtilsFalloff::Linear);
	}

	// A current struct round-trips unchanged.
	{
		FPCGUtilsCurveControlsTestCurrentHolder Saved;
		Saved.Falloff = FPCGUtilsCurveControls(EPCGUtilsFalloff::Exponential);
		Saved.Falloff.Steepness = 7.5f;
		const TArray<uint8> Bytes = SaveHolder(Saved);
		FPCGUtilsCurveControlsTestCurrentHolder Loaded;
		LoadHolder(Bytes, Loaded);
		TestEqual(TEXT("Round trip keeps Falloff"), Loaded.Falloff.Falloff, EPCGUtilsFalloff::Exponential);
		TestEqual(TEXT("Round trip keeps Steepness"), Loaded.Falloff.Steepness, 7.5f);
	}

#if WITH_EDITORONLY_DATA
	// The Distance painter's old sibling properties move into Falloff.
	{
		UPCGDynMeshDistancePainterProviderSettings* Settings = NewObject<UPCGDynMeshDistancePainterProviderSettings>();
		Settings->Exponent_DEPRECATED = 3.5f;
		Settings->Steepness_DEPRECATED = -2.0f;
		FRichCurve& Old = *Settings->FalloffCurve_DEPRECATED.GetRichCurve();
		Old.Reset();
		Old.AddKey(0.0f, 0.2f);
		Old.AddKey(1.0f, 0.9f);
		Settings->MigrateLegacyFalloffProperties();
		TestEqual(TEXT("Exponent moves into Falloff"), Settings->Falloff.Exponent, 3.5f);
		TestEqual(TEXT("Steepness moves into Falloff"), Settings->Falloff.Steepness, -2.0f);
		TestTrue(TEXT("The falloff curve moves into Falloff as a local curve"), Settings->Falloff.Curve.bUseLocalCurve);
		TestEqual(TEXT("The falloff curve keeps its keys"), Settings->Falloff.Curve.LocalCurve.GetRichCurveConst()->GetNumKeys(), 2);
		TestEqual(TEXT("The falloff curve evaluates as before"),
			Settings->Falloff.Curve.LocalCurve.GetRichCurveConst()->Eval(1.0f), 0.9f, 1e-6f);
	}
#endif

	// Every removed enum redirects to its replacement.
	const TPair<const TCHAR*, const TCHAR*> Redirects[] = {
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterDistanceFalloff"), TEXT("/Script/PCGUtilsCore.EPCGUtilsFalloff") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsDynMeshPainterFalloff"), TEXT("/Script/PCGUtilsCore.EPCGUtilsFalloff") },
		{ TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshPainterFalloff"), TEXT("/Script/PCGUtilsCore.EPCGUtilsFalloff") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterBlurFalloff"), TEXT("/Script/PCGUtilsCore.EPCGUtilsFalloff") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterDistanceShape"), TEXT("/Script/PCGUtilsCore.EPCGUtilsDistanceShape") },
		{ TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshTargetDistanceMode"), TEXT("/Script/PCGUtilsCore.EPCGUtilsDistanceShape") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterDistanceMetric"), TEXT("/Script/PCGUtilsCore.EPCGUtilsDistanceMetric") },
		{ TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshDistanceMetric"), TEXT("/Script/PCGUtilsCore.EPCGUtilsDistanceMetric") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterDistanceBlend"), TEXT("/Script/PCGUtilsCore.EPCGUtilsBlendOperator") },
		{ TEXT("/Script/PCGUtilsPainter.EPCGUtilsDynMeshPainterPointReduction"), TEXT("/Script/PCGUtilsCore.EPCGUtilsBlendOperator") },
		{ TEXT("/Script/PCGUtilsDynMesh.EPCGUtilsDynMeshPainterPointReduction"), TEXT("/Script/PCGUtilsCore.EPCGUtilsBlendOperator") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Redirect : Redirects)
	{
		TestEqual(*FString::Printf(TEXT("%s redirects"), Redirect.Key),
			FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Enum, FCoreRedirectObjectName(Redirect.Key)).ToString(), FString(Redirect.Value));
	}
	const TMap<FString, FString>* BlurValues = FCoreRedirects::GetValueRedirects(ECoreRedirectFlags::Type_Enum,
		FCoreRedirectObjectName(TEXT("/Script/PCGUtilsPainter.EPCGUtilsPainterBlurFalloff")));
	if (TestNotNull(TEXT("The Blur falloff enum has value redirects"), BlurValues))
	{
		const FString* Uniform = BlurValues->Find(TEXT("Uniform"));
		TestTrue(TEXT("Blur Uniform redirects to Hard"), Uniform && *Uniform == TEXT("Hard"));
	}

	// Every former value name of the replaced enums exists in its replacement (values load by name).
	for (const TCHAR* Name : { TEXT("Hard"), TEXT("Linear"), TEXT("Smooth"), TEXT("Power"), TEXT("Exponential"), TEXT("Gaussian"), TEXT("Curve") })
	{
		TestTrue(*FString::Printf(TEXT("EPCGUtilsFalloff has %s"), Name), StaticEnum<EPCGUtilsFalloff>()->GetIndexByNameString(Name) != INDEX_NONE);
	}
	for (const TCHAR* Name : { TEXT("Center"), TEXT("SphereBounds"), TEXT("BoxBounds") })
	{
		TestTrue(*FString::Printf(TEXT("EPCGUtilsDistanceShape has %s"), Name), StaticEnum<EPCGUtilsDistanceShape>()->GetIndexByNameString(Name) != INDEX_NONE);
	}
	for (const TCHAR* Name : { TEXT("Euclidean"), TEXT("Manhattan"), TEXT("Chebyshev") })
	{
		TestTrue(*FString::Printf(TEXT("EPCGUtilsDistanceMetric has %s"), Name), StaticEnum<EPCGUtilsDistanceMetric>()->GetIndexByNameString(Name) != INDEX_NONE);
	}
	for (const TCHAR* Name : { TEXT("Nearest"), TEXT("Max"), TEXT("Min"), TEXT("Average"), TEXT("Add"), TEXT("Multiply") })
	{
		TestTrue(*FString::Printf(TEXT("EPCGUtilsBlendOperator has %s"), Name), StaticEnum<EPCGUtilsBlendOperator>()->GetIndexByNameString(Name) != INDEX_NONE);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsCurveControlsOverridePinsTest, "PCGUtils.CurveControls.OverridePins", PCGUtilsCurveControlsTests::Flags)
bool FPCGUtilsCurveControlsOverridePinsTest::RunTest(const FString&)
{
	auto Check = [this](const UPCGSettings* Settings, const TCHAR* Node)
	{
		TSet<FString> Labels;
		for (const FPCGSettingsOverridableParam& Param : Settings->OverridableParams()) { Labels.Add(Param.Label.ToString()); }
		for (const TCHAR* Expected : { TEXT("Falloff"), TEXT("Exponent"), TEXT("Steepness"), TEXT("Curve") })
		{
			TestTrue(*FString::Printf(TEXT("%s has the %s override pin"), Node, Expected), Labels.Contains(Expected));
		}
		TestFalse(*FString::Printf(TEXT("%s has no bare CurveAsset pin"), Node), Labels.Contains(TEXT("CurveAsset")));
	};
	Check(NewObject<UPCGDynMeshDistancePainterProviderSettings>(), TEXT("Distance"));
	Check(NewObject<UPCGDynMeshPainterFromPointsProviderSettings>(), TEXT("Bounds Brush"));
	Check(NewObject<UPCGDynMeshBlurPainterProviderSettings>(), TEXT("Blur"));
	Check(NewObject<UPCGDynMeshAxisGradientPainterProviderSettings>(), TEXT("Axis Gradient"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsGradientShapesTest, "PCGUtils.DynMesh.Painter.AxisGradient.Shapes", PCGUtilsCurveControlsTests::Flags)
bool FPCGUtilsGradientShapesTest::RunTest(const FString&)
{
	using namespace PCGUtilsCurveControlsTests;
	// A 200 x 100 x 80 box, off the local origin.
	const FBox Box(FVector(100, -50, 20), FVector(300, 50, 100));
	const UE::Geometry::FDynamicMesh3 Mesh = BoxCorners(Box);

	UPCGDynMeshAxisGradientPainterFactoryData* Gradient = NewObject<UPCGDynMeshAxisGradientPainterFactoryData>();
	auto Evaluate = [&](const FVector& Local)
	{
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, FTransform::Identity);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Gradient->CreateOperation(nullptr);
		if (!Operation || !Operation->Initialize(Context) || !Operation->Prepare(Context))
		{
			AddError(TEXT("The gradient did not initialize and prepare"));
			return -1.0f;
		}
		FPCGUtilsDynMeshPainterSample Sample;
		Sample.LocalPosition = Local;
		Sample.WorldPosition = Local;
		return Operation->Evaluate(Sample).Scalar;
	};

	// Radial, absolute: 0 within Inner Radius 10 of (200,0,60), 1 from Radius 50, linear between; Axis ignored.
	Gradient->Shape = EPCGUtilsGradientShape::Radial;
	Gradient->Origin = FVector(200, 0, 60);
	Gradient->Axis = FVector::ZeroVector;
	Gradient->InnerRadius = 10.0f;
	Gradient->Radius = 50.0f;
	TestEqual(TEXT("Radial: inside Inner Radius is 0"), Evaluate(FVector(205, 0, 60)), 0.0f, 1e-5f);
	TestEqual(TEXT("Radial: half way along any direction is 0.5"), Evaluate(FVector(200, 0, 60) + FVector(1, 1, 1).GetSafeNormal() * 30.0), 0.5f, 1e-5f);
	TestEqual(TEXT("Radial: half way along Z is 0.5 too"), Evaluate(FVector(200, 0, 90)), 0.5f, 1e-5f);
	TestEqual(TEXT("Radial: past Radius is 1"), Evaluate(FVector(300, 50, 100)), 1.0f, 1e-5f);

	// Cylindrical along Z: distance from the vertical line through the origin; height does not matter.
	Gradient->Shape = EPCGUtilsGradientShape::Cylindrical;
	Gradient->Axis = FVector::UpVector;
	TestEqual(TEXT("Cylindrical: 30 out at the bottom is 0.5"), Evaluate(FVector(230, 0, 20)), 0.5f, 1e-5f);
	TestEqual(TEXT("Cylindrical: 30 out at the top is 0.5"), Evaluate(FVector(200, -30, 100)), 0.5f, 1e-5f);
	TestEqual(TEXT("Cylindrical: on the axis far above is 0"), Evaluate(FVector(200, 0, 1000)), 0.0f, 1e-5f);

	// Bounds relative, origin at the box centre: Radius 1 reaches the farthest corner.
	const UPCGDynMeshAxisGradientPainterProviderSettings* Defaults = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>();
	Gradient->OriginMode = EPCGUtilsAxisGradientOriginMode::BoundsRelative;
	Gradient->OriginAlignment = Defaults->OriginAlignment;
	Gradient->OriginAlignment.JustifyZ.To = EPCGUtilsJustifyTo::Center;
	Gradient->Origin = FVector::ZeroVector;
	Gradient->bDistancesRelativeToBounds = true;
	Gradient->InnerRadius = 0.0f;
	Gradient->Radius = 1.0f;

	Gradient->Shape = EPCGUtilsGradientShape::Radial;
	const double CornerRadius = FVector(100, 50, 40).Size();
	TestEqual(TEXT("Radial, bounds relative: the centre is 0"), Evaluate(FVector(200, 0, 60)), 0.0f, 1e-5f);
	TestEqual(TEXT("Radial, bounds relative: a corner is 1"), Evaluate(FVector(100, 50, 20)), 1.0f, 1e-5f);
	TestEqual(TEXT("Radial, bounds relative: half the corner distance is 0.5"),
		Evaluate(FVector(200, 0, 60) + FVector(0, 0, 1) * (CornerRadius * 0.5)), 0.5f, 1e-5f);
	TestEqual(TEXT("Farthest corner distance (Radial)"),
		PCGUtilsAxisGradientBounds::FarthestCornerDistance(Box, FVector(200, 0, 60), FVector::UpVector, EPCGUtilsGradientShape::Radial), CornerRadius, 1e-9);

	Gradient->Shape = EPCGUtilsGradientShape::Cylindrical;
	const double CornerRing = FVector(100, 50, 0).Size();
	TestEqual(TEXT("Cylindrical, bounds relative: the axis is 0"), Evaluate(FVector(200, 0, 25)), 0.0f, 1e-5f);
	TestEqual(TEXT("Cylindrical, bounds relative: a vertical edge is 1"), Evaluate(FVector(300, -50, 70)), 1.0f, 1e-5f);
	TestEqual(TEXT("Cylindrical, bounds relative: half way out is 0.5"), Evaluate(FVector(200 + CornerRing * 0.5, 0, 90)), 0.5f, 1e-5f);
	TestEqual(TEXT("Farthest corner distance (Cylindrical)"),
		PCGUtilsAxisGradientBounds::FarthestCornerDistance(Box, FVector(200, 0, 60), FVector::UpVector, EPCGUtilsGradientShape::Cylindrical), CornerRing, 1e-9);

	// Inner Radius as a fraction, and Invert.
	Gradient->InnerRadius = 0.5f;
	TestEqual(TEXT("Cylindrical, bounds relative: inside Inner Radius 0.5 is 0"), Evaluate(FVector(200 + CornerRing * 0.4, 0, 90)), 0.0f, 1e-5f);
	TestEqual(TEXT("Cylindrical, bounds relative: 0.75 of the way is 0.5"), Evaluate(FVector(200 + CornerRing * 0.75, 0, 90)), 0.5f, 1e-5f);
	Gradient->bInvert = true;
	TestEqual(TEXT("Inverted: inside Inner Radius is 1"), Evaluate(FVector(200, 0, 90)), 1.0f, 1e-5f);
	Gradient->bInvert = false;

	// Remap applies after the shape.
	FText Error;
	FPCGUtilsCurveControls Smooth(EPCGUtilsFalloff::Smooth);
	TestTrue(TEXT("Smooth remap resolves"), Smooth.Resolve(Gradient->Remap, Error));
	TestEqual(TEXT("Smooth remap at a quarter"), Evaluate(FVector(200 + CornerRing * 0.625, 0, 90)), 0.15625f, 1e-5f);
	Gradient->Remap = FPCGUtilsCurveControlsResolved();

	// Radius not above Inner Radius fails to initialize.
	Gradient->InnerRadius = 1.0f;
	{
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, FTransform::Identity);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Gradient->CreateOperation(nullptr);
		TestFalse(TEXT("Radius equal to Inner Radius does not initialize"), Operation && Operation->Initialize(Context));
	}

	// Titles and presets follow the shape.
	UPCGDynMeshAxisGradientPainterProviderSettings* Settings = NewObject<UPCGDynMeshAxisGradientPainterProviderSettings>();
	TestEqual(TEXT("Default shape is Linear"), Settings->Shape, EPCGUtilsGradientShape::Linear);
#if WITH_EDITOR
	TestEqual(TEXT("Linear title"), Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("Painter | Linear Gradient")));
	const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
	TestEqual(TEXT("Three palette entries"), Presets.Num(), 3);
	const TPair<FString, EPCGUtilsGradientShape> Expected[] = {
		{ TEXT("Painter | Linear Gradient"), EPCGUtilsGradientShape::Linear },
		{ TEXT("Painter | Radial Gradient"), EPCGUtilsGradientShape::Radial },
		{ TEXT("Painter | Cylindrical Gradient"), EPCGUtilsGradientShape::Cylindrical },
	};
	TestEqual(TEXT("Preset indices are kept (append only): Linear is 1"), Presets.Num() > 0 ? Presets[0].PreconfiguredIndex : -1, 1);
	{
		// A node placed from the withdrawn Axis Gradient entry (index 0) still applies as Linear.
		FPCGPreConfiguredSettingsInfo Withdrawn = Presets.Num() > 0 ? Presets[0] : FPCGPreConfiguredSettingsInfo();
		Withdrawn.PreconfiguredIndex = 0;
		UPCGDynMeshAxisGradientPainterProviderSettings* Placed = NewObject<UPCGDynMeshAxisGradientPainterProviderSettings>();
		Placed->Shape = EPCGUtilsGradientShape::Radial;
		Placed->ApplyPreconfiguredSettings(Withdrawn);
		TestEqual(TEXT("Withdrawn index 0 applies as Linear"), Placed->Shape, EPCGUtilsGradientShape::Linear);
	}
	for (int32 Index = 0; Index < Presets.Num() && Index < 3; ++Index)
	{
		TestEqual(*FString::Printf(TEXT("Preset %d label"), Index), Presets[Index].Label.ToString(), Expected[Index].Key);
		UPCGDynMeshAxisGradientPainterProviderSettings* Placed = NewObject<UPCGDynMeshAxisGradientPainterProviderSettings>();
		Placed->ApplyPreconfiguredSettings(Presets[Index]);
		TestEqual(*FString::Printf(TEXT("Preset %d shape"), Index), Placed->Shape, Expected[Index].Value);
	}
	Settings->Shape = EPCGUtilsGradientShape::Radial;
	TestEqual(TEXT("Radial title"), Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("Painter | Radial Gradient")));
	Settings->Shape = EPCGUtilsGradientShape::Cylindrical;
	TestEqual(TEXT("Cylindrical title"), Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("Painter | Cylindrical Gradient")));
#endif
	return true;
}

#endif
