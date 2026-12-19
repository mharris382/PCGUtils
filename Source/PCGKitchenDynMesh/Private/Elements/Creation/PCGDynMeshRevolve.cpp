// Copyright Max Harris

#include "Elements/Creation/PCGDynMeshRevolve.h"
#include "PCGUtilsSettingsBase.h"

#include "Algo/Reverse.h"
#include "CompositionOps/CurveSweepOp.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Geometry/PCGUtilsDynMeshPathReader.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Util/RevolveUtil.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDynMeshRevolve)

#define LOCTEXT_NAMESPACE "PCGDynMeshRevolve"

namespace
{
	FText RevolveNodeMessage(const FText& Body)
	{
		return FText::Format(LOCTEXT("MessagePrefix", "DynMesh | Revolve: {0}"), Body);
	}

	void RevolveNodeError(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogErrorOnGraph(RevolveNodeMessage(Body), Context);
	}

	void RevolveNodeWarning(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogWarningOnGraph(RevolveNodeMessage(Body), Context);
	}

	/** Profile points of a spline, in actor space, by the node's sampling mode. */
	void RevolveSampleSpline(const UPCGSplineData& SplineData, const UPCGDynMeshRevolveSettings& Settings,
		const FTransform& ActorTransform, TArray<FVector>& OutPoints)
	{
		const FPCGSplineStruct& Spline = SplineData.SplineStruct;
		const bool bClosed = SplineData.IsClosed();
		TArray<FVector> World;
		switch (Settings.SplineSampling)
		{
		case EPCGUtilsDynMeshRevolveSplineSampling::ControlPoints:
		{
			const int32 NumPoints = Spline.GetNumberOfPoints();
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				World.Add(Spline.GetLocationAtSplineInputKey(static_cast<float>(Index), ESplineCoordinateSpace::World));
			}
			break;
		}
		case EPCGUtilsDynMeshRevolveSplineSampling::MaxError:
		{
			Spline.ConvertSplineToPolyLine(ESplineCoordinateSpace::World,
				static_cast<float>(Settings.ErrorTolerance * Settings.ErrorTolerance), World);
			break;
		}
		case EPCGUtilsDynMeshRevolveSplineSampling::UniformSpacing:
		{
			const double Length = Spline.GetSplineLength();
			const int32 NumSegments = FMath::Max(1, FMath::CeilToInt32(Length / Settings.MaxSampleDistance));
			// A closed spline's last sample would repeat its first.
			const int32 NumSamples = bClosed ? NumSegments : NumSegments + 1;
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				World.Add(Spline.GetLocationAtDistanceAlongSpline(Length * Index / NumSegments, ESplineCoordinateSpace::World));
			}
			break;
		}
		}
		// A closed polyline may end on its first point again; the revolve closes the loop itself.
		if (bClosed && World.Num() > 1 && World.Last().Equals(World[0], UE_KINDA_SMALL_NUMBER))
		{
			World.Pop();
		}
		OutPoints.Reset(World.Num());
		for (const FVector& Point : World)
		{
			OutPoints.Add(ActorTransform.InverseTransformPosition(Point));
		}
	}
}

// ── Revolve core ──────────────────────────────────────────────────────────────

namespace PCGUtilsDynMeshRevolve
{
	int32 ResolveSteps(bool bExplicitSteps, int32 Steps, double Degrees, double MaxDegreesPerStep)
	{
		if (bExplicitSteps)
		{
			return FMath::Max(1, Steps);
		}
		return FMath::Max(1, FMath::CeilToInt32(Degrees / FMath::Max(MaxDegreesPerStep, UE_KINDA_SMALL_NUMBER)));
	}

