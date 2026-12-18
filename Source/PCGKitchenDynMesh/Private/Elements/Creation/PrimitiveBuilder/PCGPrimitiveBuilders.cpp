// Copyright Max Harris

#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilders.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.h"
#include "PCGUtilsCustomVersion.h"
#include "Utils/PCGLogErrors.h"

#include "PCGContext.h"

#define LOCTEXT_NAMESPACE "PCGPrimitiveBuilders"

namespace
{
	/**
	 * Each node builds the matching Geometry Script options object from its own reflected properties, which
	 * PCG has already resolved any overrides into. The options object is a short-lived carrier for the
	 * Geometry Script call - it exists so the 11 AppendPrimitive() implementations stay the single source of
	 * truth for how a primitive is generated, not to hold settings.
	 */
	template <typename PrimitiveSettingsType>
	PrimitiveSettingsType* MakePrimitiveSettings(
		FPCGContext* InContext, const FGeometryScriptPrimitiveOptions& PrimitiveOptions)
	{
		PrimitiveSettingsType* Result = PCGUtilsAsyncObjects::NewObject<PrimitiveSettingsType>(InContext);
		if (Result)
		{
			Result->PrimitiveOptions = PrimitiveOptions;
		}
		return Result;
	}
}

#if WITH_EDITOR
#define PCG_DEFINE_BUILDER_TEXT(ClassName, Title, Tooltip) \
	FText ClassName::GetDefaultNodeTitle() const { return MakeShapeTitle(LOCTEXT(#ClassName "_Title", Title)); } \
	FText ClassName::GetNodeTooltipText() const { return LOCTEXT(#ClassName "_Tooltip", Tooltip); }

PCG_DEFINE_BUILDER_TEXT(UPCGBoxBuilderSettings, "Builder | Box",
	"A deferred Box: every dimension and step count is an overridable pin. Feed it, with any other Builders, into Create Primitive's Builders pin.")
PCG_DEFINE_BUILDER_TEXT(UPCGSphereBuilderSettings, "Builder | Sphere",
	"A deferred Sphere (LatLong or Box tessellation) with overridable radius and step counts.")
PCG_DEFINE_BUILDER_TEXT(UPCGCapsuleBuilderSettings, "Builder | Capsule",
	"A deferred Capsule with overridable radius, line length, and step counts.")
PCG_DEFINE_BUILDER_TEXT(UPCGCylinderBuilderSettings, "Builder | Cylinder",
	"A deferred Cylinder with overridable radius, height, step counts, and capping.")
PCG_DEFINE_BUILDER_TEXT(UPCGStarBuilderSettings, "Builder | Star",
	"A deferred star prism: tip count, outer and inner radius, height and rotation are overridable pins. The first tip points along +X at Rotation 0; each cap is a fan from a centre vertex.")
PCG_DEFINE_BUILDER_TEXT(UPCGConeBuilderSettings, "Builder | Cone",
	"A deferred Cone or truncated cone with overridable base/top radii, height, and step counts.")
PCG_DEFINE_BUILDER_TEXT(UPCGTorusBuilderSettings, "Builder | Torus",
	"A deferred Torus with overridable major/minor radii, step counts, and revolve options for partial arcs.")
PCG_DEFINE_BUILDER_TEXT(UPCGRectangleBuilderSettings, "Builder | Rectangle",
	"A deferred flat Rectangle with overridable dimensions and subdivision counts.")
PCG_DEFINE_BUILDER_TEXT(UPCGRoundedRectangleBuilderSettings, "Builder | Rounded Rectangle",
	"A deferred flat Rounded Rectangle with overridable dimensions, corner radius, and subdivision counts.")
PCG_DEFINE_BUILDER_TEXT(UPCGDiscBuilderSettings, "Builder | Disc",
	"A deferred Disc, pie wedge, or annulus with overridable radius, angle range, and hole radius.")
PCG_DEFINE_BUILDER_TEXT(UPCGLinearStairsBuilderSettings, "Builder | Linear Stairs",
	"Deferred straight stairs with overridable step size and count.")
PCG_DEFINE_BUILDER_TEXT(UPCGCurvedStairsBuilderSettings, "Builder | Curved Stairs",
	"Deferred curved stairs with overridable step size, inner radius, curve angle, and count.")

#undef PCG_DEFINE_BUILDER_TEXT
#endif // WITH_EDITOR

UPCGCreatePrimitiveSettingsBase* UPCGBoxBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveBoxSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveBoxSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->DimensionX = DimensionX;
		Result->DimensionY = DimensionY;
		Result->DimensionZ = DimensionZ;
		Result->StepsX = StepsX;
		Result->StepsY = StepsY;
		Result->StepsZ = StepsZ;
		Result->Origin = Origin;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGSphereBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveSphereSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveSphereSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->Topology = Topology;
		Result->Radius = Radius;
		Result->StepsPhi = StepsPhi;
		Result->StepsTheta = StepsTheta;
		Result->StepsX = StepsX;
		Result->StepsY = StepsY;
		Result->StepsZ = StepsZ;
		Result->Origin = Origin;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGCapsuleBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveCapsuleSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveCapsuleSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->Radius = Radius;
		Result->LineLength = LineLength;
		Result->HemisphereSteps = HemisphereSteps;
		Result->CircleSteps = CircleSteps;
		Result->SegmentSteps = SegmentSteps;
		Result->Origin = Origin;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGCylinderBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveCylinderSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveCylinderSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->Radius = Radius;
		Result->Height = Height;
		Result->RadialSteps = RadialSteps;
		Result->HeightSteps = HeightSteps;
		Result->bCapped = bCapped;
		Result->Origin = Origin;
	}
	return Result;
}

UPCGUtilsDynMeshFactoryData* UPCGStarBuilderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	auto Fail = [InContext](const FText& Message)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("StarErrorPrefix", "Builder | Star: {0}"), Message), InContext);
		return nullptr;
	};
	if (Points < 3)
	{
		return Fail(FText::Format(LOCTEXT("StarPoints", "Points is {0}; a star needs at least 3."), FText::AsNumber(Points)));
	}
	if (!(OuterRadius > 0.0f))
	{
		return Fail(FText::Format(LOCTEXT("StarOuter", "Outer Radius is {0}; it must be greater than 0."), FText::AsNumber(OuterRadius)));
	}
	if (!(InnerRadius > 0.0f))
	{
		return Fail(FText::Format(LOCTEXT("StarInner", "Inner Radius is {0}; it must be greater than 0."), FText::AsNumber(InnerRadius)));
	}
	if (!(InnerRadius < OuterRadius))
	{
		return Fail(FText::Format(LOCTEXT("StarInnerOuter", "Inner Radius ({0}) must be less than Outer Radius ({1})."),
			FText::AsNumber(InnerRadius), FText::AsNumber(OuterRadius)));
	}
	if (!(Height >= 0.0f))
	{
		return Fail(FText::Format(LOCTEXT("StarHeight", "Height is {0}; it must be 0 or more."), FText::AsNumber(Height)));
	}
	if (HeightSteps < 0)
	{
		return Fail(FText::Format(LOCTEXT("StarHeightSteps", "Height Steps is {0}; it must be 0 or more."), FText::AsNumber(HeightSteps)));
	}
	if (!FMath::IsFinite(Rotation))
	{
		return Fail(LOCTEXT("StarRotation", "Rotation is not a finite number."));
	}
	return Super::CreateFactory(InContext, InFactory);
}

