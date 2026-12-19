// Copyright Max Harris

#include "Elements/Painters/PCGDynMeshAxisGradientPainter.h"
#include "PCGUtilsCustomVersion.h"
#include "PCGUtilsSettingsBase.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Details/PCGUtilsInputShorthands.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "PCGContext.h"
#include "PCGNode.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshAxisGradientPainter"

namespace PCGUtilsAxisGradientBounds
{
	double FarthestCornerDistance(const FBox& Box, const FVector& Origin, const FVector& Axis, EPCGUtilsGradientShape Shape)
	{
		if (!Box.IsValid || Shape == EPCGUtilsGradientShape::Linear)
		{
			return 0.0;
		}
		// Distance to the origin (or to a line) is convex, so its maximum over the box is at a corner.
		double Farthest = 0.0;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector Point((Corner & 1) ? Box.Max.X : Box.Min.X, (Corner & 2) ? Box.Max.Y : Box.Min.Y, (Corner & 4) ? Box.Max.Z : Box.Min.Z);
			const FVector Delta = Point - Origin;
			const double Distance = Shape == EPCGUtilsGradientShape::Radial
				? Delta.Size()
				: (Delta - Axis * FVector::DotProduct(Delta, Axis)).Size();
			Farthest = FMath::Max(Farthest, Distance);
		}
		return Farthest;
	}
}

namespace
{
	class FAxisGradientPainterOperation final : public FPCGUtilsDynMeshPainterOperation
	{
	public:
		explicit FAxisGradientPainterOperation(const UPCGDynMeshAxisGradientPainterFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) override
		{
			if (!FPCGUtilsDynMeshPainterOperation::Initialize(InPainterContext) || !Factory)
			{
				return false;
			}
			const EPCGUtilsGradientShape Shape = Factory->Shape;
			const bool bNeedsAxis = Shape != EPCGUtilsGradientShape::Radial
				|| Factory->OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative;
			if (bNeedsAxis && Factory->Axis.IsNearlyZero())
			{
				return false;
			}
			if (Shape == EPCGUtilsGradientShape::Linear
				? FMath::IsNearlyEqual(Factory->StartDistance, Factory->EndDistance)
					&& FMath::IsNearlyEqual(Factory->StartOffset, Factory->EndOffset)
				: !(Factory->Radius > Factory->InnerRadius))
			{
				return false;
			}
			// The absolute gradient; Prepare replaces the origin and range when they come from the mesh's bounds.
			bWorld = Factory->CoordinateSpace == EPCGUtilsDynMeshSpace::World;
			Axis = Factory->Axis.GetSafeNormal();
			Origin = Factory->Origin;
			Start = Shape == EPCGUtilsGradientShape::Linear ? Factory->StartDistance : Factory->InnerRadius;
			End = Shape == EPCGUtilsGradientShape::Linear ? Factory->EndDistance : Factory->Radius;
			return true;
		}

		virtual bool Prepare(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) override
		{
			const bool bNeedsBounds = Factory->OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative
				|| Factory->bDistancesRelativeToBounds;
			if (!bNeedsBounds)
			{
				return true;
			}

			// Low and High: where the mesh starts and ends along Axis.
			FBox Bounds(ForceInit);
			double Low = 0.0, High = 0.0;
			MeasureMesh(InPainterContext, Bounds, Low, High);
			if (!Bounds.IsValid)
			{
				return true; // No vertices: nothing will be evaluated.
			}
			if (Factory->OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative)
			{
				// The middle of the mesh, moved along Axis to its bottom, middle or top.
				const double Along = Factory->Alignment == EPCGUtilsJustifyFrom::Max ? High
					: Factory->Alignment == EPCGUtilsJustifyFrom::Center ? 0.5 * (Low + High) : Low;
				const FVector Center = Bounds.GetCenter();
				Origin = Center + Axis * (Along - FVector::DotProduct(Center, Axis));
			}
			if (Factory->bDistancesRelativeToBounds)
			{
				if (Factory->Shape == EPCGUtilsGradientShape::Linear)
				{
					Start = Factory->StartDistance * (High - Low) + Factory->StartOffset;
					End = Factory->EndDistance * (High - Low) + Factory->EndOffset;
				}
				else
				{
					const double Reach = PCGUtilsAxisGradientBounds::FarthestCornerDistance(Bounds, Origin, Axis, Factory->Shape);
					Start = Factory->InnerRadius * Reach;
					End = Factory->Radius * Reach;
				}
				if (FMath::IsNearlyEqual(Start, End, UE_DOUBLE_KINDA_SMALL_NUMBER))
				{
					// A mesh that is flat along Axis, or offsets that cancel the distance on this mesh: a step, not a NaN.
					End = Start + UE_DOUBLE_KINDA_SMALL_NUMBER;
				}
			}
			return true;
		}

