// Copyright Max Harris

#include "Elements/Points/PCGPaintPoints.h"
#include "Points/PCGUtilsPointArray.h"
#include "Data/PCGPointArrayData.h"

#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Target/PCGUtilsPainterPointsTarget.h"
#include "Target/PCGUtilsPainterTarget.h"

#include "Data/PCGBasePointData.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsSettingsCategories.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPaintPoints)

#define LOCTEXT_NAMESPACE "PCGPaintPoints"

// Named, not anonymous: anonymous namespaces are module-wide in a unity blob, and this module already has a
// file-scope `using namespace` exposing generic helper names (GetWriteChannels, PainterPin, ...).
namespace PCGPaintPointsPrivate
{
	const FName PaintPointsPainterPin = TEXT("Painter");

	EPCGUtilsDynMeshPainterColorChannel PaintPointsWriteChannels(const FGeometryScriptColorFlags& Flags)
	{
		EPCGUtilsDynMeshPainterColorChannel Channels = EPCGUtilsDynMeshPainterColorChannel::None;
		if (Flags.bRed) Channels |= EPCGUtilsDynMeshPainterColorChannel::Red;
		if (Flags.bGreen) Channels |= EPCGUtilsDynMeshPainterColorChannel::Green;
		if (Flags.bBlue) Channels |= EPCGUtilsDynMeshPainterColorChannel::Blue;
		if (Flags.bAlpha) Channels |= EPCGUtilsDynMeshPainterColorChannel::Alpha;
		return Channels;
	}

