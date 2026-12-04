// Copyright Max Harris

#include "Elements/PCGPathOffset.h"

#include "Algo/Reverse.h"
#include "Containers/StaticArray.h"
#include "Curve/GeneralPolygon2.h"
#include "Curve/PolygonOffsetUtils.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Helpers/PCGHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPathOffset)

#define LOCTEXT_NAMESPACE "PCGPathOffset"

namespace PCGPathOffsetPrivate
{
	/** Below this |Distance| the engine's round-step formula is undefined (acos of less than -1), so Round falls back. */
	constexpr double PathOffsetMinRoundDistance = 0.05;

	void PathOffsetError(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ErrorPrefix", "Path | Offset: {0}"), Body), Context);
	}

	void PathOffsetWarning(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("WarningPrefix", "Path | Offset: {0}"), Body), Context);
	}

	/** Reads the closure flag the way Path | Neighbor Attributes does. False (after logging) for a wrong type. */
	bool PathOffsetReadClosed(FPCGContext* Context, const UPCGPathOffsetSettings& Settings, const UPCGData* Input, int32 InputIndex, bool& bOutClosed)
	{
		bOutClosed = Settings.ClosedMode == EPCGUtilsPathClosedMode::Closed;
		if (Settings.ClosedMode != EPCGUtilsPathClosedMode::FromAttribute)
		{
			return true;
		}
		const FPCGMetadataDomain* DataDomain = Input->ConstMetadata() ? Input->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttributeBase* Attribute = DataDomain ? DataDomain->GetConstAttribute(Settings.ClosedAttributeName) : nullptr;
		if (!Attribute)
		{
			bOutClosed = false; // Missing means open.
			return true;
		}
		if (Attribute->GetTypeId() != PCG::Private::MetadataTypes<bool>::Id)
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("ClosedWrongType",
				"input {0}: @Data.{1} (Closed Attribute Name) is {2}; it must be a Boolean. This input was skipped."),
				FText::AsNumber(InputIndex), FText::FromName(Settings.ClosedAttributeName),
				StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(Attribute->GetTypeId())));
			return false;
		}
		const PCGMetadataEntryKey Key = DataDomain->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey;
		bOutClosed = static_cast<const FPCGMetadataAttribute<bool>*>(Attribute)->GetValueFromItemKey(Key);
		return true;
	}

	FVector2d PathOffsetRight(const FVector2d& Direction)
	{
		// The plane basis has U x V = N, so a quarter turn counter-clockwise in (U, V) is N x Direction in 3D: the right.
		return FVector2d(-Direction.Y, Direction.X);
	}

	double PathOffsetCross(const FVector2d& A, const FVector2d& B)
	{
		return A.X * B.Y - A.Y * B.X;
	}

	/**
	 * A single-sided parallel of an open polyline at Distance (positive: right of travel). Convex corners follow Join;
	 * concave corners meet where the two offset edges cross. Loops a large offset makes on tight bends are left in.
	 */
	TArray<FVector2d> PathOffsetParallel(TConstArrayView<FVector2d> Points, double Distance, EPCGUtilsPathOffsetJoin Join,
		double MitreLimit, int32 SegmentsPerQuarter)
	{
		TArray<FVector2d> Out;
		const int32 Num = Points.Num();
		TArray<FVector2d> Directions, Normals;
		for (int32 Index = 0; Index + 1 < Num; ++Index)
		{
			const FVector2d Direction = (Points[Index + 1] - Points[Index]).GetSafeNormal();
			Directions.Add(Direction);
			Normals.Add(PathOffsetRight(Direction) * Distance);
		}
		Out.Add(Points[0] + Normals[0]);
		const double AbsDistance = FMath::Abs(Distance);
		for (int32 Index = 1; Index + 1 < Num; ++Index)
		{
			const FVector2d& P = Points[Index];
			const FVector2d& D1 = Directions[Index - 1];
			const FVector2d& D2 = Directions[Index];
			const FVector2d& N1 = Normals[Index - 1];
			const FVector2d& N2 = Normals[Index];
			const double Cross = PathOffsetCross(D1, D2);
			const double Cos = FMath::Clamp(FVector2d::DotProduct(D1, D2), -1.0, 1.0);
			const FVector2d A = P + N1;
			const FVector2d B = P + N2;
			const FVector2d MitrePoint = (1.0 + Cos) > 1e-9 ? P + (N1 + N2) / (1.0 + Cos) : A;
			if (FMath::Abs(Cross) < 1e-9 && Cos > 0.0)
			{
				Out.Add(A);
				continue;
			}
			const bool bConvex = Cross * Distance < 0.0;
			if (!bConvex)
			{
				if ((1.0 + Cos) > 1e-9)
				{
					Out.Add(MitrePoint);
				}
				else
				{
					Out.Add(A);
					Out.Add(B);
				}
				continue;
			}
			const double Ratio = (1.0 + Cos) > 1e-12 ? 1.0 / FMath::Sqrt(0.5 * (1.0 + Cos)) : TNumericLimits<double>::Max();
			if (Join == EPCGUtilsPathOffsetJoin::Round && AbsDistance >= PathOffsetMinRoundDistance)
			{
				const double Angle = FMath::Atan2(FMath::Abs(Cross), Cos);
				const int32 Steps = FMath::Max(1, FMath::CeilToInt32(SegmentsPerQuarter * Angle / UE_HALF_PI - 0.01));
				const double Sign = PathOffsetCross(N1, N2) >= 0.0 ? 1.0 : -1.0;
				for (int32 Step = 0; Step <= Steps; ++Step)
				{
					const double Theta = Sign * Angle * Step / Steps;
					const double S = FMath::Sin(Theta), C = FMath::Cos(Theta);
					Out.Add(P + FVector2d(N1.X * C - N1.Y * S, N1.X * S + N1.Y * C));
				}
				continue;
			}
			const bool bMitre = Join == EPCGUtilsPathOffsetJoin::Mitre ? Ratio <= MitreLimit
				: (Join == EPCGUtilsPathOffsetJoin::Square ? Cos >= -0.001 : Ratio <= MitreLimit);
			if (bMitre)
			{
				Out.Add(MitrePoint);
				continue;
			}
			// Squared off |Distance| beyond the corner, square to the outward bisector.
			FVector2d Bisector = N1 + N2;
			Bisector = Bisector.SizeSquared() > 1e-18 ? Bisector.GetSafeNormal() : D1;
			const FVector2d Q = P + Bisector * AbsDistance;
			const double Along1 = FVector2d::DotProduct(D1, Bisector);
			const double Along2 = FVector2d::DotProduct(D2, Bisector);
			if (FMath::Abs(Along1) < 1e-9 || FMath::Abs(Along2) < 1e-9)
			{
				Out.Add(A);
				Out.Add(B);
				continue;
			}
			Out.Add(A + D1 * (FVector2d::DotProduct(Q - A, Bisector) / Along1));
			Out.Add(B + D2 * (FVector2d::DotProduct(Q - B, Bisector) / Along2));
		}
		Out.Add(Points[Num - 1] + Normals[Num - 2]);
		return Out;
	}

	/** Nearest place on a polyline: segment index (start point) and the fraction along it. */
	void PathOffsetNearest(TConstArrayView<FVector2d> Points, bool bClosed, const FVector2d& Query, int32& OutSegment, double& OutAlpha)
	{
		const int32 Num = Points.Num();
		const int32 NumSegments = bClosed ? Num : Num - 1;
		double Best = TNumericLimits<double>::Max();
		OutSegment = 0;
		OutAlpha = 0.0;
		for (int32 Segment = 0; Segment < NumSegments; ++Segment)
		{
			const FVector2d& A = Points[Segment];
			const FVector2d& B = Points[(Segment + 1) % Num];
			const FVector2d AB = B - A;
			const double LengthSquared = AB.SizeSquared();
			const double Alpha = LengthSquared > 0.0 ? FMath::Clamp(FVector2d::DotProduct(Query - A, AB) / LengthSquared, 0.0, 1.0) : 0.0;
			const double DistanceSquared = FVector2d::DistSquared(Query, A + AB * Alpha);
			if (DistanceSquared < Best - 1e-9)
			{
				Best = DistanceSquared;
				OutSegment = Segment;
				OutAlpha = Alpha;
			}
		}
	}

	struct FPathOffsetPiece
	{
		TArray<FVector2d> Points;
		bool bClosed = true;
		bool bHole = false;
	};
}