		virtual EPCGUtilsDynMeshPainterValueType GetOutputType() const override
		{
			return EPCGUtilsDynMeshPainterValueType::Scalar;
		}

		virtual FPCGUtilsDynMeshPainterValue Evaluate(
			const FPCGUtilsDynMeshPainterSample& Sample) const override
		{
			const FVector& Position = bWorld ? Sample.WorldPosition : Sample.LocalPosition;
			const FVector Delta = Position - Origin;
			double Measured = 0.0;
			switch (Factory->Shape)
			{
			case EPCGUtilsGradientShape::Radial:
				Measured = Delta.Size();
				break;
			case EPCGUtilsGradientShape::Cylindrical:
				Measured = (Delta - Axis * FVector::DotProduct(Delta, Axis)).Size();
				break;
			case EPCGUtilsGradientShape::Linear:
			default:
				Measured = FVector::DotProduct(Delta, Axis);
				break;
			}
			float Value = FMath::Clamp(static_cast<float>((Measured - Start) / (End - Start)), 0.0f, 1.0f);
			Value = (Factory->bInvert ? 1.0f - Value : Value);
			Value = Factory->Remap.Evaluate(Value);
			Value = FMath::Lerp(Factory->GradientStart, Factory->GradientEnd, Value);
			return FPCGUtilsDynMeshPainterValue::MakeScalar(Value);
		}

	private:
		/**
		 * The whole mesh in the gradient's coordinate space: its axis-aligned box, and the range it covers along Axis. Both
		 * come from the vertices, so a tilted Axis gets the mesh's true ends and not those of the box's corners.
		 */
		void MeasureMesh(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext, FBox& OutBounds, double& OutLow, double& OutHigh) const
		{
			const UE::Geometry::FDynamicMesh3* Mesh = InPainterContext.Mesh;
			if (!Mesh)
			{
				return;
			}
			OutLow = UE_DOUBLE_BIG_NUMBER;
			OutHigh = -UE_DOUBLE_BIG_NUMBER;
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FVector Local = Mesh->GetVertex(VertexID);
				const FVector Position = bWorld ? InPainterContext.LocalToWorld.TransformPosition(Local) : Local;
				OutBounds += Position;
				const double Along = FVector::DotProduct(Position, Axis);
				OutLow = FMath::Min(OutLow, Along);
				OutHigh = FMath::Max(OutHigh, Along);
			}
		}

		TObjectPtr<const UPCGDynMeshAxisGradientPainterFactoryData> Factory;
		bool bWorld = false;
		FVector Origin = FVector::ZeroVector;
		FVector Axis = FVector::UpVector;
		double Start = 0.0;
		double End = 1.0;
	};
}

TSharedPtr<FPCGUtilsDynMeshPainterOperation>
UPCGDynMeshAxisGradientPainterFactoryData::CreateOperationInternal() const
{
	return MakeShared<FAxisGradientPainterOperation>(this);
}

void UPCGDynMeshAxisGradientPainterFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}

	FVector OriginValue = Origin;
	FVector AxisValue = Axis;
	float StartValue = StartDistance;
	float EndValue = EndDistance;
	float GradientStartValue = GradientStart;
	float GradientEndValue = GradientEnd;
	bool bInvertValue = bInvert;
	bool bRelativeValue = bDistancesRelativeToBounds;
	uint8 SpaceValue = static_cast<uint8>(CoordinateSpace);
	uint8 OriginModeValue = static_cast<uint8>(OriginMode);
	// The old Curve asset path slot: empty (as for no curve before) while Remap is Linear, so default graphs keep their key.
	const bool bRemapped = Remap.Falloff != EPCGUtilsFalloff::Linear;
	FString CurvePath = bRemapped ? FString(TEXT("PCGUtilsCurveControls")) : FString();
	Ar << OriginValue << AxisValue << StartValue << EndValue << GradientStartValue << GradientEndValue;
	Ar << bInvertValue << bRelativeValue << SpaceValue << OriginModeValue << CurvePath;
	if (bRemapped)
	{
		Remap.AddToCrc(Ar);
	}
	if (Shape != EPCGUtilsGradientShape::Linear)
	{
		uint8 ShapeValue = static_cast<uint8>(Shape);
		float RadiusValue = Radius;
		float InnerRadiusValue = InnerRadius;
		Ar << ShapeValue << RadiusValue << InnerRadiusValue;
	}

	if (StartOffset != 0.0f || EndOffset != 0.0f)
	{
		float StartOffsetValue = StartOffset;
		float EndOffsetValue = EndOffset;
		Ar << StartOffsetValue << EndOffsetValue;
	}

	if (OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative)
	{
		uint8 AlignmentValue = static_cast<uint8>(Alignment);
		Ar << AlignmentValue;
	}
}

UPCGDynMeshAxisGradientPainterProviderSettings::UPCGDynMeshAxisGradientPainterProviderSettings()
{
#if WITH_EDITORONLY_DATA
	// What an older node that never changed its alignment had: centered in X and Y, on the bottom in Z.
	OriginAlignment_DEPRECATED.JustifyX.To = EPCGUtilsJustifyTo::Center;
	OriginAlignment_DEPRECATED.JustifyY.To = EPCGUtilsJustifyTo::Center;
	OriginAlignment_DEPRECATED.JustifyZ.To = EPCGUtilsJustifyTo::Min;
#endif
}

void UPCGDynMeshAxisGradientPainterProviderSettings::MoveDistancesToRelative()
{
	StartDistanceRelative = StartOffset;
	EndDistanceRelative = EndOffset;
	InnerRadiusRelative = InnerRadius;
	RadiusRelative = Radius;
	// The cm distances were never used as cm, so a switch back to them starts from the defaults.
	const UPCGDynMeshAxisGradientPainterProviderSettings* Defaults = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>();
	StartOffset = Defaults->StartOffset;
	EndOffset = Defaults->EndOffset;
	InnerRadius = Defaults->InnerRadius;
	Radius = Defaults->Radius;
}

EPCGUtilsJustifyFrom UPCGDynMeshAxisGradientPainterProviderSettings::AlignmentAlongAxis(const FPCGUtilsJustificationDetails& PerAxis, const FVector& InAxis)
{
	// The box axis the gradient runs along most decides.
	const FVector Size = InAxis.GetAbs();
	const int32 Main = Size.Z >= Size.X && Size.Z >= Size.Y ? 2 : Size.Y >= Size.X ? 1 : 0;
	const FPCGUtilsSingleJustifyDetails& Detail = Main == 2 ? PerAxis.JustifyZ : Main == 1 ? PerAxis.JustifyY : PerAxis.JustifyX;
	double Fraction = 0.0;
	switch (Detail.To)
	{
	case EPCGUtilsJustifyTo::Min: Fraction = 0.0; break;
	case EPCGUtilsJustifyTo::Max: Fraction = 1.0; break;
	case EPCGUtilsJustifyTo::Custom: Fraction = Detail.ToValue; break;
	case EPCGUtilsJustifyTo::Same:
		Fraction = Detail.From == EPCGUtilsJustifyFrom::Min ? 0.0 : Detail.From == EPCGUtilsJustifyFrom::Max ? 1.0
			: Detail.From == EPCGUtilsJustifyFrom::Custom ? Detail.FromValue : 0.5;
		break;
	default: Fraction = 0.5; break;
	}
	if (InAxis[Main] < 0.0)
	{
		Fraction = 1.0 - Fraction; // The bottom is where the axis comes from.
	}
	return Fraction < 0.25 ? EPCGUtilsJustifyFrom::Min : Fraction > 0.75 ? EPCGUtilsJustifyFrom::Max : EPCGUtilsJustifyFrom::Center;
}

