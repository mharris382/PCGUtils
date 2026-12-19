#include "Elements/PCGUtilsCaptureRestorePointProperty.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGBasePointData.h"
#include "Points/PCGUtilsPointArray.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "PCGContext.h"
#include "Utils/PCGLogErrors.h"

#include <type_traits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsCaptureRestorePointProperty)

#define LOCTEXT_NAMESPACE "PCGUtilsCaptureRestorePointProperty"

namespace PCGUtilsCaptureRestore
{
	using EFlags = EPCGUtilsCapturedPointProperties;

	enum class EAlias : int32
	{
		CaptureDensity,
		RestoreDensity,
		CaptureZ,
		RestoreZ,
		CaptureBounds,
		RestoreBounds,
		CapturePosition,
		RestorePosition,
		CaptureRotation,
		RestoreRotation,
		CaptureScale,
		RestoreScale,
		CaptureColor,
		RestoreColor,
		CaptureSteepness,
		RestoreSteepness,
		Count
	};

	/** Display order, which is also the order of the palette aliases (two per property). */
	static const EFlags OrderedFlags[] = {
		EFlags::Density, EFlags::PositionZ, EFlags::Bounds, EFlags::Position,
		EFlags::Rotation, EFlags::Scale, EFlags::Color, EFlags::Steepness };

	static FText FlagText(EFlags Flag)
	{
		switch (Flag)
		{
		case EFlags::Density: return LOCTEXT("Density", "Density");
		case EFlags::PositionZ: return LOCTEXT("Z", "Z");
		case EFlags::Bounds: return LOCTEXT("Bounds", "Bounds");
		case EFlags::Position: return LOCTEXT("Position", "Position");
		case EFlags::Rotation: return LOCTEXT("Rotation", "Rotation");
		case EFlags::Scale: return LOCTEXT("Scale", "Scale");
		case EFlags::Color: return LOCTEXT("Color", "Color");
		case EFlags::Steepness: return LOCTEXT("Steepness", "Steepness");
		default: return FText::GetEmpty();
		}
	}

	static EFlags FlagFromLegacy(EPCGUtilsCapturedPointProperty Property)
	{
		switch (Property)
		{
		case EPCGUtilsCapturedPointProperty::PositionZ: return EFlags::PositionZ;
		case EPCGUtilsCapturedPointProperty::Bounds: return EFlags::Bounds;
		case EPCGUtilsCapturedPointProperty::Position: return EFlags::Position;
		default: return EFlags::Density;
		}
	}

	static FString JoinFlagNames(EFlags Flags)
	{
		TArray<FString> Names;
		for (const EFlags Flag : OrderedFlags)
		{
			if (EnumHasAnyFlags(Flags, Flag))
			{
				Names.Add(FlagText(Flag).ToString());
			}
		}
		return FString::Join(Names, TEXT(", "));
	}

	/** One attribute a chosen property needs: which setting names it, and the name. */
	struct FNamedAttribute
	{
		const TCHAR* SettingName = nullptr;
		FName AttributeName;
	};

	/** The typed attributes of one input, const for Restore. Null where the property is not chosen. */
	template<bool bConst>
	struct TAttributes
	{
		template<typename T>
		using TPtr = std::conditional_t<bConst, const FPCGMetadataAttribute<T>*, FPCGMetadataAttribute<T>*>;

		TPtr<float> Density = nullptr;
		TPtr<float> Z = nullptr;
		TPtr<FVector> BoundsMin = nullptr;
		TPtr<FVector> BoundsMax = nullptr;
		TPtr<FVector> Position = nullptr;
		TPtr<FQuat> Rotation = nullptr;
		TPtr<FVector> Scale = nullptr;
		TPtr<FVector4> Color = nullptr;
		TPtr<float> Steepness = nullptr;
	};