UPCGPathOffsetSettings::UPCGPathOffsetSettings()
{
	Distance.Constant = 10.0;
	Distance.Attribute.Update(TEXT("@Data.OffsetDistance"));
}

#if WITH_EDITOR
FText UPCGPathOffsetSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "Path | Offset");
}

FText UPCGPathOffsetSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip",
		"Offsets each path in its plane. Closed paths grow (positive Distance) or shrink (negative) whatever their winding, "
		"with mitre, round or square corners, through the engine's polygon offset: a shrink can pinch a path into several "
		"or remove it, a grow can merge lobes. Open paths get a parallel path (positive is right of travel) or a closed "
		"outline. Every output point takes its attributes from the nearest place on the source path.");
}

TArray<FPCGSettingsOverridableParam> UPCGPathOffsetSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

FString UPCGPathOffsetSettings::GetAdditionalTitleInformation() const
{
	return Join == EPCGUtilsPathOffsetJoin::Mitre ? FString() : UEnum::GetDisplayValueAsText(Join).ToString();
}

TArray<FPCGPinProperties> UPCGPathOffsetSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("InTooltip", "Paths: point data, points in path order; @Data IsClosed (Closed Attribute Name) marks a closed one.")).SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGPathOffsetSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("OutTooltip", "Offset paths: zero, one or several per input, each initialised from its input (tags, @Data, target actor)."));
	return Pins;
}

