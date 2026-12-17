// Copyright Max Harris

#include "Details/PCGUtilsCurveControls.h"

#include "Curves/CurveFloat.h"
#include "Helpers/PCGDynamicTrackingHelpers.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"
#include "UObject/PropertyTag.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "PCGUtilsCurveControls"

namespace PCGUtilsCurveControlsMath
{
	/** The bell of the Gaussian falloff: radius (T = 1) at three standard deviations, exp(-T^2 / (2 (1/3)^2)). */
	template <typename T>
	T GaussianBell(T Value)
	{
		return FMath::Exp(T(-4.5) * Value * Value);
	}

	/**
	 * One implementation for every precision and curve source. Formulas are the ones the painters used before
	 * FPCGUtilsCurveControls (Distance Painter for Power, Exponential and Curve; Bounds Brush for Hard, Linear and Smooth;
	 * Blur for Gaussian), so existing graphs keep their numbers.
	 */
	template <typename T>
	T EvaluateFalloff(EPCGUtilsFalloff Falloff, float Exponent, float Steepness, const FRichCurve* Curve, T InT)
	{
		const T X = FMath::Clamp(InT, T(0), T(1));
		switch (Falloff)
		{
		case EPCGUtilsFalloff::Hard:
			return X >= T(1) ? T(1) : T(0);
		case EPCGUtilsFalloff::Smooth:
			return FMath::SmoothStep(T(0), T(1), X);
		case EPCGUtilsFalloff::Power:
			return FMath::Pow(X, static_cast<T>(FMath::Max(Exponent, UE_KINDA_SMALL_NUMBER)));
		case EPCGUtilsFalloff::Exponential:
		{
			const double K = Steepness;
			const double D = X;
			return static_cast<T>(FMath::Abs(K) < 1e-4 ? D : (1.0 - FMath::Exp(-K * D)) / (1.0 - FMath::Exp(-K)));
		}
		case EPCGUtilsFalloff::Gaussian:
			return T(1) - GaussianBell(X);
		case EPCGUtilsFalloff::Curve:
			return Curve ? static_cast<T>(Curve->Eval(static_cast<float>(X))) : T(0);
		case EPCGUtilsFalloff::Linear:
		default:
			return X;
		}
	}

	template <typename T>
	T EvaluateComplement(EPCGUtilsFalloff Falloff, float Exponent, float Steepness, const FRichCurve* Curve, T InT)
	{
		const T X = FMath::Clamp(InT, T(0), T(1));
		switch (Falloff)
		{
		case EPCGUtilsFalloff::Gaussian:
			return GaussianBell(X);
		case EPCGUtilsFalloff::Linear:
			return T(1) - X;
		default:
			return T(1) - EvaluateFalloff(Falloff, Exponent, Steepness, Curve, X);
		}
	}

	FText LabelledError(const FText& SettingLabel, const FText& Message)
	{
		return SettingLabel.IsEmpty() ? Message : FText::Format(LOCTEXT("LabelledError", "{0}: {1}"), SettingLabel, Message);
	}

	void AddRichCurveToCrc(FArchiveCrc32& Ar, const FRichCurve& Curve)
	{
		int32 NumKeys = Curve.GetNumKeys();
		uint8 PreInfinity = Curve.PreInfinityExtrap;
		uint8 PostInfinity = Curve.PostInfinityExtrap;
		float DefaultValue = Curve.GetDefaultValue();
		Ar << NumKeys << PreInfinity << PostInfinity << DefaultValue;
		for (const FRichCurveKey& Key : Curve.GetConstRefOfKeys())
		{
			float Time = Key.Time, Value = Key.Value, Arrive = Key.ArriveTangent, Leave = Key.LeaveTangent;
			uint8 Interp = Key.InterpMode, Tangent = Key.TangentMode;
			Ar << Time << Value << Arrive << Leave << Interp << Tangent;
		}
	}
}

// --- Resolved -----------------------------------------------------------------------------------------------------

double FPCGUtilsCurveControlsResolved::Evaluate(double T) const
{
	return PCGUtilsCurveControlsMath::EvaluateFalloff<double>(Falloff, Exponent, Steepness, &Curve, T);
}

float FPCGUtilsCurveControlsResolved::Evaluate(float T) const
{
	return PCGUtilsCurveControlsMath::EvaluateFalloff<float>(Falloff, Exponent, Steepness, &Curve, T);
}

double FPCGUtilsCurveControlsResolved::EvaluateComplement(double T) const
{
	return PCGUtilsCurveControlsMath::EvaluateComplement<double>(Falloff, Exponent, Steepness, &Curve, T);
}