	/** World-space sample position and normal per point, from the Sample Position settings. */
	void ComputePaintPointsSamples(
		const UPCGPaintPointsSettings& Settings, const UPCGBasePointData& Points,
		TArray<FVector>& OutPositions, TArray<FVector>& OutNormals)
	{
		const int32 NumPoints = Points.GetNumPoints();
		OutPositions.SetNumUninitialized(NumPoints);
		OutNormals.SetNumUninitialized(NumPoints);

		const auto Transforms = Points.GetConstTransformValueRange();
		const auto BoundsMins = Points.GetConstBoundsMinValueRange();
		const auto BoundsMaxs = Points.GetConstBoundsMaxValueRange();
		const bool bBoundsRelative = Settings.SamplePosition == EPCGPaintPointsSamplePosition::BoundsRelative;

		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			const FTransform& Transform = Transforms[Index];
			FVector Local = FVector::ZeroVector;
			if (bBoundsRelative)
			{
				// A zero-size box as the "fitted" bounds makes the translation the chosen anchor itself, exactly as
				// Painter | Axis Gradient resolves its Origin Alignment. Disabled axes stay at the pivot (0).
				Settings.SampleAlignment.Process(
					FBox(BoundsMins[Index], BoundsMaxs[Index]), FBox(FVector::ZeroVector, FVector::ZeroVector), Local);
			}
			OutPositions[Index] = Transform.TransformPosition(Local);
			OutNormals[Index] = Transform.GetRotation().GetUpVector();
		}
	}

	FVector4f ToPaintVector4f(float Value) { return FVector4f(Value, Value, Value, Value); }
	FVector4f ToPaintVector4f(const FVector2D& Value) { return FVector4f(Value.X, Value.Y, 0.0f, 0.0f); }
	FVector4f ToPaintVector4f(const FVector& Value) { return FVector4f(Value.X, Value.Y, Value.Z, 0.0f); }
	FVector4f ToPaintVector4f(const FVector4& Value) { return FVector4f(Value.X, Value.Y, Value.Z, Value.W); }

	template <typename T>
	T FromPaintVector4f(const FVector4f& Value, int32 FloatChannel);

	template <>
	float FromPaintVector4f<float>(const FVector4f& Value, int32 FloatChannel) { return Value[FloatChannel]; }
	template <>
	FVector2D FromPaintVector4f<FVector2D>(const FVector4f& Value, int32) { return FVector2D(Value.X, Value.Y); }
	template <>
	FVector FromPaintVector4f<FVector>(const FVector4f& Value, int32) { return FVector(Value.X, Value.Y, Value.Z); }
	template <>
	FVector4 FromPaintVector4f<FVector4>(const FVector4f& Value, int32) { return FVector4(Value.X, Value.Y, Value.Z, Value.W); }

	/**
	 * Writes the Painter values to Output's attribute (or property) as T. Channels a color value leaves undefined keep
	 * the existing value when the destination already has type T, otherwise 0.
	 */
	template <typename T>
	bool WritePaintPointsAttribute(
		FPCGContext* Context, UPCGBasePointData* Output, FName Name, int32 FloatChannel,
		TConstArrayView<FPCGUtilsDynMeshPainterValue> Values, int32 InputIndex)
	{
		const int32 NumPoints = Output->GetNumPoints();

		TArray<T> Existing;
		{
			FPCGAttributePropertyInputSelector ReadSelector;
			ReadSelector.Update(Name.ToString());
			TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Output, ReadSelector, /*bQuiet=*/true);
			TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Output, ReadSelector);
			if (Accessor.IsValid() && Keys.IsValid() && Keys->GetNum() == NumPoints
				&& Accessor->GetUnderlyingType() == static_cast<int16>(PCG::Private::MetadataTypes<T>::Id))
			{
				if (!PCGAttributeAccessorHelpers::ExtractAllValues(Accessor.Get(), Keys.Get(), Existing, EPCGAttributeAccessorFlags::StrictType)
					|| Existing.Num() != NumPoints)
				{
					Existing.Reset();
				}
			}
		}

		TArray<T> OutValues;
		OutValues.SetNum(NumPoints);
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			FVector4f Resolved = Existing.IsEmpty() ? FVector4f::Zero() : ToPaintVector4f(Existing[Index]);
			PCGUtilsDynMeshPainters::ResolveValueToColor(Values[Index], EPCGUtilsDynMeshPainterColorChannel::All, Resolved);
			OutValues[Index] = FromPaintVector4f<T>(Resolved, FloatChannel);
		}

		FPCGAttributePropertyOutputSelector WriteSelector;
		WriteSelector.Update(Name.ToString());
		if (WriteSelector.GetSelection() == EPCGAttributePropertySelection::Attribute)
		{
			FPCGMetadataDomain* Domain = Output->MutableMetadata() ? Output->MutableMetadata()->GetMetadataDomainFromSelector(WriteSelector) : nullptr;
			if (!Domain || !Domain->FindOrCreateAttribute<T>(WriteSelector.GetAttributeName(), T{}, /*bAllowsInterpolation=*/true,
				/*bOverrideParent=*/true, /*bOverwriteIfTypeMismatch=*/true))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("CreateAttributeFailed",
					"Point | Paint: input {0}: could not create the attribute '{1}' (Output Attribute). Use a valid point attribute name. The input has no output."),
					FText::AsNumber(InputIndex), FText::FromName(Name)), Context);
				return false;
			}
		}

		if (NumPoints == 0)
		{
			return true; // The attribute exists for downstream nodes; there is nothing to write.
		}

		TUniquePtr<IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateAccessor(Output, WriteSelector);
		TUniquePtr<IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateKeys(Output, WriteSelector);
		if (!Accessor.IsValid() || !Keys.IsValid())
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoWriteAccessor",
				"Point | Paint: input {0}: '{1}' (Output Attribute) is not a writable point attribute or property. The input has no output."),
				FText::AsNumber(InputIndex), FText::FromName(Name)), Context);
			return false;
		}
		if (Keys->GetNum() != NumPoints)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WriteKeyCount",
				"Point | Paint: input {0}: '{1}' (Output Attribute) has {2} entries but the data has {3} points; it must be a per-point attribute, not @Data. The input has no output."),
				FText::AsNumber(InputIndex), FText::FromName(Name), FText::AsNumber(Keys->GetNum()), FText::AsNumber(NumPoints)), Context);
			return false;
		}
		if (!Accessor->SetRange<T>(OutValues, 0, *Keys, EPCGAttributeAccessorFlags::AllowBroadcastAndConstructible))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("WriteFailed",
				"Point | Paint: input {0}: could not write the values to '{1}' (Output Attribute); a point property must accept the chosen Attribute Type. The input has no output."),
				FText::AsNumber(InputIndex), FText::FromName(Name)), Context);
			return false;
		}
		return true;
	}
}