FPCGElementPtr UPCGPathOffsetSettings::CreateElement() const
{
	return MakeShared<FPCGPathOffsetElement>();
}

bool FPCGPathOffsetElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGPathOffsetPrivate;
	using namespace UE::Geometry;
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGPathOffsetElement::ExecuteInternal);
	check(Context);
	const UPCGPathOffsetSettings* Settings = Context->GetInputSettings<UPCGPathOffsetSettings>();
	check(Settings);

	// ── Settings checks, one condition each ───────────────────────────────────
	if (Settings->Join == EPCGUtilsPathOffsetJoin::Mitre && !(Settings->MitreLimit >= 1.0))
	{
		PathOffsetError(Context, FText::Format(LOCTEXT("BadMitreLimit", "Mitre Limit is {0}; it must be 1 or more."), FText::AsNumber(Settings->MitreLimit)));
		return true;
	}
	if (Settings->RoundSegmentsPerQuarter < 1)
	{
		PathOffsetError(Context, FText::Format(LOCTEXT("BadSegments", "Round Segments Per Quarter is {0}; it must be 1 or more."),
			FText::AsNumber(Settings->RoundSegmentsPerQuarter)));
		return true;
	}
	if (Settings->PlaneNormal.IsNearlyZero() || Settings->PlaneNormal.ContainsNaN())
	{
		PathOffsetError(Context, FText::Format(LOCTEXT("BadNormal", "Plane Normal is {0}; it must be a finite, non-zero vector."),
			FText::FromString(Settings->PlaneNormal.ToString())));
		return true;
	}
	if (Settings->ClosedMode == EPCGUtilsPathClosedMode::FromAttribute && Settings->ClosedAttributeName.IsNone())
	{
		PathOffsetError(Context, LOCTEXT("NoClosedName",
			"Closed Attribute Name is None while Closed Mode is From Attribute; name a @Data Boolean (default IsClosed) or set Closed Mode to Open or Closed."));
		return true;
	}
	if (!Settings->ClosedAttributeName.IsNone() && !FPCGMetadataAttributeBase::IsValidName(Settings->ClosedAttributeName))
	{
		PathOffsetError(Context, FText::Format(LOCTEXT("BadClosedName",
			"Closed Attribute Name '{0}' is not a valid bare attribute name; write it without '@Data.'."), FText::FromName(Settings->ClosedAttributeName)));
		return true;
	}
	const bool bWritePieceIndex = Settings->bOutputPieceIndex && !Settings->PieceIndexAttributeName.IsNone();
	if (Settings->bOutputPieceIndex && Settings->PieceIndexAttributeName.IsNone())
	{
		PathOffsetWarning(Context, LOCTEXT("NoPieceName", "Output Piece Index is on but Piece Index Attribute Name is None, so no piece index is written."));
	}
	const bool bWriteIsHole = Settings->bOutputIsHole && !Settings->IsHoleAttributeName.IsNone();
	if (Settings->bOutputIsHole && Settings->IsHoleAttributeName.IsNone())
	{
		PathOffsetWarning(Context, LOCTEXT("NoHoleName", "Output Is Hole is on but Is Hole Attribute Name is None, so no hole flag is written."));
	}

	const FVector PlaneHint = Settings->PlaneNormal.GetSafeNormal();
	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const FPCGTaggedData& Input = Inputs[InputIndex];
		const UPCGBasePointData* Source = Cast<const UPCGBasePointData>(Input.Data);
		if (!Source)
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("NotPoints", "input {0} is not point data; it was skipped."), FText::AsNumber(InputIndex)));
			continue;
		}
		bool bClosed = false;
		if (!PathOffsetReadClosed(Context, *Settings, Source, InputIndex, bClosed))
		{
			continue;
		}
		const int32 NumPoints = Source->GetNumPoints();
		if (bClosed && NumPoints < 3)
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("ClosedTooShort", "input {0} is closed and has {1} points; a closed path needs at least 3."),
				FText::AsNumber(InputIndex), FText::AsNumber(NumPoints)));
			continue;
		}
		if (!bClosed && NumPoints < 2)
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("OpenTooShort", "input {0} is open and has {1} points; an open path needs at least 2."),
				FText::AsNumber(InputIndex), FText::AsNumber(NumPoints)));
			continue;
		}
		double Distance = 0.0;
		FText ReadError;
		if (!Settings->Distance.TryReadDataValue(Source, Distance, ReadError, LOCTEXT("DistanceLabel", "Distance"), InputIndex))
		{
			PathOffsetError(Context, ReadError);
			continue;
		}
		if (!FMath::IsFinite(Distance))
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("DistanceNotFinite", "Distance (input {0}) is {1}; it must be a finite number."),
				FText::AsNumber(InputIndex), FText::FromString(LexToString(Distance))));
			continue;
		}
		if (Distance == 0.0)
		{
			// Nothing to offset: the path is its own offset.
			Context->OutputData.TaggedData.Add_GetRef(Input).Pin = PCGPinConstants::DefaultOutputLabel;
			continue;
		}

		// ── Plane ─────────────────────────────────────────────────────────────
		const TConstPCGValueRange<FTransform> Transforms = Source->GetConstTransformValueRange();
		TArray<FVector> Positions;
		Positions.Reserve(NumPoints);
		FVector Centroid = FVector::ZeroVector;
		for (const FTransform& Transform : Transforms)
		{
			Positions.Add(Transform.GetLocation());
			Centroid += Transform.GetLocation();
		}
		Centroid /= NumPoints;
		FVector Normal = PlaneHint;
		if (Settings->Plane == EPCGUtilsPathOffsetPlane::FitToPoints)
		{
			FVector Newell = FVector::ZeroVector;
			double Extent = 0.0;
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				const FVector A = Positions[Index] - Centroid;
				const FVector B = Positions[(Index + 1) % NumPoints] - Centroid;
				Newell += A ^ B;
				Extent = FMath::Max(Extent, A.Size());
			}
			if (Newell.Size() <= 1e-9 * FMath::Max(1.0, Extent * Extent))
			{
				PathOffsetError(Context, FText::Format(LOCTEXT("NoFitPlane",
					"input {0}: Plane is Fit To Points but its {1} points are in a line, so no plane can be fitted; use Plane Normal instead."),
					FText::AsNumber(InputIndex), FText::AsNumber(NumPoints)));
				continue;
			}
			Normal = Newell.GetSafeNormal();
			if (FVector::DotProduct(Normal, PlaneHint) < 0.0)
			{
				Normal = -Normal;
			}
		}
		const FVector U = (Normal ^ (FMath::Abs(Normal.Z) < 0.9 ? FVector::UpVector : FVector::ForwardVector)).GetSafeNormal();
		const FVector V = Normal ^ U;

		// Plane coordinates and heights, with consecutive duplicates dropped (each kept point remembers its source index).
		TArray<FVector2d> Plan;
		TArray<double> Heights;
		TArray<int32> SourceIndices;
		double Scale = 1.0;
		for (const FVector& P : Positions)
		{
			Scale = FMath::Max(Scale, (P - Centroid).GetAbsMax());
		}
		const double DuplicateTolerance = 1e-6 * Scale;
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			const FVector Local = Positions[Index] - Centroid;
			const FVector2d Point(FVector::DotProduct(Local, U), FVector::DotProduct(Local, V));
			if (!Plan.IsEmpty() && FVector2d::Distance(Plan.Last(), Point) <= DuplicateTolerance)
			{
				continue;
			}
			Plan.Add(Point);
			Heights.Add(FVector::DotProduct(Local, Normal));
			SourceIndices.Add(Index);
		}
		if (bClosed && Plan.Num() > 1 && FVector2d::Distance(Plan.Last(), Plan[0]) <= DuplicateTolerance)
		{
			Plan.Pop();
			Heights.Pop();
			SourceIndices.Pop();
		}
		if (Plan.Num() < (bClosed ? 3 : 2))
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("TooFewDistinct",
				"input {0} has {1} distinct points in the offset plane; a {2} path needs at least {3}."),
				FText::AsNumber(InputIndex), FText::AsNumber(Plan.Num()),
				bClosed ? LOCTEXT("ClosedWord", "closed") : LOCTEXT("OpenWord", "open"), FText::AsNumber(bClosed ? 3 : 2)));
			continue;
		}
		const TPolygon2<double> SourcePolygon(Plan);
		const double SourceArea = SourcePolygon.SignedArea();
		if (bClosed && FMath::Abs(SourceArea) <= 1e-9 * Scale * Scale)
		{
			PathOffsetError(Context, FText::Format(LOCTEXT("ZeroArea",
				"input {0} is closed but encloses no area in the offset plane (its points are in a line seen along the plane normal), so it cannot be offset."),
				FText::AsNumber(InputIndex)));
			continue;
		}

		// ── Offset ────────────────────────────────────────────────────────────
		TArray<FPathOffsetPiece> Pieces;
		const bool bRound = Settings->Join == EPCGUtilsPathOffsetJoin::Round && FMath::Abs(Distance) >= PathOffsetMinRoundDistance;
		const EPolygonOffsetJoinType JoinType = bRound ? EPolygonOffsetJoinType::Round
			: (Settings->Join == EPCGUtilsPathOffsetJoin::Square ? EPolygonOffsetJoinType::Square : EPolygonOffsetJoinType::Miter);
		// Exactly N segments per quarter turn: the engine caps its own (much finer) step count at MaxStepsPerRadian.
		const double MaxStepsPerRadian = (Settings->RoundSegmentsPerQuarter - 0.01) / UE_HALF_PI;
		const double StepsScale = 1e6;
		const double MitreLimit = Settings->Join == EPCGUtilsPathOffsetJoin::Mitre ? Settings->MitreLimit : 2.0;
		if (bClosed || Settings->OpenPathMode == EPCGUtilsPathOffsetOpenMode::Outline)
		{
			EPolygonOffsetEndType EndType = EPolygonOffsetEndType::Polygon;
			double Amount = Distance;
			if (!bClosed)
			{
				// Clipper2 strokes an open path with half its delta on each side, so the full width is passed.
				Amount = 2.0 * FMath::Abs(Distance);
				switch (Settings->OutlineEnds)
				{
				case EPCGUtilsPathOffsetOutlineEnds::Round:
					EndType = FMath::Abs(Distance) >= PathOffsetMinRoundDistance ? EPolygonOffsetEndType::Round : EPolygonOffsetEndType::Square;
					break;
				case EPCGUtilsPathOffsetOutlineEnds::Square: EndType = EPolygonOffsetEndType::Square; break;
				default: EndType = EPolygonOffsetEndType::Butt; break;
				}
			}
			const TArray<FGeneralPolygon2d> InPolygons = {FGeneralPolygon2d(SourcePolygon)};
			TArray<FGeneralPolygon2d> Result;
			if (!PolygonsOffset(Amount, InPolygons, Result, /*bCopyInputOnFailure=*/false, MitreLimit, JoinType, EndType,
				MaxStepsPerRadian, StepsScale))
			{
				PathOffsetError(Context, FText::Format(LOCTEXT("OffsetFailed", "input {0}: the engine's polygon offset failed for Distance {1}."),
					FText::AsNumber(InputIndex), FText::AsNumber(Distance)));
				continue;
			}
			// Outers wind like a closed input (an outline: counter-clockwise in the plane basis); holes the other way.
			const bool bWantPositive = bClosed ? SourceArea > 0.0 : true;
			for (const FGeneralPolygon2d& Polygon : Result)
			{
				FPathOffsetPiece& Outer = Pieces.AddDefaulted_GetRef();
				Outer.Points = Polygon.GetOuter().GetVertices();
				if ((TPolygon2<double>(Outer.Points).SignedArea() > 0.0) != bWantPositive)
				{
					Algo::Reverse(Outer.Points);
				}
				for (const TPolygon2<double>& Hole : Polygon.GetHoles())
				{
					FPathOffsetPiece& HolePiece = Pieces.AddDefaulted_GetRef();
					HolePiece.Points = Hole.GetVertices();
					HolePiece.bHole = true;
					if ((Hole.SignedArea() > 0.0) == bWantPositive)
					{
						Algo::Reverse(HolePiece.Points);
					}
				}
			}
		}
		else
		{
			FPathOffsetPiece& Piece = Pieces.AddDefaulted_GetRef();
			Piece.bClosed = false;
			Piece.Points = PathOffsetParallel(Plan, Distance, Settings->Join, Settings->MitreLimit, Settings->RoundSegmentsPerQuarter);
		}
		Pieces.RemoveAll([](const FPathOffsetPiece& Piece) { return Piece.Points.Num() < (Piece.bClosed ? 3 : 2); });
		if (Pieces.IsEmpty())
		{
			PathOffsetWarning(Context, FText::Format(LOCTEXT("Empty",
				"input {0}: offsetting by {1} left nothing (the path is narrower than twice the distance), so nothing was emitted for it."),
				FText::AsNumber(InputIndex), FText::AsNumber(Distance)));
			continue;
		}

		// ── Output: one data per piece, initialised from the input ───────────
		const FConstPCGPointValueRanges SourceRanges(Source);
		const UPCGMetadata* SourceMetadata = Source->ConstMetadata();
		const FPCGMetadataDomain* SourceElements = SourceMetadata ? SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
		for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
		{
			const FPathOffsetPiece& Piece = Pieces[PieceIndex];
			UPCGPointArrayData* Output = FPCGContext::NewObject_AnyThread<UPCGPointArrayData>(Context);
			FPCGInitializeFromDataParams InitParams(Source);
			// The point count changes, so the points are written here rather than parented to the input's.
			InitParams.bInheritSpatialData = false;
			Output->InitializeFromDataWithParams(InitParams);
			Output->SetNumPoints(Piece.Points.Num(), /*bInitializeValues=*/false);
			Output->AllocateProperties(EPCGPointNativeProperties::All);
			FPCGPointValueRanges OutRanges(Output, /*bAllocate=*/false);
			UPCGMetadata* OutMetadata = Output->MutableMetadata();
			FPCGMetadataDomain* OutElements = OutMetadata ? OutMetadata->GetMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;

			for (int32 Index = 0; Index < Piece.Points.Num(); ++Index)
			{
				const FVector2d& Point2 = Piece.Points[Index];
				int32 Segment = 0;
				double Alpha = 0.0;
				PathOffsetNearest(Plan, bClosed, Point2, Segment, Alpha);
				const int32 Next = (Segment + 1) % Plan.Num();
				const double Height = FMath::Lerp(Heights[Segment], Heights[Next], Alpha);
				const FVector Position = Centroid + U * Point2.X + V * Point2.Y + Normal * Height;
				const int32 StartIndex = SourceIndices[Segment];
				const int32 EndIndex = SourceIndices[Next];

				// Default-constructed: PCGInvalidEntryKey, so no uninitialised metadata key escapes.
				FPCGPoint OutPoint{};
				if (Settings->Inheritance != EPCGUtilsPathOffsetInheritance::None)
				{
					const FPCGPoint StartPoint = SourceRanges.GetPoint(StartIndex);
					const FPCGPoint EndPoint = SourceRanges.GetPoint(EndIndex);
					const FPCGPoint& NearestPoint = Alpha < 0.5 ? StartPoint : EndPoint;
					OutPoint = NearestPoint;
					const bool bBlend = Settings->Inheritance == EPCGUtilsPathOffsetInheritance::Interpolate
						&& StartIndex != EndIndex && Alpha > 0.0 && Alpha < 1.0;
					if (bBlend)
					{
						const float A = static_cast<float>(Alpha);
						OutPoint.Density = FMath::Lerp(StartPoint.Density, EndPoint.Density, A);
						OutPoint.Color = FMath::Lerp(StartPoint.Color, EndPoint.Color, Alpha);
						OutPoint.BoundsMin = FMath::Lerp(StartPoint.BoundsMin, EndPoint.BoundsMin, Alpha);
						OutPoint.BoundsMax = FMath::Lerp(StartPoint.BoundsMax, EndPoint.BoundsMax, Alpha);
						OutPoint.Steepness = FMath::Lerp(StartPoint.Steepness, EndPoint.Steepness, A);
						OutPoint.Transform.SetRotation(FQuat::Slerp(StartPoint.Transform.GetRotation(), EndPoint.Transform.GetRotation(), Alpha));
						OutPoint.Transform.SetScale3D(FMath::Lerp(StartPoint.Transform.GetScale3D(), EndPoint.Transform.GetScale3D(), Alpha));
						if (OutElements && SourceElements && StartPoint.MetadataEntry != EndPoint.MetadataEntry)
						{
							// Seeded from the nearer point, so attributes that cannot interpolate keep its value.
							PCGMetadataEntryKey BlendedKey = PCGInvalidEntryKey;
							OutElements->InitializeOnSet(BlendedKey, NearestPoint.MetadataEntry, SourceElements);
							TStaticArray<TPair<PCGMetadataEntryKey, float>, 2> Weights;
							Weights[0] = {StartPoint.MetadataEntry, 1.0f - A};
							Weights[1] = {EndPoint.MetadataEntry, A};
							OutElements->ComputeWeightedAttribute(BlendedKey, Weights, SourceElements);
							OutPoint.MetadataEntry = BlendedKey;
						}
					}
				}
				else
				{
					OutPoint.Color = FVector4::One();
					OutPoint.Density = 1.0f;
				}
				OutPoint.Transform.SetLocation(Position);
				OutPoint.Seed = PCGHelpers::ComputeSeedFromPosition(Position);
				OutRanges.SetFromPoint(Index, OutPoint);
			}

			if (OutMetadata)
			{
				auto WriteData = [OutMetadata]<typename T>(FName Name, const T& Value)
				{
					// Override the parent: the input's value (an open path's IsClosed = false) is not this output's.
					if (FPCGMetadataAttribute<T>* Attribute = OutMetadata->FindOrCreateAttribute<T>(
						FPCGAttributeIdentifier(Name, PCGMetadataDomainID::Data), Value, /*bAllowsInterpolation=*/false,
						/*bOverrideParent=*/true, /*bOverwriteIfTypeMismatch=*/true))
					{
						Attribute->SetDefaultValue(Value);
						if (FPCGMetadataDomain* DataDomain = OutMetadata->GetMetadataDomain(PCGMetadataDomainID::Data))
						{
							if (DataDomain->GetItemCountForChild() > 0)
							{
								Attribute->SetValue(PCGFirstEntryKey, Value);
							}
						}
					}
				};
				if (Piece.bClosed && !Settings->ClosedAttributeName.IsNone())
				{
					WriteData(Settings->ClosedAttributeName, true);
				}
				if (bWritePieceIndex)
				{
					WriteData(Settings->PieceIndexAttributeName, PieceIndex);
				}
				if (bWriteIsHole)
				{
					WriteData(Settings->IsHoleAttributeName, Piece.bHole);
				}
			}

			FPCGTaggedData& Tagged = Context->OutputData.TaggedData.Add_GetRef(Input);
			Tagged.Data = Output;
			Tagged.Pin = PCGPinConstants::DefaultOutputLabel;
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