float FPCGUtilsCurveControlsResolved::EvaluateComplement(float T) const
{
	return PCGUtilsCurveControlsMath::EvaluateComplement<float>(Falloff, Exponent, Steepness, &Curve, T);
}

void FPCGUtilsCurveControlsResolved::AddToCrc(FArchiveCrc32& Ar) const
{
	uint8 FalloffValue = static_cast<uint8>(Falloff);
	Ar << FalloffValue;
	if (Falloff == EPCGUtilsFalloff::Power)
	{
		float Value = Exponent;
		Ar << Value;
	}
	else if (Falloff == EPCGUtilsFalloff::Exponential)
	{
		float Value = Steepness;
		Ar << Value;
	}
	else if (Falloff == EPCGUtilsFalloff::Curve)
	{
		PCGUtilsCurveControlsMath::AddRichCurveToCrc(Ar, Curve);
	}
}

// --- Controls -----------------------------------------------------------------------------------------------------

FPCGUtilsCurveControls::FPCGUtilsCurveControls()
{
	// A visible identity line, so the curve editor opens on something and Curve starts out equal to Linear.
	FRichCurve* Rich = Curve.LocalCurve.GetRichCurve();
	Rich->AddKey(0.0f, 0.0f);
	Rich->AddKey(1.0f, 1.0f);
}

FPCGUtilsCurveControls::FPCGUtilsCurveControls(EPCGUtilsFalloff InFalloff)
	: FPCGUtilsCurveControls()
{
	Falloff = InFalloff;
}

FName FPCGUtilsCurveControls::GetCurveMemberName()
{
	return GET_MEMBER_NAME_CHECKED(FPCGUtilsCurveControls, Curve);
}

double FPCGUtilsCurveControls::Evaluate(double T) const
{
	const FRichCurve* Rich = nullptr;
	if (Falloff == EPCGUtilsFalloff::Curve)
	{
		if (Curve.bUseLocalCurve)
		{
			Rich = Curve.LocalCurve.GetRichCurveConst();
		}
		else if (const UCurveFloat* Asset = Cast<UCurveFloat>(Curve.CurveAsset.ToSoftObjectPath().ResolveObject()))
		{
			Rich = &Asset->FloatCurve;
		}
	}
	return PCGUtilsCurveControlsMath::EvaluateFalloff<double>(Falloff, Exponent, Steepness, Rich, T);
}

float FPCGUtilsCurveControls::Evaluate(float T) const
{
	return static_cast<float>(Evaluate(static_cast<double>(T)));
}

bool FPCGUtilsCurveControls::Resolve(FPCGUtilsCurveControlsResolved& OutResolved, FText& OutError, const FText& SettingLabel,
	bool bAllowLoad, bool bCurveAssetOverridden) const
{
	using namespace PCGUtilsCurveControlsMath;
	OutResolved = FPCGUtilsCurveControlsResolved();
	OutResolved.Falloff = bCurveAssetOverridden ? EPCGUtilsFalloff::Curve : Falloff;
	OutResolved.Exponent = Exponent;
	OutResolved.Steepness = Steepness;

	if (OutResolved.Falloff == EPCGUtilsFalloff::Power && !(Exponent > 0.0f))
	{
		OutError = LabelledError(SettingLabel, FText::Format(LOCTEXT("BadExponent",
			"Exponent is {0}; Power falloff needs an Exponent above 0."), FText::AsNumber(Exponent)));
		return false;
	}

	if (OutResolved.Falloff == EPCGUtilsFalloff::Curve)
	{
		FPCGUtilsFloatCurveInput Source = Curve;
		if (bCurveAssetOverridden)
		{
			Source.bUseLocalCurve = false;
		}
		if (!Source.Resolve(OutResolved.Curve, OutError, SettingLabel, bAllowLoad))
		{
			return false;
		}
		if (OutResolved.Curve.GetNumKeys() == 0)
		{
			const FSoftObjectPath Path = Source.GetReferencedAssetPath();
			OutError = LabelledError(SettingLabel, Path.IsNull()
				? LOCTEXT("EmptyCurve", "Falloff is Curve, but the curve drawn on the node has no keys. Expected at least one key.")
				: FText::Format(LOCTEXT("EmptyAssetCurve", "Falloff is Curve, but the curve asset '{0}' has no keys. Expected at least one key."),
					FText::FromString(Path.ToString())));
			return false;
		}
	}
	return true;
}