UPCGPaintPointsSettings::UPCGPaintPointsSettings()
{
	// Center X and Y, bottom Z: the usual ground contact of a placed point.
	SampleAlignment.JustifyX.To = EPCGUtilsJustifyTo::Center;
	SampleAlignment.JustifyY.To = EPCGUtilsJustifyTo::Center;
	SampleAlignment.JustifyZ.To = EPCGUtilsJustifyTo::Min;
}

#if WITH_EDITOR
FText UPCGPaintPointsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Point | Paint");
}

FText UPCGPaintPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Evaluates one Painter per point and writes the result to the point's $Color (limited to Write Channels) or to a "
		"Float / Vector2 / Vector / Vector4 attribute. Each point is sampled at its position, or at a point of its bounds "
		"(Bounds Relative), with its up axis as the normal. Painters that need mesh triangles or DynMesh vertex IDs "
		"(By Vertex ID, Random Value By Mesh Island, Selection Switch / From Selection, Blur with Keep Islands Separate) "
		"fail with an error. The output is the input with only the painted values changed.");
}

EPCGSettingsType UPCGPaintPointsSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Points);
}
#endif

FString UPCGPaintPointsSettings::GetAdditionalTitleInformation() const
{
	// The default destination ($Color) needs no subtitle; an attribute is what someone reads the graph to check.
	return Output == EPCGPaintPointsOutput::Attribute ? OutputAttribute.ToString() : FString();
}

TArray<FPCGPinProperties> UPCGPaintPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& InPin = Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point);
	InPin.SetRequiredPin();
#if WITH_EDITOR
	InPin.Tooltip = LOCTEXT("InPinTooltip", "Points to paint. Each data is painted on its own and emitted on Out.");
#endif
	FPCGPinProperties& PaintPointsPin = Pins.Emplace_GetRef(
		PCGPaintPointsPrivate::PaintPointsPainterPin, FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId(), false, false);
	PaintPointsPin.SetRequiredPin();
#if WITH_EDITOR
	PaintPointsPin.Tooltip = LOCTEXT("PainterPinTooltip", "The one Painter evaluated at every point.");
#endif
	return Pins;
}

TArray<FPCGPinProperties> UPCGPaintPointsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point);
	return Pins;
}

FPCGElementPtr UPCGPaintPointsSettings::CreateElement() const
{
	return MakeShared<FPCGPaintPointsElement>();
}