	bool Revolve(TConstArrayView<FVector> Profile, bool bProfileClosed, const FOptions& Options,
		UE::Geometry::FDynamicMesh3& OutMesh, FResult& OutResult, FText& OutError)
	{
		using namespace UE::Geometry;
		OutResult = FResult();

		if (Profile.Num() < 2)
		{
			OutError = FText::Format(LOCTEXT("ProfileTooShort", "the profile has {0} points; at least 2 are needed"),
				FText::AsNumber(Profile.Num()));
			return false;
		}
		if (bProfileClosed && Profile.Num() < 3)
		{
			OutError = FText::Format(LOCTEXT("ClosedProfileTooShort", "the profile is closed and has {0} points; a closed profile needs at least 3"),
				FText::AsNumber(Profile.Num()));
			return false;
		}
		if (Options.Steps < 1)
		{
			OutError = FText::Format(LOCTEXT("StepsTooFew", "Steps is {0}; at least 1 is needed"), FText::AsNumber(Options.Steps));
			return false;
		}

		const FVector3d AxisOrigin(Options.AxisOrigin);
		const FVector3d AxisDirection = Normalized(FVector3d(Options.AxisDirection));

		FCurveSweepOp Op;
		Op.ProfileCurve.Reserve(Profile.Num() + 2);
		for (const FVector& Point : Profile)
		{
			Op.ProfileCurve.Add(FVector3d(Point));
		}
		Op.bProfileCurveIsClosed = bProfileClosed;

		// As both Modeling Mode revolve tools: join the open ends to the axis, last end first, so the loop is closed. Unlike
		// them, an end already on the axis gets no second point there (it would only leave an unused duplicate vertex).
		if (!bProfileClosed && Options.bClosePathToAxis)
		{
			const double OnAxisTolerance = FMath::Max(Options.AxisWeldTolerance, UE_KINDA_SMALL_NUMBER);
			const FVector3d First = Op.ProfileCurve[0];
			const FVector3d Last = Op.ProfileCurve.Last();
			const FVector3d LastOnAxis = AxisOrigin + AxisDirection * AxisDirection.Dot(Last - AxisOrigin);
			const FVector3d FirstOnAxis = AxisOrigin + AxisDirection * AxisDirection.Dot(First - AxisOrigin);
			if (Distance(Last, LastOnAxis) >= OnAxisTolerance)
			{
				Op.ProfileCurve.Add(LastOnAxis);
			}
			if (Distance(First, FirstOnAxis) >= OnAxisTolerance)
			{
				Op.ProfileCurve.Add(FirstOnAxis);
			}
			Op.bProfileCurveIsClosed = Op.ProfileCurve.Num() >= 3;
		}

		// A profile with points on both sides of the axis revolves through itself. Reported, not refused.
		{
			FVector3d Reference = FVector3d::Zero();
			double ReferenceLength = 0.0;
			TArray<FVector3d> Radials;
			Radials.Reserve(Op.ProfileCurve.Num());
			for (const FVector3d& Point : Op.ProfileCurve)
			{
				const FVector3d Offset = Point - AxisOrigin;
				const FVector3d Radial = Offset - AxisDirection * AxisDirection.Dot(Offset);
				Radials.Add(Radial);
				if (Radial.Length() > ReferenceLength)
				{
					ReferenceLength = Radial.Length();
					Reference = Radial;
				}
			}
			if (ReferenceLength > 0.0)
			{
				const FVector3d ReferenceDirection = Reference / ReferenceLength;
				const double Tolerance = FMath::Max(Options.AxisWeldTolerance, UE_KINDA_SMALL_NUMBER);
				for (const FVector3d& Radial : Radials)
				{
					if (Radial.Dot(ReferenceDirection) < -Tolerance)
					{
						OutResult.bCrossesAxis = true;
						break;
					}
				}
			}
		}

		// ── As URevolveProperties::ApplyToCurveSweepOp ──
		bool bReverseProfile = !RevolveUtil::ProfileIsCCWRelativeRevolve(Op.ProfileCurve, AxisOrigin, AxisDirection, Op.bProfileCurveIsClosed);
		bReverseProfile = bReverseProfile ^ Options.bFlipMesh ^ Options.bReverseDirection;
		if (bReverseProfile)
		{
			Algo::Reverse(Op.ProfileCurve);
		}

		const double TotalDegrees = Options.Degrees;
		double DegreesPerStep = TotalDegrees / Options.Steps;
		double DegreesOffset = Options.DegreesOffset;
		if (Options.bReverseDirection)
		{
			DegreesPerStep *= -1.0;
			DegreesOffset *= -1.0;
		}
		const double DownAxisOffsetPerStep = TotalDegrees * Options.HeightOffsetPerDegree / Options.Steps;

		if (Options.bPathAtMidpoint && DegreesPerStep != 0.0 && FMath::Abs(DegreesPerStep) < 180.0)
		{
			RevolveUtil::MakeProfileCurveMidpointOfFirstStep(Op.ProfileCurve, DegreesPerStep, AxisOrigin, AxisDirection);
		}

		// A full turn with no height offset is welded at its seam instead of duplicating the first ring.
		Op.bSweepCurveIsClosed = Options.HeightOffsetPerDegree == 0.0 && FMath::IsNearlyEqual(TotalDegrees, 360.0);
		if (Op.bSweepCurveIsClosed && Options.Steps < 3)
		{
			OutError = FText::Format(LOCTEXT("FullTurnTooFewSteps", "a full turn has {0} steps; it needs at least 3"),
				FText::AsNumber(Options.Steps));
			return false;
		}
		const int32 NumSweepFrames = Op.bSweepCurveIsClosed ? Options.Steps : Options.Steps + 1;
		RevolveUtil::GenerateSweepCurve(AxisOrigin, AxisDirection, DegreesOffset, DegreesPerStep, DownAxisOffsetPerStep,
			NumSweepFrames, Op.SweepCurve);

		if (DownAxisOffsetPerStep == 0.0)
		{
			RevolveUtil::WeldPointsOnAxis(Op.ProfileCurve, AxisOrigin, AxisDirection, Options.AxisWeldTolerance, Op.ProfileVerticesToWeld);
		}
		OutResult.WeldedPoints = Op.ProfileVerticesToWeld.Num();
		if (Op.ProfileVerticesToWeld.Num() >= Op.ProfileCurve.Num())
		{
			OutError = FText::Format(LOCTEXT("AllOnAxis",
				"all {0} profile points lie within Axis Weld Tolerance ({1}) of the axis, so there is nothing to revolve"),
				FText::AsNumber(Op.ProfileCurve.Num()), FText::AsNumber(Options.AxisWeldTolerance));
			return false;
		}

		Op.bSharpNormals = Options.bSharpNormals;
		Op.SharpNormalAngleTolerance = Options.SharpNormalsAngle;
		Op.DiagonalTolerance = 0.01;
		Op.UVScale = FVector2d(Options.UVScale, Options.UVScale);
		if (bReverseProfile ^ Options.bFlipV)
		{
			Op.UVScale[1] *= -1.0;
			Op.UVOffset = FVector2d(0.0, Options.UVScale);
		}
		Op.bUVsSkipFullyWeldedEdges = true;
		Op.bUVScaleRelativeWorld = Options.bWorldSpaceUVs;
		Op.UnitUVInWorldCoordinates = 100.0;

		switch (Options.PolyGroupMode)
		{
		case EPCGUtilsDynMeshRevolvePolyGroups::PerShape: Op.PolygonGroupingMode = EProfileSweepPolygonGrouping::Single; break;
		case EPCGUtilsDynMeshRevolvePolyGroups::PerStep: Op.PolygonGroupingMode = EProfileSweepPolygonGrouping::PerSweepSegment; break;
		case EPCGUtilsDynMeshRevolvePolyGroups::PerProfileSegment: Op.PolygonGroupingMode = EProfileSweepPolygonGrouping::PerProfileSegment; break;
		default: Op.PolygonGroupingMode = EProfileSweepPolygonGrouping::PerFace; break;
		}
		Op.QuadSplitMode = Options.QuadSplit == EPCGUtilsDynMeshRevolveQuadSplit::Uniform
			? EProfileSweepQuadSplit::Uniform : EProfileSweepQuadSplit::ShortestDiagonal;
		switch (Options.EndFill)
		{
		case EPCGUtilsDynMeshRevolveEndFill::None: Op.CapFillMode = FCurveSweepOp::ECapFillMode::None; break;
		case EPCGUtilsDynMeshRevolveEndFill::EarClipping: Op.CapFillMode = FCurveSweepOp::ECapFillMode::EarClipping; break;
		case EPCGUtilsDynMeshRevolveEndFill::CenterFan: Op.CapFillMode = FCurveSweepOp::ECapFillMode::CenterFan; break;
		default: Op.CapFillMode = FCurveSweepOp::ECapFillMode::Delaunay; break;
		}

		Op.CalculateResult(nullptr);
		TUniquePtr<FDynamicMesh3> Result = Op.ExtractResult();
		if (!Result || Result->TriangleCount() == 0)
		{
			OutError = LOCTEXT("NoTriangles", "the revolve produced no triangles");
			return false;
		}
		// The op moves the mesh so its bounds centre is the origin and keeps that offset as its result transform; put it
		// back, so the mesh sits round the axis in the space the profile was given in.
		MeshTransforms::Translate(*Result, Op.GetResultTransform().GetTranslation());
		if (!Result->HasAttributes())
		{
			Result->EnableAttributes();
		}
		Result->Attributes()->EnableMaterialID();
		FDynamicMeshMaterialAttribute* MaterialIDs = Result->Attributes()->GetMaterialID();
		for (const int32 TriangleID : Result->TriangleIndicesItr())
		{
			MaterialIDs->SetValue(TriangleID, Options.MaterialID);
		}
		OutMesh = MoveTemp(*Result);
		return true;
	}
}