void UPCGDynMeshAxisGradientPainterProviderSettings::PostLoad()
{
	Super::PostLoad();
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}
	const int32 SavedVersion = GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID);
	if (bDistancesRelativeToBounds && SavedVersion < FPCGUtilsCustomVersion::GradientRelativeDistances)
	{
		MoveDistancesToRelative();
	}
#if WITH_EDITORONLY_DATA
	if (SavedVersion < FPCGUtilsCustomVersion::GradientSingleAlignment)
	{
		Alignment = AlignmentAlongAxis(OriginAlignment_DEPRECATED, Axis);
	}
#endif
}

#if WITH_EDITOR
void UPCGDynMeshAxisGradientPainterProviderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName Changed = PropertyChangedEvent.GetMemberPropertyName();
	const bool bModeChanged = Changed == GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, OriginMode);
	if (bModeChanged)
	{
		bDistancesRelativeToBounds = OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative;
	}
	if (bModeChanged
		|| Changed == GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, bDistancesRelativeToBounds)
		|| Changed == GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, bUseAbsoluteDistancesAsOffset))
	{
		// Untouched offsets follow their meaning: nothing added to relative distances, the default range in cm. Typed values stay.
		const UPCGDynMeshAxisGradientPainterProviderSettings* Defaults = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>();
		if (bDistancesRelativeToBounds && bUseAbsoluteDistancesAsOffset)
		{
			if (StartOffset == Defaults->StartOffset && EndOffset == Defaults->EndOffset)
			{
				StartOffset = EndOffset = 0.0f;
			}
		}
		else if (StartOffset == 0.0f && EndOffset == 0.0f)
		{
			StartOffset = Defaults->StartOffset;
			EndOffset = Defaults->EndOffset;
		}
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UPCGDynMeshAxisGradientPainterProviderSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (!InOutNode)
	{
		return;
	}
	const int32 SavedVersion = GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID);
	if (bDistancesRelativeToBounds && SavedVersion < FPCGUtilsCustomVersion::GradientRelativeDistances)
	{
		InOutNode->RenameInputPin(TEXT("StartDistance"), TEXT("StartDistanceRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("EndDistance"), TEXT("EndDistanceRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("InnerRadius"), TEXT("InnerRadiusRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("Radius"), TEXT("RadiusRelative"), /*bInBroadcastUpdate=*/false);
	}
	else if (SavedVersion < FPCGUtilsCustomVersion::GradientSingleAlignment)
	{
		InOutNode->RenameInputPin(TEXT("StartDistance"), TEXT("StartOffset"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("EndDistance"), TEXT("EndOffset"), /*bInBroadcastUpdate=*/false);
	}
}

namespace PCGUtilsAxisGradientPresets
{
	// Palette entries of the one gradient class. Indices are saved in placed nodes' preconfiguration: append only.
	// 0 was the duplicate "Painter | Axis Gradient" entry (withdrawn 2026-12-10; "axis" stays a keyword). A node placed
	// from it applies as Linear, the default case below.
	constexpr int32 AxisGradientPreset = 0;
	constexpr int32 LinearGradientPreset = 1;
	constexpr int32 RadialGradientPreset = 2;
	constexpr int32 CylindricalGradientPreset = 3;
}

FText UPCGDynMeshAxisGradientPainterProviderSettings::GetDefaultNodeTitle() const
{
	switch (Shape)
	{
	case EPCGUtilsGradientShape::Radial: return LOCTEXT("RadialTitle", "Painter | Radial Gradient");
	case EPCGUtilsGradientShape::Cylindrical: return LOCTEXT("CylindricalTitle", "Painter | Cylindrical Gradient");
	case EPCGUtilsGradientShape::Linear:
	default: return LOCTEXT("Title", "Painter | Linear Gradient");
	}
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshAxisGradientPainterProviderSettings::GetPreconfiguredInfo() const
{
	using namespace PCGUtilsAxisGradientPresets;
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{ LinearGradientPreset, LOCTEXT("LinearPresetLabel", "Painter | Linear Gradient"),
			LOCTEXT("LinearPresetTooltip", "A gradient along an axis: 0 at the start, 1 at the end.") },
		{ RadialGradientPreset, LOCTEXT("RadialPresetLabel", "Painter | Radial Gradient"),
			LOCTEXT("RadialPresetTooltip", "A spherical gradient: 0 at Inner Radius from the origin, 1 at Radius.") },
		{ CylindricalGradientPreset, LOCTEXT("CylindricalPresetLabel", "Painter | Cylindrical Gradient"),
			LOCTEXT("CylindricalPresetTooltip", "A cylindrical gradient: 0 at Inner Radius from the line through the origin along Axis, 1 at Radius.") },
	});
}

void UPCGDynMeshAxisGradientPainterProviderSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	using namespace PCGUtilsAxisGradientPresets;
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
	switch (PreconfiguredInfo.PreconfiguredIndex)
	{
	case RadialGradientPreset: Shape = EPCGUtilsGradientShape::Radial; break;
	case CylindricalGradientPreset: Shape = EPCGUtilsGradientShape::Cylindrical; break;
	default: Shape = EPCGUtilsGradientShape::Linear; break;
	}
}

TArray<FPCGSettingsOverridableParam> UPCGDynMeshAxisGradientPainterProviderSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}