bool FPCGPaintPointsElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGPaintPointsElement::ExecuteInternal);
	using namespace PCGPaintPointsPrivate;

	const UPCGPaintPointsSettings* Settings = Context->GetInputSettings<UPCGPaintPointsSettings>();
	check(Settings);

	const UPCGUtilsDynMeshPainterFactoryData* Painter = nullptr;
	if (!PCGUtilsDynMeshPainterFactories::GetSinglePainter(Context, PaintPointsPainterPin, Painter, /*bRequired=*/true))
	{
		return true;
	}

	const bool bToAttribute = Settings->Output == EPCGPaintPointsOutput::Attribute;
	if (bToAttribute && Settings->OutputAttribute.IsNone())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("OutputAttributeNone",
			"Point | Paint: Output is Attribute but Output Attribute is None. Name the attribute to write."), Context);
		return true;
	}

	const EPCGUtilsDynMeshPainterColorChannel WriteChannels = PaintPointsWriteChannels(Settings->WriteChannels);
	if (!bToAttribute && WriteChannels == EPCGUtilsDynMeshPainterColorChannel::None)
	{
		PCGLog::LogWarningOnGraph(LOCTEXT("NoWriteChannels",
			"Point | Paint: Output is $Color but Write Channels has no channel enabled, so no color changes."), Context);
	}

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];
		const UPCGBasePointData* InPoints = Cast<const UPCGBasePointData>(Input.Data);
		if (!InPoints)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotPoints",
				"Point | Paint: input {0} on pin 'In' is {1}, expected point data. It has no output."),
				FText::AsNumber(InputIndex),
				FText::FromString(Input.Data ? Input.Data->GetClass()->GetName() : TEXT("null"))), Context);
			continue;
		}

		const int32 NumPoints = InPoints->GetNumPoints();
		TArray<FPCGUtilsDynMeshPainterValue> Values;
		if (NumPoints > 0)
		{
			TArray<FVector> Positions;
			TArray<FVector> Normals;
			ComputePaintPointsSamples(*Settings, *InPoints, Positions, Normals);

			FPCGUtilsPainterPointsTarget Target(Context, InPoints, Positions, Normals, InputIndex, Inputs.Num());
			Values.SetNum(NumPoints);
			const bool bPainted = PCGUtilsPainter::EvaluatePainterGraph(Target, Painter, nullptr, Context,
				[&Values](int32 VertexID, const FPCGUtilsDynMeshPainterValue& Value)
				{
					if (Values.IsValidIndex(VertexID))
					{
						Values[VertexID] = Value;
					}
				});
			if (!bPainted)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PaintFailed",
					"Point | Paint: input {0} ({1} points) was not painted because its Painter failed on it (the error above "
					"names the reason). It has no output."),
					FText::AsNumber(InputIndex), FText::AsNumber(NumPoints)), Context);
				continue;
			}
		}

		// The output is the input: duplicating keeps every point property, every metadata domain (@Data included)
		// and the target actor, and copying the tagged data keeps its tags. Only the painted values change below.
		UPCGBasePointData* OutPoints = PCGUtilsPointArray::DuplicateAsPointArray(Context, InPoints);
		if (!OutPoints)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("DuplicateFailed",
				"Point | Paint: input {0} could not be copied. It has no output."), FText::AsNumber(InputIndex)), Context);
			continue;
		}

		{
			if (!bToAttribute)
			{
				OutPoints->AllocateProperties(EPCGPointNativeProperties::Color);
				auto Colors = OutPoints->GetColorValueRange();
				const FLinearColor& Base = Settings->ConstantBaseColor;
				const bool bExisting = Settings->BaseColorMode == EPCGPaintPointsBaseColor::Existing;
				for (int32 Index = 0; Index < NumPoints; ++Index)
				{
					const FVector4 Start = bExisting ? Colors[Index] : FVector4(Base.R, Base.G, Base.B, Base.A);
					FVector4f Color(Start.X, Start.Y, Start.Z, Start.W);
					PCGUtilsDynMeshPainters::ResolveValueToColor(Values[Index], WriteChannels, Color);
					Colors[Index] = FVector4(Color.X, Color.Y, Color.Z, Color.W);
				}
			}
			else
			{
				const int32 FloatChannel = static_cast<int32>(Settings->FloatChannel);
				bool bWritten = false;
				switch (Settings->AttributeType)
				{
				case EPCGPaintPointsAttributeType::Float:
					bWritten = WritePaintPointsAttribute<float>(Context, OutPoints, Settings->OutputAttribute, FloatChannel, Values, InputIndex);
					break;
				case EPCGPaintPointsAttributeType::Vector2:
					bWritten = WritePaintPointsAttribute<FVector2D>(Context, OutPoints, Settings->OutputAttribute, FloatChannel, Values, InputIndex);
					break;
				case EPCGPaintPointsAttributeType::Vector:
					bWritten = WritePaintPointsAttribute<FVector>(Context, OutPoints, Settings->OutputAttribute, FloatChannel, Values, InputIndex);
					break;
				case EPCGPaintPointsAttributeType::Vector4:
				default:
					bWritten = WritePaintPointsAttribute<FVector4>(Context, OutPoints, Settings->OutputAttribute, FloatChannel, Values, InputIndex);
					break;
				}
				if (!bWritten)
				{
					continue;
				}
			}
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
		Output.Data = OutPoints;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