// ── Settings ──────────────────────────────────────────────────────────────────

UPCGDynMeshRevolveSettings::UPCGDynMeshRevolveSettings()
{
	// Profiles are point data or splines, whose default domain is not @Data: the attributes name @Data explicitly.
	AxisOrigin.Constant = FVector::ZeroVector;
	AxisOrigin.Attribute.Update(TEXT("@Data.RevolveAxisOrigin"));
	AxisDirection.Constant = FVector::UpVector;
	AxisDirection.Attribute.Update(TEXT("@Data.RevolveAxisDirection"));
}

#if WITH_EDITOR
FName UPCGDynMeshRevolveSettings::GetDefaultNodeName() const
{
	return bInputSplines ? TEXT("DynMeshRevolveSpline") : TEXT("DynMeshRevolvePath");
}

FText UPCGDynMeshRevolveSettings::GetDefaultNodeTitle() const
{
	return bInputSplines
		? LOCTEXT("SplineTitle", "DynMesh | Revolve Spline")
		: LOCTEXT("PathTitle", "DynMesh | Revolve Path");
}

FText UPCGDynMeshRevolveSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Revolves each profile (a path, or with Revolve Spline a spline) around an axis into a DynMesh, like a lathe: "
		"vases, glasses, balusters, columns. Modeling Mode's Revolve Path and Revolve Spline, as a node. An open profile "
		"with Close Path To Axis on is closed top and bottom. The axis is the actor's Z, the spline's up axis, the line "
		"between the profile's ends, or an explicit one (constant or @Data). The profile's @Data attributes are copied onto "
		"the mesh.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshRevolveSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{PCGDynMeshRevolveConstants::PathAlias, LOCTEXT("PathAlias", "DynMesh | Revolve Path"),
			LOCTEXT("PathAliasTooltip", "Revolves paths (point data in path order) around an axis into DynMeshes, like a lathe.")},
		{PCGDynMeshRevolveConstants::SplineAlias, LOCTEXT("SplineAlias", "DynMesh | Revolve Spline"),
			LOCTEXT("SplineAliasTooltip", "Revolves splines around an axis into DynMeshes, like a lathe.")}
	});
}

void UPCGDynMeshRevolveSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	bInputSplines = PreconfiguredInfo.PreconfiguredIndex == PCGDynMeshRevolveConstants::SplineAlias;
}

EPCGChangeType UPCGDynMeshRevolveSettings::GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(PropertyChangedEvent);
	const FName Member = PropertyChangedEvent.GetMemberPropertyName();
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshRevolveSettings, bInputSplines))
	{
		// Switches the In pin between point data and splines, and the node title with it.
		ChangeType |= EPCGChangeType::Structural | EPCGChangeType::Cosmetic;
	}
	if (Member == GET_MEMBER_NAME_CHECKED(UPCGDynMeshRevolveSettings, Degrees))
	{
		// The subtitle shows a partial revolve.
		ChangeType |= EPCGChangeType::Cosmetic;
	}
	return ChangeType;
}

TArray<FPCGSettingsOverridableParam> UPCGDynMeshRevolveSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

FString UPCGDynMeshRevolveSettings::GetAdditionalTitleInformation() const
{
	// Only a partial revolve is worth the width.
	if (FMath::IsNearlyEqual(Degrees, 360.0))
	{
		return FString();
	}
	return FString::Printf(TEXT("%s deg"), *FString::SanitizeFloat(Degrees, 0));
}

TArray<FPCGPinProperties> UPCGDynMeshRevolveSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	if (bInputSplines)
	{
		Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Spline, true, true,
			LOCTEXT("SplinesPinTooltip", "Profile splines. One mesh per spline."))
			.SetRequiredPin();
	}
	else
	{
		Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, true, true,
			LOCTEXT("PathsPinTooltip", "Profile paths: point data with points in path order. An optional @Data Boolean (Closed Attribute Name) marks a loop. One mesh per path."))
			.SetRequiredPin();
	}
	return Pins;
}

