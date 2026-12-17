// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"
#include "Details/PCGUtilsFloatCurveInput.h"
#include "PCGSettings.h"
#include "Serialization/StructuredArchive.h"
#include "UObject/StructOpsTypeTraits.h"

#include "PCGUtilsCurveControls.generated.h"

class FArchiveCrc32;
struct FPCGContext;
struct FPropertyTag;

/**
 * The shape that turns a 0..1 position T into a 0..1 amount. One enum for every falloff, ramp and remap in PCGUtils,
 * used through FPCGUtilsCurveControls. Saved by name, so the order may grow but names must stay.
 */
UENUM(BlueprintType)
enum class EPCGUtilsFalloff : uint8
{
	Hard UMETA(ToolTip="0 until T reaches 1, then 1: a step at the end of the range, no blend."),
	Linear UMETA(ToolTip="T unchanged: a straight ramp."),
	Smooth UMETA(ToolTip="Smoothstep, 3T^2 - 2T^3: eases in and out at both ends."),
	Power UMETA(ToolTip="T ^ Exponent. An Exponent above 1 holds the start longer, below 1 leaves it sooner."),
	Exponential UMETA(ToolTip="(1 - e^(-Steepness T)) / (1 - e^(-Steepness)): exponential, normalised to reach 1 exactly at T = 1. Positive Steepness changes fast near the start, negative near the end; near 0 it is Linear."),
	Gaussian UMETA(ToolTip="1 - e^(-4.5 T^2): the complement of a Gaussian bell whose standard deviation is a third of the range, so a weight of 1 - value is that bell (the Blur Painter's Gaussian). It reaches about 0.989 at T = 1, not 1."),
	Curve UMETA(ToolTip="Read from Curve at T: drawn on the node, or a Curve Float asset (which can come from an override pin).")
};

/**
 * FPCGUtilsCurveControls in a form that is safe on any thread: the curve is a copy, so no asset is touched while it is
 * evaluated. Made by FPCGUtilsCurveControls::Resolve on the game thread; factories store it and add it to their CRC.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsCurveControlsResolved
{
	GENERATED_BODY()

	UPROPERTY()
	EPCGUtilsFalloff Falloff = EPCGUtilsFalloff::Linear;

	UPROPERTY()
	float Exponent = 2.0f;

	UPROPERTY()
	float Steepness = 4.0f;

	/** The curve evaluated by Falloff = Curve; empty otherwise. */
	UPROPERTY()
	FRichCurve Curve;

	/** The shape at T, with T clamped to 0..1. Evaluate(0) = 0 and Evaluate(1) = 1 except for Gaussian and Curve. */
	double Evaluate(double T) const;
	/** As above in single precision (Hard, Linear, Smooth, Power and Curve compute in float). */
	float Evaluate(float T) const;
	double Evaluate(int32 T) const { return Evaluate(static_cast<double>(T)); }

	/**
	 * 1 - Evaluate(T), computed directly: a weight that falls from 1 to 0. For Gaussian it is the bell e^(-4.5 T^2)
	 * itself, without the rounding of 1 - (1 - bell).
	 */
	double EvaluateComplement(double T) const;
	float EvaluateComplement(float T) const;

	/** Adds the falloff, and only the parameters it reads (Exponent, Steepness or the curve's keys), to Ar. */
	void AddToCrc(FArchiveCrc32& Ar) const;
};