	template<typename T>
	static FPCGMetadataAttribute<T>* FindOrCreateCaptureAttribute(FPCGContext* Context, UPCGMetadata* Metadata,
		const FNamedAttribute& Named, const TCHAR* ExpectedType, int32 InputIndex)
	{
		if (Metadata->GetConstAttribute(Named.AttributeName) && !Metadata->GetConstTypedAttribute<T>(Named.AttributeName))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("CaptureTypeConflict", "Capture: input {0} already has an attribute '{1}' ({2}) that is not of type {3}. The input was not modified."),
				FText::AsNumber(InputIndex), FText::FromName(Named.AttributeName), FText::FromString(Named.SettingName),
				FText::FromString(ExpectedType)), Context);
			return nullptr;
		}
		return Metadata->FindOrCreateAttribute<T>(Named.AttributeName, T{}, true, true, false);
	}

	template<typename T>
	static const FPCGMetadataAttribute<T>* FindRestoreAttribute(FPCGContext* Context, const UPCGMetadata* Metadata,
		const FNamedAttribute& Named, const TCHAR* ExpectedType, int32 InputIndex)
	{
		if (const FPCGMetadataAttribute<T>* Attribute = Metadata->GetConstTypedAttribute<T>(Named.AttributeName))
		{
			return Attribute;
		}
		if (Metadata->GetConstAttribute(Named.AttributeName))
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("RestoreTypeConflict", "Restore: attribute '{1}' ({2}) on input {0} is not of type {3}. The input was not modified."),
				FText::AsNumber(InputIndex), FText::FromName(Named.AttributeName), FText::FromString(Named.SettingName),
				FText::FromString(ExpectedType)), Context);
		}
		else
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("MissingCapture", "Restore: input {0} has no attribute '{1}' ({2}). The input was not modified."),
				FText::AsNumber(InputIndex), FText::FromName(Named.AttributeName), FText::FromString(Named.SettingName)), Context);
		}
		return nullptr;
	}

	/** The attributes the chosen properties need, in display order. */
	static TArray<FNamedAttribute> GatherNames(const UPCGUtilsCaptureRestorePointPropertySettings& Settings, EFlags Flags)
	{
		TArray<FNamedAttribute> Names;
		if (EnumHasAnyFlags(Flags, EFlags::Density)) Names.Add({ TEXT("Density Attribute Name"), Settings.DensityAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::PositionZ)) Names.Add({ TEXT("Z Attribute Name"), Settings.ZAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::Bounds))
		{
			Names.Add({ TEXT("Bounds Min Attribute Name"), Settings.BoundsMinAttributeName });
			Names.Add({ TEXT("Bounds Max Attribute Name"), Settings.BoundsMaxAttributeName });
		}
		if (EnumHasAnyFlags(Flags, EFlags::Position)) Names.Add({ TEXT("Position Attribute Name"), Settings.PositionAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::Rotation)) Names.Add({ TEXT("Rotation Attribute Name"), Settings.RotationAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::Scale)) Names.Add({ TEXT("Scale Attribute Name"), Settings.ScaleAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::Color)) Names.Add({ TEXT("Color Attribute Name"), Settings.ColorAttributeName });
		if (EnumHasAnyFlags(Flags, EFlags::Steepness)) Names.Add({ TEXT("Steepness Attribute Name"), Settings.SteepnessAttributeName });
		return Names;
	}

	/** Each name valid, and no two chosen properties sharing one. One message per failed name or pair. */
	static bool ValidateNames(FPCGContext* Context, const TArray<FNamedAttribute>& Names)
	{
		bool bValid = true;
		for (int32 Index = 0; Index < Names.Num(); ++Index)
		{
			const FNamedAttribute& Named = Names[Index];
			if (Named.AttributeName.IsNone() || !FPCGMetadataAttributeBase::IsValidName(Named.AttributeName))
			{
				PCGLog::LogErrorOnGraph(FText::Format(
					LOCTEXT("InvalidName", "{0} is '{1}', which is not a valid point attribute name."),
					FText::FromString(Named.SettingName), FText::FromName(Named.AttributeName)), Context);
				bValid = false;
				continue;
			}
			for (int32 Other = 0; Other < Index; ++Other)
			{
				if (Names[Other].AttributeName == Named.AttributeName)
				{
					PCGLog::LogErrorOnGraph(FText::Format(
						LOCTEXT("SharedName", "{0} and {1} are both '{2}'. Each chosen property needs its own attribute name."),
						FText::FromString(Names[Other].SettingName), FText::FromString(Named.SettingName),
						FText::FromName(Named.AttributeName)), Context);
					bValid = false;
				}
			}
		}
		return bValid;
	}

	template<bool bConst, typename T, typename MetadataType, typename PtrType>
	static bool ResolveOne(FPCGContext* Context, MetadataType* Metadata, const TCHAR* SettingName, FName Name,
		const TCHAR* TypeName, int32 InputIndex, PtrType& OutAttribute)
	{
		const FNamedAttribute Named{ SettingName, Name };
		if constexpr (bConst)
		{
			OutAttribute = FindRestoreAttribute<T>(Context, Metadata, Named, TypeName, InputIndex);
		}
		else
		{
			OutAttribute = FindOrCreateCaptureAttribute<T>(Context, Metadata, Named, TypeName, InputIndex);
		}
		return OutAttribute != nullptr;
	}

	/** Finds (Restore) or makes (Capture) every chosen attribute. False, with a message, on the first that fails. */
	template<bool bConst, typename MetadataType>
	static bool ResolveAttributes(FPCGContext* Context, MetadataType* Metadata,
		const UPCGUtilsCaptureRestorePointPropertySettings& Settings, EFlags Flags, int32 InputIndex, TAttributes<bConst>& Out)
	{
		if (EnumHasAnyFlags(Flags, EFlags::Density) && !ResolveOne<bConst, float>(Context, Metadata, TEXT("Density Attribute Name"), Settings.DensityAttributeName, TEXT("Float"), InputIndex, Out.Density)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::PositionZ) && !ResolveOne<bConst, float>(Context, Metadata, TEXT("Z Attribute Name"), Settings.ZAttributeName, TEXT("Float"), InputIndex, Out.Z)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::Bounds))
		{
			if (!ResolveOne<bConst, FVector>(Context, Metadata, TEXT("Bounds Min Attribute Name"), Settings.BoundsMinAttributeName, TEXT("Vector"), InputIndex, Out.BoundsMin)) return false;
			if (!ResolveOne<bConst, FVector>(Context, Metadata, TEXT("Bounds Max Attribute Name"), Settings.BoundsMaxAttributeName, TEXT("Vector"), InputIndex, Out.BoundsMax)) return false;
		}
		if (EnumHasAnyFlags(Flags, EFlags::Position) && !ResolveOne<bConst, FVector>(Context, Metadata, TEXT("Position Attribute Name"), Settings.PositionAttributeName, TEXT("Vector"), InputIndex, Out.Position)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::Rotation) && !ResolveOne<bConst, FQuat>(Context, Metadata, TEXT("Rotation Attribute Name"), Settings.RotationAttributeName, TEXT("Quaternion"), InputIndex, Out.Rotation)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::Scale) && !ResolveOne<bConst, FVector>(Context, Metadata, TEXT("Scale Attribute Name"), Settings.ScaleAttributeName, TEXT("Vector"), InputIndex, Out.Scale)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::Color) && !ResolveOne<bConst, FVector4>(Context, Metadata, TEXT("Color Attribute Name"), Settings.ColorAttributeName, TEXT("Vector4"), InputIndex, Out.Color)) return false;
		if (EnumHasAnyFlags(Flags, EFlags::Steepness) && !ResolveOne<bConst, float>(Context, Metadata, TEXT("Steepness Attribute Name"), Settings.SteepnessAttributeName, TEXT("Float"), InputIndex, Out.Steepness)) return false;
		return true;
	}

	static void Capture(UPCGBasePointData& Points, const UPCGUtilsCaptureRestorePointPropertySettings& Settings,
		const TAttributes<false>& Attributes)
	{
		const int32 NumPoints = Points.GetNumPoints();
		const auto Entries = Points.GetConstMetadataEntryValueRange();

		if (Attributes.Density)
		{
			auto Values = Points.GetDensityValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Attributes.Density->SetValue(Entries[Index], Values[Index]);
			if (Settings.bSetDensity) Values.Set(Settings.DensityValue);
		}
		if (Attributes.Steepness)
		{
			const auto Values = Points.GetConstSteepnessValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Attributes.Steepness->SetValue(Entries[Index], Values[Index]);
		}
		if (Attributes.Color)
		{
			const auto Values = Points.GetConstColorValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Attributes.Color->SetValue(Entries[Index], Values[Index]);
		}
		if (Attributes.BoundsMin && Attributes.BoundsMax)
		{
			auto MinValues = Points.GetBoundsMinValueRange();
			auto MaxValues = Points.GetBoundsMaxValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				Attributes.BoundsMin->SetValue(Entries[Index], MinValues[Index]);
				Attributes.BoundsMax->SetValue(Entries[Index], MaxValues[Index]);
			}
			if (Settings.bSetBounds)
			{
				const FVector Extents(Settings.BoundsExtent);
				MinValues.Set(-Extents);
				MaxValues.Set(Extents);
			}
		}
		if (Attributes.Position || Attributes.Z || Attributes.Rotation || Attributes.Scale)
		{
			// Every transform part is stored before Set Z changes anything, so Position holds the original Z.
			auto Values = Points.GetTransformValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				FTransform Transform = Values[Index];
				FVector Location = Transform.GetLocation();
				if (Attributes.Position) Attributes.Position->SetValue(Entries[Index], Location);
				if (Attributes.Z) Attributes.Z->SetValue(Entries[Index], static_cast<float>(Location.Z));
				if (Attributes.Rotation) Attributes.Rotation->SetValue(Entries[Index], Transform.GetRotation());
				if (Attributes.Scale) Attributes.Scale->SetValue(Entries[Index], Transform.GetScale3D());
				if (Attributes.Z && Settings.bSetZ)
				{
					Location.Z = Settings.ZValue;
					Transform.SetLocation(Location);
					Values[Index] = Transform;
				}
			}
		}
	}

	static void Restore(UPCGBasePointData& Points, const TAttributes<true>& Attributes)
	{
		const int32 NumPoints = Points.GetNumPoints();
		const auto Entries = Points.GetConstMetadataEntryValueRange();

		if (Attributes.Density)
		{
			auto Values = Points.GetDensityValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Values[Index] = Attributes.Density->GetValueFromItemKey(Entries[Index]);
		}
		if (Attributes.Steepness)
		{
			auto Values = Points.GetSteepnessValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Values[Index] = Attributes.Steepness->GetValueFromItemKey(Entries[Index]);
		}
		if (Attributes.Color)
		{
			auto Values = Points.GetColorValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index) Values[Index] = Attributes.Color->GetValueFromItemKey(Entries[Index]);
		}
		if (Attributes.BoundsMin && Attributes.BoundsMax)
		{
			auto MinValues = Points.GetBoundsMinValueRange();
			auto MaxValues = Points.GetBoundsMaxValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				MinValues[Index] = Attributes.BoundsMin->GetValueFromItemKey(Entries[Index]);
				MaxValues[Index] = Attributes.BoundsMax->GetValueFromItemKey(Entries[Index]);
			}
		}
		if (Attributes.Position || Attributes.Z || Attributes.Rotation || Attributes.Scale)
		{
			// Position first, then Z: with both chosen, the Z attribute decides the height.
			auto Values = Points.GetTransformValueRange();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				FTransform Transform = Values[Index];
				FVector Location = Transform.GetLocation();
				if (Attributes.Position) Location = Attributes.Position->GetValueFromItemKey(Entries[Index]);
				if (Attributes.Z) Location.Z = Attributes.Z->GetValueFromItemKey(Entries[Index]);
				Transform.SetLocation(Location);
				if (Attributes.Rotation) Transform.SetRotation(Attributes.Rotation->GetValueFromItemKey(Entries[Index]));
				if (Attributes.Scale) Transform.SetScale3D(Attributes.Scale->GetValueFromItemKey(Entries[Index]));
				Values[Index] = Transform;
			}
		}
	}
}