TArray<FPCGPinProperties> UPCGDynMeshRevolveSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::DynamicMesh, true, true);
	return Pins;
}

FPCGElementPtr UPCGDynMeshRevolveSettings::CreateElement() const
{
	return MakeShared<FPCGDynMeshRevolveElement>();
}

// ── Element ───────────────────────────────────────────────────────────────────

bool FPCGDynMeshRevolveElement::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGDynMeshRevolveElement::ExecuteInternal);
	check(Context);
	const UPCGDynMeshRevolveSettings* Settings = Context->GetInputSettings<UPCGDynMeshRevolveSettings>();
	check(Settings);

	// ── Settings checks, one condition each ───────────────────────────────────
	if (!(Settings->Degrees > 0.0))
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadDegrees", "Degrees is {0}; it must be greater than 0."),
			FText::AsNumber(Settings->Degrees)));
		return true;
	}
	if (Settings->bExplicitSteps && Settings->Steps < 1)
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadSteps", "Steps is {0}; it must be 1 or more."),
			FText::AsNumber(Settings->Steps)));
		return true;
	}
	if (!Settings->bExplicitSteps && !(Settings->MaxDegreesPerStep > 0.0))
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadMaxDegrees", "Max Degrees Per Step is {0}; it must be greater than 0."),
			FText::AsNumber(Settings->MaxDegreesPerStep)));
		return true;
	}
	if (Settings->AxisWeldTolerance < 0.0)
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadWeldTolerance", "Axis Weld Tolerance is {0}; it must be 0 or more."),
			FText::AsNumber(Settings->AxisWeldTolerance)));
		return true;
	}
	if (Settings->bSharpNormals && (Settings->SharpNormalsAngle < 0.0 || Settings->SharpNormalsAngle > 90.0))
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadSharpAngle", "Sharp Normals Angle is {0}; it must be from 0 to 90."),
			FText::AsNumber(Settings->SharpNormalsAngle)));
		return true;
	}
	if (Settings->MaterialID < 0)
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadMaterialID", "Material ID is {0}; it must be 0 or more."),
			FText::AsNumber(Settings->MaterialID)));
		return true;
	}
	if (Settings->bInputSplines && Settings->SplineSampling == EPCGUtilsDynMeshRevolveSplineSampling::MaxError && !(Settings->ErrorTolerance > 0.0))
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadErrorTolerance", "Error Tolerance is {0}; it must be greater than 0."),
			FText::AsNumber(Settings->ErrorTolerance)));
		return true;
	}
	if (Settings->bInputSplines && Settings->SplineSampling == EPCGUtilsDynMeshRevolveSplineSampling::UniformSpacing && !(Settings->MaxSampleDistance > 0.0))
	{
		RevolveNodeError(Context, FText::Format(LOCTEXT("BadSampleDistance", "Max Sample Distance is {0}; it must be greater than 0."),
			FText::AsNumber(Settings->MaxSampleDistance)));
		return true;
	}
	if (Settings->AxisMode == EPCGUtilsDynMeshRevolveAxisMode::SplineUp && !Settings->bInputSplines)
	{
		RevolveNodeError(Context, LOCTEXT("SplineUpOnPaths",
			"Axis Mode is Spline Up but this node reads paths (Revolve Path), which have no spline axis. Use Local Z, Fit Endpoints or Explicit, or the Revolve Spline node."));
		return true;
	}

	double Degrees = Settings->Degrees;
	if (Degrees > 360.0 && Settings->HeightOffsetPerDegree == 0.0)
	{
		if (!Settings->bSuppressWarnings)
		{
			RevolveNodeWarning(Context, FText::Format(LOCTEXT("DegreesOverFullTurn",
				"Degrees is {0} with Height Offset Per Degree 0, so the surface would lie on itself past 360; 360 was used. Set a Height Offset for a spring."),
				FText::AsNumber(Degrees)));
		}
		Degrees = 360.0;
	}

	PCGUtilsDynMeshRevolve::FOptions BaseOptions;
	BaseOptions.Degrees = Degrees;
	BaseOptions.DegreesOffset = Settings->DegreesOffset;
	BaseOptions.Steps = PCGUtilsDynMeshRevolve::ResolveSteps(Settings->bExplicitSteps, Settings->Steps, Degrees, Settings->MaxDegreesPerStep);
	BaseOptions.HeightOffsetPerDegree = Settings->HeightOffsetPerDegree;
	BaseOptions.bReverseDirection = Settings->bReverseDirection;
	BaseOptions.bClosePathToAxis = Settings->bClosePathToAxis;
	BaseOptions.bPathAtMidpoint = Settings->bPathAtMidpoint;
	BaseOptions.AxisWeldTolerance = Settings->AxisWeldTolerance;
	BaseOptions.bFlipMesh = Settings->bFlipMesh;
	BaseOptions.EndFill = Settings->EndFill;
	BaseOptions.bSharpNormals = Settings->bSharpNormals;
	BaseOptions.SharpNormalsAngle = Settings->SharpNormalsAngle;
	BaseOptions.PolyGroupMode = Settings->PolyGroupMode;
	BaseOptions.QuadSplit = Settings->QuadSplit;
	BaseOptions.MaterialID = Settings->MaterialID;
	BaseOptions.UVScale = Settings->UVScale;
	BaseOptions.bWorldSpaceUVs = Settings->bWorldSpaceUVs;
	BaseOptions.bFlipV = Settings->bFlipV;

	const FTransform ActorTransform = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		Context, nullptr, Settings->bConvertWorldToLocal);

	TArray<FName> ExcludedAttributes;
	if (Settings->bWriteMeshID)
	{
		ExcludedAttributes.Add(Settings->Identity.MeshIDAttributeName);
		ExcludedAttributes.Add(Settings->Identity.OperationCountAttributeName);
	}

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];
		FText Error;

		// ── Profile ───────────────────────────────────────────────────────────
		TArray<FVector> Profile;
		bool bClosed = false;
		const UPCGSplineData* SplineData = Cast<const UPCGSplineData>(Input.Data);
		if (SplineData)
		{
			RevolveSampleSpline(*SplineData, *Settings, ActorTransform, Profile);
			bClosed = SplineData->IsClosed();
		}
		else
		{
			PCGUtilsDynMeshPathReader::FOptions ReadOptions;
			ReadOptions.ClosedAttributeName = Settings->ClosedAttributeName;
			PCGUtilsDynMeshPathSweep::FPath Path;
			if (!PCGUtilsDynMeshPathReader::ReadPath(Input.Data, ReadOptions, ActorTransform, InputIndex, Path, Error))
			{
				RevolveNodeError(Context, Error);
				continue;
			}
			bClosed = Path.bClosed;
			Profile.Reserve(Path.Points.Num());
			for (const PCGUtilsDynMeshPathSweep::FPathPoint& Point : Path.Points)
			{
				Profile.Add(Point.Position);
			}
		}

		// ── Axis ──────────────────────────────────────────────────────────────
		PCGUtilsDynMeshRevolve::FOptions Options = BaseOptions;
		switch (Settings->AxisMode)
		{
		case EPCGUtilsDynMeshRevolveAxisMode::SplineUp:
		{
			if (!SplineData)
			{
				RevolveNodeError(Context, FText::Format(LOCTEXT("SplineUpNotSpline",
					"input {0}: Axis Mode is Spline Up but the input is not a spline."), FText::AsNumber(InputIndex)));
				continue;
			}
			const FTransform SplineTransform = SplineData->SplineStruct.GetTransform();
			Options.AxisOrigin = ActorTransform.InverseTransformPosition(SplineTransform.GetLocation());
			Options.AxisDirection = ActorTransform.InverseTransformVectorNoScale(SplineTransform.GetUnitAxis(EAxis::Z));
			break;
		}
		case EPCGUtilsDynMeshRevolveAxisMode::FitEndpoints:
		{
			if (Profile.Num() < 2)
			{
				break; // The revolve reports the short profile.
			}
			const double Length = FVector::Distance(Profile[0], Profile.Last());
			if (Length < UE_KINDA_SMALL_NUMBER)
			{
				RevolveNodeError(Context, FText::Format(LOCTEXT("EndpointsCoincide",
					"input {0}: Axis Mode is Fit Endpoints but the first and last profile points are {1} apart, so they give no axis direction."),
					FText::AsNumber(InputIndex), FText::AsNumber(Length)));
				continue;
			}
			Options.AxisOrigin = Profile[0];
			Options.AxisDirection = Profile.Last() - Profile[0];
			break;
		}
		case EPCGUtilsDynMeshRevolveAxisMode::Explicit:
		{
			FVector Origin, Direction;
			if (!Settings->AxisOrigin.TryReadDataValue(Input.Data, Origin, Error, LOCTEXT("AxisOriginLabel", "Axis Origin"), InputIndex))
			{
				RevolveNodeError(Context, Error);
				continue;
			}
			if (!Settings->AxisDirection.TryReadDataValue(Input.Data, Direction, Error, LOCTEXT("AxisDirectionLabel", "Axis Direction"), InputIndex))
			{
				RevolveNodeError(Context, Error);
				continue;
			}
			if (Direction.IsNearlyZero())
			{
				RevolveNodeError(Context, FText::Format(LOCTEXT("ZeroAxisDirection",
					"input {0}: Axis Direction is ({1}, {2}, {3}); it must not be zero."),
					FText::AsNumber(InputIndex), FText::AsNumber(Direction.X), FText::AsNumber(Direction.Y), FText::AsNumber(Direction.Z)));
				continue;
			}
			Options.AxisOrigin = ActorTransform.InverseTransformPosition(Origin);
			Options.AxisDirection = ActorTransform.InverseTransformVectorNoScale(Direction);
			break;
		}
		default:
			Options.AxisOrigin = FVector::ZeroVector;
			Options.AxisDirection = FVector::UpVector;
			break;
		}
		Options.AxisDirection = Options.AxisDirection.GetSafeNormal();
		if (Options.AxisDirection.IsZero())
		{
			RevolveNodeError(Context, FText::Format(LOCTEXT("DegenerateAxis",
				"input {0}: the revolve axis has no direction after conversion to the mesh space."), FText::AsNumber(InputIndex)));
			continue;
		}

		if (bClosed && Settings->bClosePathToAxis && !Settings->bSuppressWarnings)
		{
			RevolveNodeWarning(Context, FText::Format(LOCTEXT("ClosedProfileCloseToAxis",
				"input {0}: the profile is a closed loop, so Close Path To Axis does nothing; the loop is revolved as it is (a ring)."),
				FText::AsNumber(InputIndex)));
		}

		// ── Revolve ───────────────────────────────────────────────────────────
		UE::Geometry::FDynamicMesh3 Mesh;
		PCGUtilsDynMeshRevolve::FResult Result;
		if (!PCGUtilsDynMeshRevolve::Revolve(Profile, bClosed, Options, Mesh, Result, Error))
		{
			RevolveNodeError(Context, FText::Format(LOCTEXT("RevolveFailed", "input {0}: {1}."), FText::AsNumber(InputIndex), Error));
			continue;
		}
		if (Result.bCrossesAxis && !Settings->bSuppressWarnings)
		{
			RevolveNodeWarning(Context, FText::Format(LOCTEXT("CrossesAxis",
				"input {0}: the profile has points on both sides of the axis, so the revolved surface passes through itself. Keep the profile on one side, or move the axis."),
				FText::AsNumber(InputIndex)));
		}

		// ── Output ────────────────────────────────────────────────────────────
		UPCGDynamicMeshData* OutputData = PCGUtilsAsyncObjects::NewObject<UPCGDynamicMeshData>(Context);
		OutputData->Initialize(MoveTemp(Mesh));
		if (FPCGMetadataDomain* OutputDomain = PCGUtilsDataDomain::GetMutableDataDomain(OutputData))
		{
			if (Settings->bCopyDataAttributes)
			{
				PCGUtilsDataDomain::CopyDataAttributes(Input.Data, *OutputDomain, ExcludedAttributes);
			}
		}
		if (Settings->bWriteMeshID)
		{
			// A new mesh: its own data's ID, and no topology operations yet.
			PCGUtilsDynMeshIdentity::Stamp(*OutputData, *OutputData, Settings->Identity, /*bTopologyChanged=*/false);
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
