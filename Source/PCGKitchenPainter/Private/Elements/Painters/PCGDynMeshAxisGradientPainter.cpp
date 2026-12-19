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
	namespace
	{
		/** Distances below this (scaled to the box) count as touching. */
		double AxisGradientTolerance(const FBox& Box)
		{
			return 1e-6 * FMath::Max(1.0, Box.GetSize().GetMax());
		}

		/** Parameter interval [OutNear, OutFar] where Origin + t * Axis is inside Box (grown by Tolerance). */
		bool AxisGradientLineInterval(const FBox& Box, const FVector& Origin, const FVector& Axis, double Tolerance,
			double& OutNear, double& OutFar)
		{
			OutNear = -UE_DOUBLE_BIG_NUMBER;
			OutFar = UE_DOUBLE_BIG_NUMBER;
			// Tolerance only decides whether the line touches; the interval itself is measured on the true box.
			for (int32 I = 0; I < 3; ++I)
			{
				if (FMath::Abs(Axis[I]) < UE_DOUBLE_SMALL_NUMBER)
				{
					if (Origin[I] < Box.Min[I] - Tolerance || Origin[I] > Box.Max[I] + Tolerance)
					{
						return false;
					}
					continue;
				}
				double T0 = (Box.Min[I] - Origin[I]) / Axis[I];
				double T1 = (Box.Max[I] - Origin[I]) / Axis[I];
				if (T0 > T1)
				{
					Swap(T0, T1);
				}
				OutNear = FMath::Max(OutNear, T0);
				OutFar = FMath::Min(OutFar, T1);
			}
			if (OutNear > OutFar)
			{
				// A grazing line (corner or edge contact) can miss by rounding; within tolerance it touches at one point.
				if (OutNear - OutFar > Tolerance)
				{
					return false;
				}
				OutNear = OutFar = 0.5 * (OutNear + OutFar);
			}
			return true;
		}

		/**
		 * The point of Box nearest to the line Origin + t * Axis (squared distance measured perpendicular to Axis).
		 * Exact: the squared distance is a convex quadratic over the box, so its minimum has each coordinate either on
		 * a face (min or max) or free. Each of the 27 face/free combinations is solved and the best feasible one kept.
		 * All-free is skipped: it is only a minimum when the line passes through the box, which the caller rules out.
		 */
		FVector AxisGradientNearestBoxPointToLine(const FBox& Box, const FVector& Origin, const FVector& Axis)
		{
			// Squared perpendicular distance is |M (P - O)|^2 with M = I - A A^T (symmetric, M^2 = M).
			auto Projector = [&Axis](int32 R, int32 C) { return (R == C ? 1.0 : 0.0) - Axis[R] * Axis[C]; };
			auto PerpendicularSquared = [&](const FVector& P)
			{
				const FVector D = P - Origin;
				return (D - Axis * FVector::DotProduct(D, Axis)).SizeSquared();
			};
			const double Tolerance = AxisGradientTolerance(Box);

			FVector Best = Box.GetCenter();
			double BestDistance = UE_DOUBLE_BIG_NUMBER;
			for (int32 Combo = 0; Combo < 27; ++Combo)
			{
				// State per coordinate: 0 = at min, 1 = at max, 2 = free.
				const int32 State[3] = {Combo % 3, (Combo / 3) % 3, Combo / 9};
				int32 Free[3];
				int32 FreeCount = 0;
				FVector P;
				for (int32 I = 0; I < 3; ++I)
				{
					if (State[I] == 2)
					{
						Free[FreeCount++] = I;
						P[I] = 0.0;
					}
					else
					{
						P[I] = State[I] == 0 ? Box.Min[I] : Box.Max[I];
					}
				}
				if (FreeCount == 3)
				{
					continue;
				}

				// Stationary in the free coordinates: (M (P - O))_f = 0 for each free f, i.e.
				// sum over free g of M_fg P_g = (M O)_f - sum over fixed n of M_fn P_n.
				double Rhs[2] = {0.0, 0.0};
				for (int32 K = 0; K < FreeCount; ++K)
				{
					const int32 F = Free[K];
					double Value = 0.0;
					for (int32 I = 0; I < 3; ++I)
					{
						Value += Projector(F, I) * Origin[I];
						if (State[I] != 2)
						{
							Value -= Projector(F, I) * P[I];
						}
					}
					Rhs[K] = Value;
				}
				if (FreeCount == 1)
				{
					const double A = Projector(Free[0], Free[0]);
					if (A < UE_DOUBLE_SMALL_NUMBER)
					{
						continue; // Axis runs along this coordinate: the edge is parallel, its ends are other combinations.
					}
					P[Free[0]] = Rhs[0] / A;
				}
				else if (FreeCount == 2)
				{
					const double A = Projector(Free[0], Free[0]), B = Projector(Free[0], Free[1]), D = Projector(Free[1], Free[1]);
					const double Det = A * D - B * B;
					if (FMath::Abs(Det) < UE_DOUBLE_SMALL_NUMBER)
					{
						continue; // Axis lies in this face's plane: the minimum set reaches the face's edges, covered elsewhere.
					}
					P[Free[0]] = (Rhs[0] * D - B * Rhs[1]) / Det;
					P[Free[1]] = (A * Rhs[1] - B * Rhs[0]) / Det;
				}

				bool bInside = true;
				for (int32 K = 0; K < FreeCount; ++K)
				{
					const int32 F = Free[K];
					bInside &= P[F] >= Box.Min[F] - Tolerance && P[F] <= Box.Max[F] + Tolerance;
				}
				if (!bInside)
				{
					continue;
				}
				const double Distance = PerpendicularSquared(P);
				if (Distance < BestDistance)
				{
					BestDistance = Distance;
					Best = P;
				}
			}
			return Best;
		}
	}

	double Measure(const FBox& Box, const FVector& Origin, const FVector& Axis, ESpanCase* OutCase, FVector* OutLineOrigin)
	{
		if (!Box.IsValid)
		{
			if (OutLineOrigin) { *OutLineOrigin = Origin; }
			if (OutCase) { *OutCase = ESpanCase::Behind; }
			return 0.0;
		}

		const double Tolerance = AxisGradientTolerance(Box);
		FVector LineOrigin = Origin;
		ESpanCase Case = ESpanCase::Direct;
		double Near = 0.0, Far = 0.0;
		if (!AxisGradientLineInterval(Box, LineOrigin, Axis, Tolerance, Near, Far))
		{
			// Slide the origin sideways (perpendicular to Axis) onto the nearest parallel line that touches the box.
			// Sliding perpendicular keeps the origin's position along Axis, so distances still start from it.
			const FVector Nearest = AxisGradientNearestBoxPointToLine(Box, Origin, Axis);
			const FVector Offset = Nearest - Origin;
			LineOrigin = Origin + (Offset - Axis * FVector::DotProduct(Offset, Axis));
			Case = ESpanCase::Shifted;
			if (!AxisGradientLineInterval(Box, LineOrigin, Axis, 4.0 * Tolerance, Near, Far))
			{
				// Only reachable through rounding: the touching line found above runs through Nearest.
				Near = Far = FVector::DotProduct(Offset, Axis);
			}
		}

		if (OutLineOrigin) { *OutLineOrigin = LineOrigin; }
		if (Far <= 0.0)
		{
			if (OutCase) { *OutCase = ESpanCase::Behind; }
			return FMath::Max(0.0, Far - Near);
		}
		if (OutCase) { *OutCase = Case; }
		return Far;
	}

	double FitUnit(const FBox& Box, double AxisSpan, EPCGUtilsScaleToFit Fit, EPCGUtilsJustifyTo Justify, double& OutOffset)
	{
		OutOffset = 0.0;
		if (Fit == EPCGUtilsScaleToFit::Fill) { return AxisSpan; }
		if (Fit == EPCGUtilsScaleToFit::None) { return 1.0; }
		const FVector Size = Box.IsValid ? Box.GetSize() : FVector::ZeroVector;
		const double Unit = Fit == EPCGUtilsScaleToFit::Min ? Size.GetMin()
			: Fit == EPCGUtilsScaleToFit::Max ? Size.GetMax()
			: (Size.X + Size.Y + Size.Z) / 3.0;
		const double Fraction = Justify == EPCGUtilsJustifyTo::Center ? 0.5 : Justify == EPCGUtilsJustifyTo::Max ? 1.0 : 0.0;
		OutOffset = Fraction * (AxisSpan - Unit);
		return Unit;
	}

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
			if (Shape != EPCGUtilsGradientShape::Radial && Factory->Axis.IsNearlyZero())
			{
				return false;
			}
			if (Shape == EPCGUtilsGradientShape::Linear
				? FMath::IsNearlyEqual(Factory->StartDistance, Factory->EndDistance)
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

			const FBox Bounds = MeshBounds(InPainterContext);
			if (!Bounds.IsValid)
			{
				return true; // No vertices: nothing will be evaluated.
			}
			if (Factory->OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative)
			{
				// The aligned point of the box, then Origin as an offset from it.
				FVector Aligned = FVector::ZeroVector;
				Factory->OriginAlignment.Process(Bounds, FBox(FVector::ZeroVector, FVector::ZeroVector), Aligned);
				Origin = Aligned + Factory->Origin;
			}
			if (Factory->bDistancesRelativeToBounds)
			{
				// A flat mesh along the axis has no span; the floor turns the gradient into a step instead of a NaN.
				// Radial and Cylindrical fill to the farthest corner instead of along the axis.
				const bool bLinear = Factory->Shape == EPCGUtilsGradientShape::Linear;
				const double FillLength = bLinear
					? PCGUtilsAxisGradientBounds::Measure(Bounds, Origin, Axis)
					: PCGUtilsAxisGradientBounds::FarthestCornerDistance(Bounds, Origin, Axis, Factory->Shape);
				double Offset = 0.0;
				const double Span = FMath::Max(PCGUtilsAxisGradientBounds::FitUnit(Bounds, FillLength, Factory->RangeFit,
					Factory->RangeJustify, Offset), UE_DOUBLE_KINDA_SMALL_NUMBER);
				Start = Offset + (bLinear ? Factory->StartDistance : Factory->InnerRadius) * Span;
				End = Offset + (bLinear ? Factory->EndDistance : Factory->Radius) * Span;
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
		/** The whole mesh's axis-aligned box in the gradient's coordinate space (exact in world space, not a transformed local box). */
		FBox MeshBounds(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) const
		{
			FBox Bounds(ForceInit);
			const UE::Geometry::FDynamicMesh3* Mesh = InPainterContext.Mesh;
			if (!Mesh)
			{
				return Bounds;
			}
			for (const int32 VertexID : Mesh->VertexIndicesItr())
			{
				const FVector Local = Mesh->GetVertex(VertexID);
				Bounds += bWorld ? InPainterContext.LocalToWorld.TransformPosition(Local) : Local;
			}
			return Bounds;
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

	if (bDistancesRelativeToBounds && (RangeFit != EPCGUtilsScaleToFit::Fill || RangeJustify != EPCGUtilsJustifyTo::Min))
	{
		// Only a non-default fit enters the identity, so every graph saved before Range Fit keeps its cache key.
		uint8 FitValue = static_cast<uint8>(RangeFit);
		uint8 JustifyValue = static_cast<uint8>(RangeJustify);
		Ar << FitValue << JustifyValue;
	}

	if (OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative)
	{
		// Reuse the shared alignment CRC; padding and local transform stay at their zero defaults here.
		FPCGUtilsBoundsRelativeTransformDetails Placement;
		Placement.Alignment = OriginAlignment;
		Placement.AddToCrc(Ar);
	}
}

UPCGDynMeshAxisGradientPainterProviderSettings::UPCGDynMeshAxisGradientPainterProviderSettings()
{
	// Default to the common "ground up" case: centered in X and Y, on the bottom in Z.
	OriginAlignment.JustifyX.To = EPCGUtilsJustifyTo::Center;
	OriginAlignment.JustifyY.To = EPCGUtilsJustifyTo::Center;
	OriginAlignment.JustifyZ.To = EPCGUtilsJustifyTo::Min;
}

void UPCGDynMeshAxisGradientPainterProviderSettings::MoveDistancesToRelative()
{
	StartDistanceRelative = StartDistance;
	EndDistanceRelative = EndDistance;
	InnerRadiusRelative = InnerRadius;
	RadiusRelative = Radius;
	// The cm distances were never used as cm, so a switch back to them starts from the defaults.
	const UPCGDynMeshAxisGradientPainterProviderSettings* Defaults = GetDefault<UPCGDynMeshAxisGradientPainterProviderSettings>();
	StartDistance = Defaults->StartDistance;
	EndDistance = Defaults->EndDistance;
	InnerRadius = Defaults->InnerRadius;
	Radius = Defaults->Radius;
}

void UPCGDynMeshAxisGradientPainterProviderSettings::PostLoad()
{
	Super::PostLoad();
	if (bDistancesRelativeToBounds && !HasAnyFlags(RF_ClassDefaultObject)
		&& GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::GradientRelativeDistances)
	{
		MoveDistancesToRelative();
	}
}

#if WITH_EDITOR
void UPCGDynMeshAxisGradientPainterProviderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGDynMeshAxisGradientPainterProviderSettings, OriginMode))
	{
		bDistancesRelativeToBounds = OriginMode == EPCGUtilsAxisGradientOriginMode::BoundsRelative;
	}
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UPCGDynMeshAxisGradientPainterProviderSettings::ApplyDeprecationBeforeUpdatePins(
	UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins)
{
	Super::ApplyDeprecationBeforeUpdatePins(InOutNode, InputPins, OutputPins);
	if (InOutNode && bDistancesRelativeToBounds
		&& GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::GradientRelativeDistances)
	{
		InOutNode->RenameInputPin(TEXT("StartDistance"), TEXT("StartDistanceRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("EndDistance"), TEXT("EndDistanceRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("InnerRadius"), TEXT("InnerRadiusRelative"), /*bInBroadcastUpdate=*/false);
		InOutNode->RenameInputPin(TEXT("Radius"), TEXT("RadiusRelative"), /*bInBroadcastUpdate=*/false);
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
			LOCTEXT("LinearPresetTooltip", "A gradient along an axis: 0 at Start Distance, 1 at End Distance.") },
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
		"Creates a reusable scalar gradient in DynMesh-local or world space: Linear along an axis (Start to End Distance), "
		"Radial from the origin or Cylindrical from the line through it along the axis (Inner Radius to Radius). The origin "
		"can sit on the mesh's bounding box (Bounds Relative), and the distances can be fractions of the box, so a "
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
	const float UsedStart = bRelative ? StartDistanceRelative : StartDistance;
	const float UsedEnd = bRelative ? EndDistanceRelative : EndDistance;
	const float UsedInner = bRelative ? InnerRadiusRelative : InnerRadius;
	const float UsedRadius = bRelative ? RadiusRelative : Radius;
	const FText Suffix = bRelative ? LOCTEXT("RelativeSuffix", " Relative") : FText::GetEmpty();
	if (Shape != EPCGUtilsGradientShape::Radial && Axis.IsNearlyZero())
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
	if (Shape == EPCGUtilsGradientShape::Linear && FMath::IsNearlyEqual(UsedStart, UsedEnd))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("InvalidRange", "{0}: Start Distance{2} and End Distance{2} are both {1}; expected different values."),
			NodeLabel, FText::AsNumber(UsedStart), Suffix), InContext);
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
	Factory->OriginAlignment = OriginAlignment;
	Factory->Origin = Origin;
	Factory->Axis = Axis.GetSafeNormal();
	Factory->Shape = Shape;
	Factory->Radius = UsedRadius;
	Factory->InnerRadius = UsedInner;
	Factory->bDistancesRelativeToBounds = bDistancesRelativeToBounds;
	Factory->RangeFit = RangeFit;
	Factory->RangeJustify = RangeJustify;
	Factory->StartDistance = UsedStart;
	Factory->EndDistance = UsedEnd;
	Factory->bInvert = bInvert;
	Factory->CoordinateSpace = CoordinateSpace;
	Factory->GradientStart = GradientStart;
	Factory->GradientEnd = GradientEnd;
	Factory->Remap = MoveTemp(ResolvedRemap);
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