void UPCGDynMeshAxisGradientPainterProviderSettings::GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings,
	TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const
{
	Super::GetStaticTrackedKeys(OutKeysToSettings, OutVisitedGraphs);
	PCGUtilsCurveControls::AddStaticTrackedKeys(this, Curve,
		GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, Curve), OutKeysToSettings);
}

FText UPCGDynMeshAxisGradientPainterProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Creates a reusable scalar gradient in DynMesh-local or world space: Linear along an axis, "
		"Radial from the origin or Cylindrical from the line through it along the axis (Inner Radius to Radius). The origin "
		"can sit at the bottom, middle or top of the mesh (Bounds Relative), and the distances can be fractions of the mesh, so a "
		"bottom-to-top or centre-out gradient needs no Bounds From Mesh or math nodes. Remap reshapes the 0..1 result.");
}
#endif

FName UPCGDynMeshAxisGradientPainterProviderSettings::GetMainOutputPin() const
{
	return PCGUtilsDynMeshPainterConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGDynMeshAxisGradientPainterProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId();
}

UPCGUtilsDynMeshFactoryData* UPCGDynMeshAxisGradientPainterProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	const FText NodeLabel = Shape == EPCGUtilsGradientShape::Radial ? LOCTEXT("RadialLabel", "Painter | Radial Gradient")
		: Shape == EPCGUtilsGradientShape::Cylindrical ? LOCTEXT("CylindricalLabel", "Painter | Cylindrical Gradient")
		: LOCTEXT("AxisLabel", "Painter | Linear Gradient");
	// Distances Relative To Bounds has its own distances, so neither set has to be retyped when it is switched.
	const bool bRelative = bDistancesRelativeToBounds;
	const bool bAddOffsets = bRelative && bUseAbsoluteDistancesAsOffset;
	const float UsedStart = bRelative ? StartDistanceRelative : StartOffset;
	const float UsedEnd = bRelative ? EndDistanceRelative : EndOffset;
	const float UsedInner = bRelative ? InnerRadiusRelative : InnerRadius;
	const float UsedRadius = bRelative ? RadiusRelative : Radius;
	const FText Suffix = bRelative ? LOCTEXT("RelativeSuffix", " Relative") : FText::GetEmpty();
	const bool bBoundsOrigin = OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative;
	if ((Shape != EPCGUtilsGradientShape::Radial || bBoundsOrigin) && Axis.IsNearlyZero())
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("ZeroAxis", "{0}: Axis is {1}; expected a non-zero direction."),
			NodeLabel, FText::FromString(Axis.ToString())), InContext);
		return nullptr;
	}
	if (Shape != EPCGUtilsGradientShape::Linear && !(UsedRadius > UsedInner))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("RadiusNotAboveInner", "{0}: Radius{3} is {1} and Inner Radius{3} is {2}; Radius{3} must be greater than Inner Radius{3}."),
			NodeLabel, FText::AsNumber(UsedRadius), FText::AsNumber(UsedInner), Suffix), InContext);
		return nullptr;
	}
	if (bBoundsOrigin && Alignment != EPCGUtilsJustifyFrom::Min && Alignment != EPCGUtilsJustifyFrom::Center && Alignment != EPCGUtilsJustifyFrom::Max)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("InvalidAlignment", "{0}: Origin Alignment is {1}; expected Min, Center or Max."),
			NodeLabel, StaticEnum<EPCGUtilsJustifyFrom>()->GetDisplayNameTextByValue(static_cast<int64>(Alignment))), InContext);
		return nullptr;
	}
	if (Shape == EPCGUtilsGradientShape::Linear && FMath::IsNearlyEqual(UsedStart, UsedEnd)
		&& (!bAddOffsets || FMath::IsNearlyEqual(StartOffset, EndOffset)))
	{
		PCGLog::LogErrorOnGraph(bAddOffsets
			? FText::Format(LOCTEXT("InvalidRangeWithOffsets", "{0}: Start Distance Relative and End Distance Relative are both {1}, and Start Offset and End Offset are both {2}; expected one of the pairs to differ."),
				NodeLabel, FText::AsNumber(UsedStart), FText::AsNumber(StartOffset))
			: bRelative
			? FText::Format(LOCTEXT("InvalidRelativeRange", "{0}: Start Distance Relative and End Distance Relative are both {1}; expected different values."),
				NodeLabel, FText::AsNumber(UsedStart))
			: FText::Format(LOCTEXT("InvalidRange", "{0}: Start Offset and End Offset are both {1}; expected different values."),
				NodeLabel, FText::AsNumber(UsedStart)), InContext);
		return nullptr;
	}

	FPCGUtilsCurveControlsResolved ResolvedRemap;
	FText RemapError;
	if (!PCGUtilsCurveControls::ResolveForExecution(InContext, Curve,
		GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, Curve), ResolvedRemap, RemapError,
		FText::Format(LOCTEXT("RemapLabel", "{0}: Remap"), NodeLabel)))
	{
		PCGLog::LogErrorOnGraph(RemapError, InContext);
		return nullptr;
	}

	UPCGDynMeshAxisGradientPainterFactoryData* Factory = InFactory
		? Cast<UPCGDynMeshAxisGradientPainterFactoryData>(InFactory)
		: PCGUtilsAsyncObjects::NewObject<UPCGDynMeshAxisGradientPainterFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->OriginMode = OriginMode;
	Factory->Alignment = Alignment;
	Factory->Origin = Origin;
	Factory->Axis = Axis.GetSafeNormal();
	Factory->Shape = Shape;
	Factory->Radius = UsedRadius;
	Factory->InnerRadius = UsedInner;
	Factory->bDistancesRelativeToBounds = bDistancesRelativeToBounds;
	Factory->StartDistance = UsedStart;
	Factory->EndDistance = UsedEnd;
	Factory->StartOffset = bAddOffsets ? StartOffset : 0.0f;
	Factory->EndOffset = bAddOffsets ? EndOffset : 0.0f;
	Factory->bInvert = bInvert;
	Factory->CoordinateSpace = CoordinateSpace;
	Factory->GradientStart = GradientStart;
	Factory->GradientEnd = GradientEnd;
	Factory->Remap = MoveTemp(ResolvedRemap);
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