void UPCGUtilsCaptureRestorePointPropertySettings::PostLoad()
{
	Super::PostLoad();
	if (!bUsesPropertyFlags)
	{
		// Saved with one property: it becomes the one flag, and its Set Value pair moves to that property's pair.
		const EPCGUtilsCapturedPointProperties Flag = PCGUtilsCaptureRestore::FlagFromLegacy(Property);
		Properties = static_cast<int32>(Flag);
		switch (Flag)
		{
		case EPCGUtilsCapturedPointProperties::Density: bSetDensity = bSetValue; DensityValue = SetValue; break;
		case EPCGUtilsCapturedPointProperties::PositionZ: bSetZ = bSetValue; ZValue = SetValue; break;
		case EPCGUtilsCapturedPointProperties::Bounds: bSetBounds = bSetValue; BoundsExtent = SetValue; break;
		default: break;
		}
		bUsesPropertyFlags = true;
	}
}

void UPCGUtilsCaptureRestorePointPropertySettings::Configure(EPCGUtilsPointPropertyOperation InOperation,
	EPCGUtilsCapturedPointProperties InProperties)
{
	Operation = InOperation;
	Properties = static_cast<int32>(InProperties);
	bUsesPropertyFlags = true;
}

TArray<FPCGPinProperties> UPCGUtilsCaptureRestorePointPropertySettings::InputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point)};
}