/**
 * Falloff shape controls shared by every PCGUtils node that shapes a 0..1 value: Falloff plus the parameter it needs
 * (Exponent for Power, Steepness for Exponential, the curve for Curve).
 *
 * Use: Controls.Evaluate(T) on the game thread, or Resolve(...) once and evaluate the returned
 * FPCGUtilsCurveControlsResolved on workers (curve assets may only be loaded on the game thread).
 *
 * Override pins: Falloff, Exponent and Steepness keep their own names as pin labels. The curve's asset pin carries the
 * name Curve (PCGUtilsInputShorthands::ApplyOverrideLabels, which the owning settings must call). Wiring that pin selects
 * the curve asset it supplies whatever Falloff says (see Resolve), so a graph that overrode a plain curve-asset setting
 * keeps working after the setting became this struct.
 *
 * Old data: a property that was a falloff enum (any UENUM, matched by value name; Uniform becomes Hard) or a plain
 * TSoftObjectPtr<UCurveFloat> can become this struct under the same name with no PostLoad. The enum sets Falloff; a set
 * asset sets Falloff = Curve with that asset, and an unset one leaves the struct's defaults.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsCurveControls
{
	GENERATED_BODY()

	FPCGUtilsCurveControls();
	explicit FPCGUtilsCurveControls(EPCGUtilsFalloff InFalloff);

	/** The shape from the start of the range (T = 0) to its end (T = 1). Overridable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsFalloff Falloff = EPCGUtilsFalloff::Linear;

	/** Power: the result is T ^ Exponent. Must be above 0. Above 1 holds the start longer, below 1 leaves it sooner. Overridable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0.0001", EditCondition="Falloff==EPCGUtilsFalloff::Power", EditConditionHides))
	float Exponent = 2.0f;

	/** Exponential: the rate. Positive changes fast near the start, negative near the end, 0 is Linear. Overridable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Falloff==EPCGUtilsFalloff::Exponential", EditConditionHides))
	float Steepness = 4.0f;

	/**
	 * Curve: X is T (0 at the start of the range, 1 at its end), Y is the result. Drawn here by default (a line from
	 * (0,0) to (1,1)); turn Use Local Curve off to use a Curve Float asset, whose override pin is named Curve and takes a
	 * Soft Object Path or String attribute. A curve with no keys is an error.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(EditCondition="Falloff==EPCGUtilsFalloff::Curve", EditConditionHides))
	FPCGUtilsFloatCurveInput Curve;

	/** The shape at T (clamped to 0..1). Game thread for an asset curve: it is read from memory, never loaded here. */
	double Evaluate(double T) const;
	float Evaluate(float T) const;
	double Evaluate(int32 T) const { return Evaluate(static_cast<double>(T)); }

	/**
	 * Copies everything Evaluate needs into OutResolved. Fails, with one exact reason prefixed by SettingLabel, when
	 * Falloff is Power and Exponent is not above 0, or Falloff is Curve and the curve cannot be resolved (asset not set,
	 * not found, not a Curve Float) or has no keys. With bCurveAssetOverridden (the asset's override pin is wired) the
	 * controls resolve as Falloff = Curve from Curve Asset, whatever Falloff and Use Local Curve say. bAllowLoad lets an
	 * asset that is not in memory be loaded (only ever on the game thread).
	 */
	bool Resolve(FPCGUtilsCurveControlsResolved& OutResolved, FText& OutError, const FText& SettingLabel = FText::GetEmpty(),
		bool bAllowLoad = true, bool bCurveAssetOverridden = false) const;

	/** The asset whose edits change the result, when Falloff is Curve; null otherwise. */
	FSoftObjectPath GetReferencedAssetPath() const;

	/** Loads an old falloff enum or curve-asset pointer saved under this property's name (see the struct comment). */
	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

	/** The Falloff an old falloff enum value name maps to ("EAnyEnum::Smooth" or "Smooth"; Uniform is Hard). */
	static bool FalloffFromLegacyName(const FString& ValueName, EPCGUtilsFalloff& OutFalloff);

	/** Override-pin leaf names inside this struct. */
	static FName GetCurveMemberName();
};

template <>
struct TStructOpsTypeTraits<FPCGUtilsCurveControls> : public TStructOpsTypeTraitsBase2<FPCGUtilsCurveControls>
{
	enum { WithStructuredSerializeFromMismatchedTag = true };
};

namespace PCGUtilsCurveControls
{
	/** The override chain of the curve asset inside the FPCGUtilsCurveControls member ControlsMember. */
	PCGKITCHENCORE_API TArray<FName> CurveAssetChain(FName ControlsMember);

	/** True when the curve asset pin of the member ControlsMember overrode the asset in this execution. */
	PCGKITCHENCORE_API bool IsCurveAssetOverridden(const FPCGContext* Context, FName ControlsMember);

	/**
	 * Resolves Controls for a node's execution (game thread): honours a wired curve asset pin and, in the editor, tracks
	 * the asset that was read so editing it regenerates the graph. Same failure rules as FPCGUtilsCurveControls::Resolve.
	 */
	PCGKITCHENCORE_API bool ResolveForExecution(FPCGContext* Context, const FPCGUtilsCurveControls& Controls, FName ControlsMember,
		FPCGUtilsCurveControlsResolved& OutResolved, FText& OutError, const FText& SettingLabel);

#if WITH_EDITOR
	/** For GetStaticTrackedKeys: the curve asset in use (Falloff Curve), unless its override pin is wired. */
	PCGKITCHENCORE_API void AddStaticTrackedKeys(const UPCGSettings* Settings, const FPCGUtilsCurveControls& Controls, FName ControlsMember,
		FPCGSelectionKeyToSettingsMap& OutKeysToSettings);
#endif
}