UPCGCreatePrimitiveSettingsBase* UPCGStarBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveStarSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveStarSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->Points = Points;
		Result->OuterRadius = OuterRadius;
		Result->InnerRadius = InnerRadius;
		Result->Height = Height;
		Result->HeightSteps = HeightSteps;
		Result->Rotation = Rotation;
		Result->Origin = Origin;
		Result->bLegacySharedWallGroup = bLegacySharedWallGroup;
	}
	return Result;
}

void UPCGStarBuilderSettings::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID);
	Super::Serialize(Ar);
}

void UPCGStarBuilderSettings::PostLoad()
{
	Super::PostLoad();
	// Saved before each wall column had its own group: keep the shared wall group until someone unticks it.
	if (!HasAnyFlags(RF_ClassDefaultObject) &&
		GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::StarWallColumnGroups)
	{
		ApplyStarWallGroupLegacyLoadDefaults();
	}
}

UPCGCreatePrimitiveSettingsBase* UPCGConeBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveConeSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveConeSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->BaseRadius = BaseRadius;
		Result->TopRadius = TopRadius;
		Result->Height = Height;
		Result->RadialSteps = RadialSteps;
		Result->HeightSteps = HeightSteps;
		Result->bCapped = bCapped;
		Result->Origin = Origin;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGTorusBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveTorusSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveTorusSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->MajorRadius = MajorRadius;
		Result->MinorRadius = MinorRadius;
		Result->MajorSteps = MajorSteps;
		Result->MinorSteps = MinorSteps;
		Result->Origin = Origin;
		Result->RevolveOptions = RevolveOptions;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGRectangleBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveRectangleSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveRectangleSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->DimensionX = DimensionX;
		Result->DimensionY = DimensionY;
		Result->StepsWidth = StepsWidth;
		Result->StepsHeight = StepsHeight;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGRoundedRectangleBuilderSettings::CreatePrimitiveSettings(
	FPCGContext* InContext) const
{
	UPCGCreatePrimitiveRoundedRectangleSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveRoundedRectangleSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->DimensionX = DimensionX;
		Result->DimensionY = DimensionY;
		Result->CornerRadius = CornerRadius;
		Result->StepsWidth = StepsWidth;
		Result->StepsHeight = StepsHeight;
		Result->StepsRound = StepsRound;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGDiscBuilderSettings::CreatePrimitiveSettings(FPCGContext* InContext) const
{
	UPCGCreatePrimitiveDiscSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveDiscSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->Radius = Radius;
		Result->AngleSteps = AngleSteps;
		Result->SpokeSteps = SpokeSteps;
		Result->StartAngle = StartAngle;
		Result->EndAngle = EndAngle;
		Result->HoleRadius = HoleRadius;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGLinearStairsBuilderSettings::CreatePrimitiveSettings(
	FPCGContext* InContext) const
{
	UPCGCreatePrimitiveLinearStairsSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveLinearStairsSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->StepWidth = StepWidth;
		Result->StepHeight = StepHeight;
		Result->StepDepth = StepDepth;
		Result->NumSteps = NumSteps;
		Result->bFloating = bFloating;
	}
	return Result;
}

UPCGCreatePrimitiveSettingsBase* UPCGCurvedStairsBuilderSettings::CreatePrimitiveSettings(
	FPCGContext* InContext) const
{
	UPCGCreatePrimitiveCurvedStairsSettings* Result =
		MakePrimitiveSettings<UPCGCreatePrimitiveCurvedStairsSettings>(InContext, PrimitiveOptions);
	if (Result)
	{
		Result->StepWidth = StepWidth;
		Result->StepHeight = StepHeight;
		Result->InnerRadius = InnerRadius;
		Result->CurveAngle = CurveAngle;
		Result->NumSteps = NumSteps;
		Result->bFloating = bFloating;
	}
	return Result;
}

#undef LOCTEXT_NAMESPACE