TArray<FPCGPinProperties> UPCGUtilsCaptureRestorePointPropertySettings::OutputPinProperties() const
{
	return {FPCGPinProperties(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point)};
}

FString UPCGUtilsCaptureRestorePointPropertySettings::GetAdditionalTitleInformation() const
{
	// One property is already in the title. Several are listed here; none is worth saying.
	const EPCGUtilsCapturedPointProperties Flags = GetProperties();
	const int32 Count = FMath::CountBits(static_cast<uint32>(Flags));
	if (Count == 1)
	{
		return FString();
	}
	return Count == 0 ? FString(TEXT("None")) : PCGUtilsCaptureRestore::JoinFlagNames(Flags);
}

#if WITH_EDITOR
FName UPCGUtilsCaptureRestorePointPropertySettings::GetDefaultNodeName() const
{
	return FName(*GetDefaultNodeTitle().ToString().Replace(TEXT(" "), TEXT("")));
}

FText UPCGUtilsCaptureRestorePointPropertySettings::GetDefaultNodeTitle() const
{
	const EPCGUtilsCapturedPointProperties Flags = GetProperties();
	const FText Subject = FMath::CountBits(static_cast<uint32>(Flags)) == 1
		? PCGUtilsCaptureRestore::FlagText(Flags) : LOCTEXT("Several", "Properties");
	return FText::Format(Operation == EPCGUtilsPointPropertyOperation::Capture
		? LOCTEXT("CaptureTitle", "Capture {0}") : LOCTEXT("RestoreTitle", "Restore {0}"), Subject);
}

