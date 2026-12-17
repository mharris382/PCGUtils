// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Curves/CurveFloat.h"
#include "Curves/RichCurve.h"
#include "Serialization/StructuredArchive.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StructOpsTypeTraits.h"

#include "PCGUtilsFloatCurveInput.generated.h"

struct FPropertyTag;

/**
 * A float curve setting: drawn inline on the node (default, no asset needed), or a Curve Float asset that can be
 * overridden from the graph, so it can be bound to a graph parameter or fed by a node that makes curve assets.
 *
 * Override pin: only Curve Asset is overridable, and its pin carries the owning member's own name (a member
 * IterationCurve gets the pin IterationCurve); see PCGUtilsInputShorthands::ApplyOverrideLabels. The pin takes what PCG
 * feeds any soft object reference: a Soft Object Path or String attribute holding the asset's path.
 *
 * Evaluate a snapshot: call Resolve while the node runs (on the game thread, where the asset may be loaded) and keep
 * the returned FRichCurve or the values read from it. Never keep a pointer to the asset.
 *
 * Old data: a property that was a plain FRuntimeFloatCurve can become this struct under the same name with no
 * PostLoad. Its keys load into Local Curve; a set External Curve becomes Curve Asset with Use Local Curve off, so it
 * evaluates exactly as before.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENCORE_API FPCGUtilsFloatCurveInput
{
	GENERATED_BODY()

	/** On (default): use Local Curve, drawn here. Off: use Curve Asset, which can be overridden from the graph. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable))
	bool bUseLocalCurve = true;

	/** The curve, drawn on the node. Used while Use Local Curve is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_NotOverridable, EditCondition="bUseLocalCurve", EditConditionHides))
	FRuntimeFloatCurve LocalCurve;

	/**
	 * A Curve Float asset, used while Use Local Curve is off. Overridable: its override pin (named after the setting)
	 * takes a Soft Object Path or String attribute with the asset's path, so a graph parameter can supply it. The asset
	 * may be a transient one made earlier in the run: it is looked up in memory first and loaded only when not found. A
	 * reference that finds nothing, or finds something that is not a Curve Float, is an error; there is no fallback to
	 * Local Curve.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="!bUseLocalCurve", EditConditionHides))
	TSoftObjectPtr<UCurveFloat> CurveAsset;

	/** The override-pin leaf name of Curve Asset ("CurveAsset"). */
	static FName GetCurveAssetMemberName();

	/**
	 * Copies the curve to evaluate into OutCurve: Local Curve (honouring its own External Curve, as FRuntimeFloatCurve
	 * does), or Curve Asset's curve. Asset mode looks the asset up in memory first; when it is not there and
	 * bAllowLoad is set (and this is the game thread), it loads it. Fails, with one exact reason naming SettingLabel and
	 * the path, when the asset is not set, is not found, or is not a Curve Float.
	 */
	bool Resolve(FRichCurve& OutCurve, FText& OutError, const FText& SettingLabel = FText::GetEmpty(), bool bAllowLoad = true) const;

	/** The asset whose edits change the curve: Curve Asset in asset mode, Local Curve's External Curve in local mode, else null. */
	FSoftObjectPath GetReferencedAssetPath() const;

	/** Loads an old plain FRuntimeFloatCurve saved under this property's name (see the struct comment). */
	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

	/** The conversion SerializeFromMismatchedTag applies to an old FRuntimeFloatCurve value. */
	static FPCGUtilsFloatCurveInput FromLegacyRuntimeCurve(const FRuntimeFloatCurve& Old);
};

template <>
struct TStructOpsTypeTraits<FPCGUtilsFloatCurveInput> : public TStructOpsTypeTraitsBase2<FPCGUtilsFloatCurveInput>
{
	enum { WithStructuredSerializeFromMismatchedTag = true };
};

namespace PCGUtilsFloatCurveInputs
{
	/** True for FPCGUtilsFloatCurveInput and every struct deriving from it. */
	PCGKITCHENCORE_API bool IsFloatCurveInputStruct(const UScriptStruct* Struct);
}
