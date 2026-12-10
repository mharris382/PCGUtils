// Copyright Max Harris

#include "Details/PCGUtilsFloatCurveInput.h"

#include "UObject/PropertyTag.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "PCGUtilsFloatCurveInput"

namespace PCGUtilsFloatCurveInputs
{
	bool IsFloatCurveInputStruct(const UScriptStruct* Struct)
	{
		return Struct && Struct->IsChildOf(FPCGUtilsFloatCurveInput::StaticStruct());
	}

	/** "Curve: message", or the message alone with no label. */
	FText FloatCurveInputError(const FText& SettingLabel, const FText& Message)
	{
		return SettingLabel.IsEmpty() ? Message : FText::Format(LOCTEXT("LabelledError", "{0}: {1}"), SettingLabel, Message);
	}
}

FName FPCGUtilsFloatCurveInput::GetCurveAssetMemberName()
{
	return GET_MEMBER_NAME_CHECKED(FPCGUtilsFloatCurveInput, CurveAsset);
}

bool FPCGUtilsFloatCurveInput::Resolve(FRichCurve& OutCurve, FText& OutError, const FText& SettingLabel, bool bAllowLoad) const
{
	using namespace PCGUtilsFloatCurveInputs;
	if (bUseLocalCurve)
	{
		// GetRichCurveConst never returns null: without an External Curve it is the curve drawn here.
		OutCurve = *LocalCurve.GetRichCurveConst();
		return true;
	}

	const FSoftObjectPath Path = CurveAsset.ToSoftObjectPath();
	if (Path.IsNull())
	{
		OutError = FloatCurveInputError(SettingLabel, LOCTEXT("AssetNotSet",
			"Use Local Curve is off and Curve Asset is not set. Expected a Curve Float asset (or turn Use Local Curve on)."));
		return false;
	}

	// In memory first: a curve made earlier in the run lives in the transient package and has no file to load.
	UObject* Object = Path.ResolveObject();
	if (!Object && bAllowLoad && IsInGameThread())
	{
		Object = Path.TryLoad();
	}
	if (!Object)
	{
		OutError = FloatCurveInputError(SettingLabel, bAllowLoad
			? FText::Format(LOCTEXT("AssetNotFound", "Curve Asset '{0}' was not found in memory and could not be loaded. Expected a Curve Float asset at that path."),
				FText::FromString(Path.ToString()))
			: FText::Format(LOCTEXT("AssetNotLoaded", "Curve Asset '{0}' is not loaded."), FText::FromString(Path.ToString())));
		return false;
	}
	const UCurveFloat* Curve = Cast<UCurveFloat>(Object);
	if (!Curve)
	{
		OutError = FloatCurveInputError(SettingLabel, FText::Format(LOCTEXT("AssetWrongType",
			"Curve Asset '{0}' is a {1}. Expected a Curve Float."), FText::FromString(Path.ToString()), FText::FromString(Object->GetClass()->GetName())));
		return false;
	}
	OutCurve = Curve->FloatCurve;
	return true;
}

FSoftObjectPath FPCGUtilsFloatCurveInput::GetReferencedAssetPath() const
{
	if (!bUseLocalCurve) { return CurveAsset.ToSoftObjectPath(); }
	return LocalCurve.ExternalCurve ? FSoftObjectPath(LocalCurve.ExternalCurve) : FSoftObjectPath();
}

FPCGUtilsFloatCurveInput FPCGUtilsFloatCurveInput::FromLegacyRuntimeCurve(const FRuntimeFloatCurve& Old)
{
	FPCGUtilsFloatCurveInput Converted;
	Converted.LocalCurve.EditorCurveData = Old.EditorCurveData;
	Converted.LocalCurve.ExternalCurve = nullptr;
	if (Old.ExternalCurve)
	{
		// FRuntimeFloatCurve evaluated its External Curve in place of its keys: that is asset mode now. The keys are kept
		// in Local Curve, so turning Use Local Curve on shows what was drawn before the asset was picked.
		Converted.bUseLocalCurve = false;
		Converted.CurveAsset = Old.ExternalCurve;
	}
	return Converted;
}

bool FPCGUtilsFloatCurveInput::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	if (Tag.GetType().GetName() != NAME_StructProperty || Tag.GetType().GetParameterCount() < 1 ||
		Tag.GetType().GetParameterName(0) != FRuntimeFloatCurve::StaticStruct()->GetFName())
	{
		return false;
	}
	FRuntimeFloatCurve Old;
	FRuntimeFloatCurve::StaticStruct()->SerializeItem(Slot, &Old, nullptr);
	*this = FromLegacyRuntimeCurve(Old);
	return true;
}

#undef LOCTEXT_NAMESPACE