FText UPCGUtilsCaptureRestorePointPropertySettings::GetNodeTooltipText() const
{
	return Operation == EPCGUtilsPointPropertyOperation::Capture
		? LOCTEXT("CaptureTip", "Stores the chosen point properties in point attributes, one attribute name per property, and can then set Density, Z or Bounds to a new value. Restore with the same Properties and names puts them back.")
		: LOCTEXT("RestoreTip", "Writes the chosen point properties back from the attributes a Capture node stored, then deletes those attributes (unless told to keep them).");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGUtilsCaptureRestorePointPropertySettings::GetPreconfiguredInfo() const
{
	// Two aliases per property, Capture then Restore, in the order of EAlias. Each is this node with one flag set;
	// more flags can be switched on in the node's Properties.
	TArray<FPCGPreConfiguredSettingsInfo> Infos;
	int32 Index = 0;
	for (const EPCGUtilsCapturedPointProperties Flag : PCGUtilsCaptureRestore::OrderedFlags)
	{
		const FText Name = PCGUtilsCaptureRestore::FlagText(Flag);
		Infos.Emplace(Index++, FText::Format(LOCTEXT("CaptureAlias", "Capture {0}"), Name),
			FText::Format(LOCTEXT("CaptureAliasTip", "Stores each point's {0} in a point attribute. More properties can be added in the node's Properties."), Name));
		Infos.Emplace(Index++, FText::Format(LOCTEXT("RestoreAlias", "Restore {0}"), Name),
			FText::Format(LOCTEXT("RestoreAliasTip", "Writes each point's {0} back from the attribute Capture {0} stored, and deletes the attribute."), Name));
	}
	return PCGUtilsPaletteSearch::WithClassKeywords(this, Infos);
}

void UPCGUtilsCaptureRestorePointPropertySettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& Info)
{
	const int32 Index = Info.PreconfiguredIndex;
	if (!ensureMsgf(Index >= 0 && Index < static_cast<int32>(PCGUtilsCaptureRestore::EAlias::Count),
		TEXT("Unknown Capture/Restore Point Property preconfiguration index: %d"), Index))
	{
		return;
	}
	Configure((Index % 2) == 0 ? EPCGUtilsPointPropertyOperation::Capture : EPCGUtilsPointPropertyOperation::Restore,
		PCGUtilsCaptureRestore::OrderedFlags[Index / 2]);
}
#endif