FSoftObjectPath FPCGUtilsCurveControls::GetReferencedAssetPath() const
{
	return Falloff == EPCGUtilsFalloff::Curve ? Curve.GetReferencedAssetPath() : FSoftObjectPath();
}

bool FPCGUtilsCurveControls::FalloffFromLegacyName(const FString& ValueName, EPCGUtilsFalloff& OutFalloff)
{
	FString Short = ValueName;
	int32 Colon = INDEX_NONE;
	if (Short.FindLastChar(TEXT(':'), Colon))
	{
		Short.RightChopInline(Colon + 1);
	}
	if (Short.Equals(TEXT("Uniform"), ESearchCase::IgnoreCase))
	{
		// Blur's box weight: every neighbour inside the radius counts fully.
		OutFalloff = EPCGUtilsFalloff::Hard;
		return true;
	}
	const UEnum* Enum = StaticEnum<EPCGUtilsFalloff>();
	const int64 Value = Enum->GetValueByNameString(Short);
	if (Value == INDEX_NONE)
	{
		return false;
	}
	OutFalloff = static_cast<EPCGUtilsFalloff>(Value);
	return true;
}

bool FPCGUtilsCurveControls::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	const FName TypeName = Tag.GetType().GetName();
	if (TypeName == NAME_EnumProperty)
	{
		// An enum property saves its value as "EEnumName::Value" (FEnumProperty::SerializeItem).
		FName ValueName;
		Slot << ValueName;
		EPCGUtilsFalloff Parsed;
		if (FalloffFromLegacyName(ValueName.ToString(), Parsed))
		{
			Falloff = Parsed;
		}
		return true;
	}
	if (TypeName == NAME_SoftObjectProperty)
	{
		FSoftObjectPtr Old;
		Slot << Old;
		const FSoftObjectPath Path = Old.ToSoftObjectPath();
		if (!Path.IsNull())
		{
			// A curve asset remapped the value: that is Falloff Curve in asset mode now.
			Falloff = EPCGUtilsFalloff::Curve;
			Curve.bUseLocalCurve = false;
			Curve.CurveAsset = TSoftObjectPtr<UCurveFloat>(Path);
		}
		return true;
	}
	return false;
}

// --- Node helpers -------------------------------------------------------------------------------------------------

namespace PCGUtilsCurveControls
{
	TArray<FName> CurveAssetChain(FName ControlsMember)
	{
		return { ControlsMember, FPCGUtilsCurveControls::GetCurveMemberName(), FPCGUtilsFloatCurveInput::GetCurveAssetMemberName() };
	}

	bool IsCurveAssetOverridden(const FPCGContext* Context, FName ControlsMember)
	{
		if (!Context)
		{
			return false;
		}
		const TArray<FName> Chain = CurveAssetChain(ControlsMember);
		return Context->IsValueOverriden(Chain);
	}

	bool ResolveForExecution(FPCGContext* Context, const FPCGUtilsCurveControls& Controls, FName ControlsMember,
		FPCGUtilsCurveControlsResolved& OutResolved, FText& OutError, const FText& SettingLabel)
	{
		const bool bOverridden = IsCurveAssetOverridden(Context, ControlsMember);
		if (!Controls.Resolve(OutResolved, OutError, SettingLabel, /*bAllowLoad=*/true, bOverridden))
		{
			return false;
		}
#if WITH_EDITOR
		// An overridden asset is not known statically (AddStaticTrackedKeys): track the one this execution read.
		if (Context && bOverridden && !Controls.Curve.CurveAsset.IsNull())
		{
			FPCGDynamicTrackingHelper::AddSingleDynamicTrackingKey(Context,
				FPCGSelectionKey::CreateFromPath(Controls.Curve.CurveAsset.ToSoftObjectPath()), /*bIsCulled=*/false);
		}
#endif
		return true;
	}

#if WITH_EDITOR
	void AddStaticTrackedKeys(const UPCGSettings* Settings, const FPCGUtilsCurveControls& Controls, FName ControlsMember,
		FPCGSelectionKeyToSettingsMap& OutKeysToSettings)
	{
		if (!Settings)
		{
			return;
		}
		const TArray<FName> Chain = CurveAssetChain(ControlsMember);
		if (Settings->IsPropertyOverriddenByPin(Chain))
		{
			return;
		}
		const FSoftObjectPath Path = Controls.GetReferencedAssetPath();
		if (!Path.IsNull())
		{
			OutKeysToSettings.FindOrAdd(FPCGSelectionKey::CreateFromPath(Path)).Emplace(Settings, /*bCulling=*/false);
		}
	}
#endif
}

#undef LOCTEXT_NAMESPACE