FPCGElementPtr UPCGUtilsCaptureRestorePointPropertySettings::CreateElement() const
{
	return MakeShared<FPCGUtilsCaptureRestorePointPropertyElement>();
}

bool FPCGUtilsCaptureRestorePointPropertyElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGUtilsCaptureRestorePointPropertyElement::ExecuteInternal);
	const UPCGUtilsCaptureRestorePointPropertySettings* Settings = Context->GetInputSettings<UPCGUtilsCaptureRestorePointPropertySettings>();
	check(Settings);

	const EPCGUtilsCapturedPointProperties Flags = Settings->GetProperties();
	const bool bCapture = Settings->GetOperation() == EPCGUtilsPointPropertyOperation::Capture;
	const TArray<PCGUtilsCaptureRestore::FNamedAttribute> Names = PCGUtilsCaptureRestore::GatherNames(*Settings, Flags);
	// A bad name is the node's fault, not one input's: say it once and pass everything through.
	const bool bNamesValid = PCGUtilsCaptureRestore::ValidateNames(Context, Names);

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];
		const UPCGBasePointData* InputPoints = Cast<const UPCGBasePointData>(Input.Data);
		if (!InputPoints)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("InvalidInput", "Capture/Restore: input {0} is not point data and was skipped."),
				FText::AsNumber(InputIndex)), Context);
			continue;
		}

		// Until the work succeeds the output is the input itself, unmodified.
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
		if (!bNamesValid || Names.IsEmpty())
		{
			continue;
		}

		// Always point array data, whatever class came in (a legacy UPCGPointData breaks nodes downstream).
		UPCGBasePointData* OutputPoints = PCGUtilsPointArray::DuplicateAsPointArray(Context, InputPoints);
		check(OutputPoints);
		// Materialize inherited metadata so restore can remove temporary attributes from the output.
		PCGUtilsPointArray::FlattenPoints(OutputPoints);
		UPCGMetadata* Metadata = OutputPoints->MutableMetadata();

		if (bCapture)
		{
			PCGUtilsCaptureRestore::TAttributes<false> Attributes;
			if (!PCGUtilsCaptureRestore::ResolveAttributes<false>(Context, Metadata, *Settings, Flags, InputIndex, Attributes))
			{
				continue;
			}
			// Points with no metadata still need distinct entries for their captured values.
			for (int64& Entry : OutputPoints->GetMetadataEntryValueRange())
			{
				Metadata->InitializeOnSet(Entry);
			}
			PCGUtilsCaptureRestore::Capture(*OutputPoints, *Settings, Attributes);
		}
		else
		{
			PCGUtilsCaptureRestore::TAttributes<true> Attributes;
			if (!PCGUtilsCaptureRestore::ResolveAttributes<true>(Context, static_cast<const UPCGMetadata*>(Metadata), *Settings, Flags, InputIndex, Attributes))
			{
				continue;
			}
			PCGUtilsCaptureRestore::Restore(*OutputPoints, Attributes);
			if (Settings->bDeleteAttributesAfterRestore)
			{
				for (const PCGUtilsCaptureRestore::FNamedAttribute& Named : Names)
				{
					Metadata->DeleteAttribute(Named.AttributeName);
				}
			}
		}

		Output.Data = OutputPoints;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
