// Copyright Max Harris

#include "Elements/Fracture/PCGPathFracture.h"

#include "CompGeom/PolygonTriangulation.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGSplineData.h"
#include "Data/PCGUtilsDynMeshData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMeshEditor.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Geometry/PCGUtilsDynMeshPathReader.h"
#include "Geometry/PCGUtilsDynMeshPathSweep.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Materials/MaterialInterface.h"
#include "MeshQueries.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsFracture.h"
#include "Utils/PCGLogErrors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPathFracture)

#define LOCTEXT_NAMESPACE "PCGPathFracture"

namespace
{
	using namespace UE::Geometry;
	namespace Sweep = PCGUtilsDynMeshPathSweep;

	void PathFractureError(FPCGContext* Context, const FText& Body)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ErrorPrefix", "Fracture | Path: {0}"), Body), Context);
	}

	/** One cross-section along a path: where it is, and the width and depth there. */
	struct FPathFractureRing
	{
		Sweep::FSegmentSample Sample;
		double Width = 0.0;
		double Depth = 0.0;
	};

	/**
	 * The cross-section's outline, as (right, up) offsets from the path, wound the same way for every shape. The top
	 * two corners sit SurfaceOffset above the path with straight sides down to it, so the overlap above the surface
	 * never changes the shape below it.
	 */
	void PathFractureOutline(EPCGPathFractureCrossSection Shape, double Width, double Depth, double SurfaceOffset,
		TArray<FVector2D>& Out)
	{
		const double Half = 0.5 * Width;
		Out.Reset();
		Out.Emplace(-Half, SurfaceOffset);
		Out.Emplace(Half, SurfaceOffset);
		switch (Shape)
		{
		case EPCGPathFractureCrossSection::Wedge:
			Out.Emplace(Half, 0.0);
			Out.Emplace(0.0, -Depth);
			Out.Emplace(-Half, 0.0);
			break;
		case EPCGPathFractureCrossSection::Round:
		{
			constexpr int32 Steps = 8;
			for (int32 Step = 0; Step <= Steps; ++Step)
			{
				const double Angle = -UE_DOUBLE_PI * static_cast<double>(Step) / Steps;
				Out.Emplace(Half * FMath::Cos(Angle), Depth * FMath::Sin(Angle));
			}
			break;
		}
		default:
			Out.Emplace(Half, -Depth);
			Out.Emplace(-Half, -Depth);
			break;
		}
	}

	/** Makes Mesh face outwards: a closed mesh wound inside out has a negative volume. */
	void PathFractureFaceOutwards(FDynamicMesh3& Mesh)
	{
		if (TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh).X < 0.0)
		{
			Mesh.ReverseOrientation();
		}
	}

	/** The cross-sections of Path in order: one at every point, plus Subdivisions inside each curved segment. */
	void PathFractureRings(const Sweep::FPath& Path, const Sweep::FSweepOptions& Options, int32 Subdivisions,
		const TPCGUtilsPointValues<double>& Widths, const TPCGUtilsPointValues<double>& Depths, TArray<FPathFractureRing>& OutRings)
	{
		const TArray<FQuat> Frames = Sweep::ComputePointFrames(Path, Options);
		const TArray<Sweep::FCornerMitre> Mitres = Sweep::ComputeCornerMitres(Path, Options);
		const int32 NumPoints = Path.Points.Num();
		const int32 NumSegments = Path.NumSegments();
		const int32 Inner = Options.bUseTangents ? FMath::Max(0, Subdivisions) : 0;

		for (int32 Segment = 0; Segment < NumSegments; ++Segment)
		{
			const int32 Next = (Segment + 1) % NumPoints;
			// The last ring of an open path is its end point; a closed path's last segment runs back to ring 0.
			const int32 LastStep = (!Path.bClosed && Segment == NumSegments - 1) ? Inner + 1 : Inner;
			for (int32 Step = 0; Step <= LastStep; ++Step)
			{
				const double T = static_cast<double>(Step) / (Inner + 1);
				FPathFractureRing& Ring = OutRings.AddDefaulted_GetRef();
				Ring.Sample = Sweep::EvaluateSegment(Path, Frames, Segment, T, Options, Mitres);
				Ring.Width = FMath::Lerp(Widths.Get(Segment), Widths.Get(Next), T);
				Ring.Depth = FMath::Lerp(Depths.Get(Segment), Depths.Get(Next), T);
			}
		}
	}

	/** A channel along the rings: the outline at every ring, bridged, with flat caps on an open path. */
	void PathFractureBuildChannel(const TArray<FPathFractureRing>& Rings, bool bClosed, EPCGPathFractureCrossSection Shape,
		double SurfaceOffset, FDynamicMesh3& OutMesh, int32& OutRejectedTriangles)
	{
		TArray<FVector2D> Outline;
		int32 OutlineNum = 0;
		for (const FPathFractureRing& Ring : Rings)
		{
			PathFractureOutline(Shape, Ring.Width, Ring.Depth, SurfaceOffset, Outline);
			OutlineNum = Outline.Num();
			for (const FVector2D& Offset : Outline)
			{
				OutMesh.AppendVertex(Ring.Sample.Position + Sweep::PlaceOffset(Ring.Sample, Offset));
			}
		}

		auto Add = [&OutMesh, &OutRejectedTriangles](int32 A, int32 B, int32 C)
		{
			if (OutMesh.AppendTriangle(A, B, C) < 0)
			{
				++OutRejectedTriangles;
			}
		};
		auto Vertex = [OutlineNum](int32 Ring, int32 Corner) { return Ring * OutlineNum + (Corner % OutlineNum); };

		const int32 NumRings = Rings.Num();
		const int32 NumSpans = bClosed ? NumRings : NumRings - 1;
		for (int32 Span = 0; Span < NumSpans; ++Span)
		{
			const int32 Next = (Span + 1) % NumRings;
			for (int32 Corner = 0; Corner < OutlineNum; ++Corner)
			{
				const int32 A = Vertex(Span, Corner), B = Vertex(Span, Corner + 1);
				const int32 C = Vertex(Next, Corner + 1), D = Vertex(Next, Corner);
				Add(A, B, C);
				Add(A, C, D);
			}
		}

		if (!bClosed)
		{
			// Every outline is convex, so a fan from its first corner caps it. The two caps face opposite ways.
			for (int32 Corner = 1; Corner + 1 < OutlineNum; ++Corner)
			{
				Add(Vertex(0, 0), Vertex(0, Corner + 1), Vertex(0, Corner));
				Add(Vertex(NumRings - 1, 0), Vertex(NumRings - 1, Corner), Vertex(NumRings - 1, Corner + 1));
			}
		}
	}

	/**
	 * Everything a closed loop encloses: the loop's outline, seen along the cut direction, from SurfaceOffset above each
	 * ring down to that ring's depth. False when the outline cannot be triangulated.
	 */
	bool PathFractureBuildFilled(const TArray<FPathFractureRing>& Rings, const FVector& Up, double SurfaceOffset,
		FDynamicMesh3& OutMesh, int32& OutRejectedTriangles)
	{
		const int32 Num = Rings.Num();
		FVector AxisX, AxisY;
		Up.FindBestAxisVectors(AxisX, AxisY);

		TArray<FVector2d> Flat;
		Flat.Reserve(Num);
		for (const FPathFractureRing& Ring : Rings)
		{
			Flat.Emplace(Ring.Sample.Position | AxisX, Ring.Sample.Position | AxisY);
		}

		TArray<FIndex3i> Triangles;
		PolygonTriangulation::TriangulateSimplePolygon(Flat, Triangles, /*bOrientAsHoleFill=*/false);
		if (Triangles.IsEmpty())
		{
			return false;
		}

		// Wind every top triangle the way the loop runs, so the walls below can be wound against it.
		auto Cross = [&Flat](int32 A, int32 B, int32 C)
		{
			return (Flat[B].X - Flat[A].X) * (Flat[C].Y - Flat[A].Y) - (Flat[B].Y - Flat[A].Y) * (Flat[C].X - Flat[A].X);
		};
		double LoopArea = 0.0;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FVector2d& A = Flat[Index];
			const FVector2d& B = Flat[(Index + 1) % Num];
			LoopArea += A.X * B.Y - B.X * A.Y;
		}

		for (const FPathFractureRing& Ring : Rings)
		{
			OutMesh.AppendVertex(Ring.Sample.Position + Up * SurfaceOffset);
		}
		for (const FPathFractureRing& Ring : Rings)
		{
			OutMesh.AppendVertex(Ring.Sample.Position - Up * Ring.Depth);
		}

		auto Add = [&OutMesh, &OutRejectedTriangles](int32 A, int32 B, int32 C)
		{
			if (OutMesh.AppendTriangle(A, B, C) < 0)
			{
				++OutRejectedTriangles;
			}
		};
		for (const FIndex3i& Triangle : Triangles)
		{
			int32 A = Triangle.A, B = Triangle.B, C = Triangle.C;
			if ((Cross(A, B, C) < 0.0) != (LoopArea < 0.0))
			{
				Swap(B, C);
			}
			Add(A, B, C);
			Add(Num + A, Num + C, Num + B);
		}
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const int32 Next = (Index + 1) % Num;
			Add(Next, Index, Num + Index);
			Add(Next, Num + Index, Num + Next);
		}
		return true;
	}

	/** True when Mesh is a closed surface: every edge has two triangles. */
	bool PathFractureIsClosed(const FDynamicMesh3& Mesh)
	{
		return Mesh.TriangleCount() > 0 && Mesh.IsClosed();
	}
}

// --- Factory ---------------------------------------------------------------------------------------------

FString UPCGPathFractureFactoryData::GetOperationDescription() const
{
	return FString::Printf(TEXT("Path (%d path%s)"), NumPaths, NumPaths == 1 ? TEXT("") : TEXT("s"));
}

// --- Settings --------------------------------------------------------------------------------------------

void UPCGPathFractureSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bConvertPathsToLocalSpace, /*bOldDefault=*/true);
}

#if WITH_EDITOR
FText UPCGPathFractureSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Fracture | Path");
}

FText UPCGPathFractureSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Cuts the targeted bones along paths. A closed cutter is built along every path (a channel with the chosen "
		"Cross Section, Width and Depth, or for a closed path in Filled mode everything the loop encloses) and the "
		"cut is made as Fracture | Mesh makes it. All paths are combined into one cutter, so crossing paths make one "
		"cut. The material inside the cutter becomes its own pieces; it is not removed. To leave a visible crack, "
		"select those pieces afterwards and prune them. Emits a Fracture operation - connect it to GC | Fracture, "
		"which decides which bones it applies to. Cutter outputs the cutter mesh, to look at or to select with.");
}

FString UPCGPathFractureSettings::GetAdditionalTitleInformation() const
{
	if (ClosedPathMode == EPCGPathFractureClosedPathMode::Filled)
	{
		return TEXT("Filled");
	}
	return StaticEnum<EPCGPathFractureCrossSection>()->GetDisplayNameTextByValue(static_cast<int64>(CrossSection)).ToString();
}
#endif

TArray<FPCGPinProperties> UPCGPathFractureSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& Paths = Pins.Emplace_GetRef(PCGPathFractureConstants::PathsInputPin,
		EPCGDataType::Point | EPCGDataType::Spline, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true,
		LOCTEXT("PathsTooltip", "The paths to cut along: point data with its points in path order, or splines. "
			"Every path adds to one cutter."));
	Paths.SetRequiredPin();
	return Pins;
}

TArray<FPCGPinProperties> UPCGPathFractureSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins = Super::OutputPinProperties();
	Pins.Emplace(PCGPathFractureConstants::CutterOutputPin, EPCGDataType::DynamicMesh, /*bAllowMultipleConnections=*/true,
		/*bAllowMultipleData=*/false,
		LOCTEXT("CutterTooltip", "The cutter that was built from the paths, in the collection's space."));
	return Pins;
}

UPCGUtilsFractureFactoryData* UPCGPathFractureSettings::CreateFractureFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	const TArray<FPCGTaggedData> PathInputs = InContext->InputData.GetInputsByPin(PCGPathFractureConstants::PathsInputPin);
	if (PathInputs.IsEmpty())
	{
		PathFractureError(InContext, LOCTEXT("NoPaths", "nothing is connected to Paths, so there is nothing to cut along."));
		return nullptr;
	}

	FVector FixedUp = FVector::UpVector;
	if (CutDirection == EPCGPathFractureCutDirection::Fixed)
	{
		if (FixedDirection.ContainsNaN() || FixedDirection.IsNearlyZero())
		{
			PathFractureError(InContext, FText::Format(LOCTEXT("ZeroDirection",
				"Fixed Direction is {0}; it must be a finite direction that is not zero."), FText::FromString(FixedDirection.ToString())));
			return nullptr;
		}
	}

	const double Overlap = FMath::Max(0.0, SurfaceOffset);
	const FTransform LocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		InContext, /*MeshData=*/nullptr, bConvertWorldToLocal);
	if (CutDirection == EPCGPathFractureCutDirection::Fixed)
	{
		// Fixed Direction is given in the paths' space, so it goes into the collection's space with them.
		FixedUp = -LocalToWorld.InverseTransformVectorNoScale(FixedDirection).GetSafeNormal();
	}
	// The paths are scaled into the collection's space, so the cutter's dimensions are too.
	const FVector SpaceScale = LocalToWorld.GetScale3D();
	const double DimensionScale = SpaceScale.IsNearlyZero() ? 1.0 : 1.0 / FMath::Max(UE_DOUBLE_SMALL_NUMBER, FMath::Abs(SpaceScale.X));

	PCGUtilsDynMeshPathReader::FOptions ReadOptions;
	ReadOptions.ClosedAttributeName = PathClosedAttributeName;

	TSharedRef<FDynamicMesh3> Cutter = MakeShared<FDynamicMesh3>();
	Cutter->EnableAttributes();
	Cutter->Attributes()->EnableMaterialID();
	int32 NumParts = 0;
	bool bAnyFailed = false;

	for (int32 PathIndex = 0; PathIndex < PathInputs.Num(); ++PathIndex)
	{
		const UPCGData* Data = PathInputs[PathIndex].Data;
		const FText Index = FText::AsNumber(PathIndex);

		Sweep::FPath Path;
		FText Error;
		if (!PCGUtilsDynMeshPathReader::ReadPath(Data, ReadOptions, LocalToWorld, PathIndex, Path, Error))
		{
			PathFractureError(InContext, Error);
			bAnyFailed = true;
			continue;
		}

		const int32 NumPoints = Path.Points.Num();
		const int32 MinPoints = Path.bClosed ? 3 : 2;
		if (NumPoints < MinPoints)
		{
			PathFractureError(InContext, FText::Format(LOCTEXT("TooFewPoints",
				"Paths input {0} has {1} point(s); {2} path needs at least {3}."), Index, FText::AsNumber(NumPoints),
				Path.bClosed ? LOCTEXT("AClosed", "a closed") : LOCTEXT("AnOpen", "an open"), FText::AsNumber(MinPoints)));
			bAnyFailed = true;
			continue;
		}

		const bool bFilled = Path.bClosed && ClosedPathMode == EPCGPathFractureClosedPathMode::Filled;
		const UPCGBasePointData* PointData = Cast<const UPCGBasePointData>(Data);

		// Width and depth: the constant, or per point from point data.
		TPCGUtilsPointValues<double> Widths, Depths;
		auto ReadDimension = [&](const FPCGUtilsPointShorthandDoubleAbs& Shorthand, const FText& Label, TPCGUtilsPointValues<double>& Out)
		{
			if (Shorthand.IsAttribute() && !PointData)
			{
				PathFractureError(InContext, FText::Format(LOCTEXT("SplineAttribute",
					"Paths input {0} is a spline, which has no points to read {1} from ('{2}'). Set {1} to Constant, or "
					"convert the spline to points first."), Index, Label, Shorthand.Attribute.GetDisplayText()));
				return false;
			}
			FText ReadError;
			if (!Shorthand.TryRead(PointData, Out, ReadError, Label, PathIndex))
			{
				PathFractureError(InContext, ReadError);
				return false;
			}
			const int32 Count = Out.IsPerPoint() ? Out.PerPoint.Num() : 1;
			for (int32 Point = 0; Point < Count; ++Point)
			{
				const double Value = Out.Get(Point);
				if (!FMath::IsFinite(Value) || Value <= 0.0)
				{
					PathFractureError(InContext, Out.IsPerPoint()
						? FText::Format(LOCTEXT("BadDimensionPoint", "Paths input {0}, point {1}: {2} is {3}; it must be more than 0."),
							Index, FText::AsNumber(Point), Label, FText::AsNumber(Value))
						: FText::Format(LOCTEXT("BadDimension", "Paths input {0}: {1} is {2}; it must be more than 0."),
							Index, Label, FText::AsNumber(Value)));
					return false;
				}
			}
			if (Out.IsPerPoint())
			{
				for (double& Value : Out.PerPoint)
				{
					Value *= DimensionScale;
				}
			}
			else
			{
				Out.Single *= DimensionScale;
			}
			return true;
		};
		if (!ReadDimension(Depth, LOCTEXT("DepthLabel", "Depth"), Depths)
			|| (!bFilled && !ReadDimension(Width, LOCTEXT("WidthLabel", "Width"), Widths)))
		{
			bAnyFailed = true;
			continue;
		}
		if (bFilled)
		{
			Widths.Single = 1.0;
		}

		if (CutDirection == EPCGPathFractureCutDirection::Fixed)
		{
			const FQuat Rotation = FRotationMatrix::MakeFromZ(FixedUp).ToQuat();
			for (Sweep::FPathPoint& Point : Path.Points)
			{
				Point.Rotation = Rotation;
			}
		}

		Sweep::FSweepOptions Options;
		Options.Orientation = Sweep::EOrientation::FollowPath;
		// Point paths run straight unless smoothed; splines follow their curve.
		Options.bUseTangents = !Path.bTangentsDerived || bSmoothPointPaths;
		Options.bUsePointScale = false;
		Options.CornerMode = Sweep::ECornerMode::Mitre;
		Sweep::SharpenCorners(Path, Options);

		TArray<FPathFractureRing> Rings;
		PathFractureRings(Path, Options, CurveSubdivisions, Widths, Depths, Rings);

		FDynamicMesh3 Part;
		int32 RejectedTriangles = 0;
		const double PartOverlap = Overlap * DimensionScale;
		if (bFilled)
		{
			FVector Up = FixedUp;
			if (CutDirection == EPCGPathFractureCutDirection::PathDown)
			{
				Up = FVector::ZeroVector;
				for (const FPathFractureRing& Ring : Rings)
				{
					Up += Ring.Sample.Rotation.GetAxisZ();
				}
				if (!Up.Normalize())
				{
					PathFractureError(InContext, FText::Format(LOCTEXT("NoAverageUp",
						"Paths input {0}: the points' up axes cancel out, so a Filled loop has no single cut direction. "
						"Set Cut Direction to Fixed."), Index));
					bAnyFailed = true;
					continue;
				}
			}
			if (!PathFractureBuildFilled(Rings, Up, PartOverlap, Part, RejectedTriangles))
			{
				PathFractureError(InContext, FText::Format(LOCTEXT("NotTriangulated",
					"Paths input {0}: the closed loop could not be filled. Seen along the cut direction it has no area."), Index));
				bAnyFailed = true;
				continue;
			}
		}
		else
		{
			PathFractureBuildChannel(Rings, Path.bClosed, CrossSection, PartOverlap, Part, RejectedTriangles);
		}

		if (RejectedTriangles > 0 || !PathFractureIsClosed(Part))
		{
			PathFractureError(InContext, bFilled
				? FText::Format(LOCTEXT("FilledNotSolid",
					"Paths input {0}: the filled loop did not make a closed cutter. The loop probably crosses itself seen "
					"along the cut direction, or repeats a point."), Index)
				: FText::Format(LOCTEXT("ChannelNotSolid",
					"Paths input {0}: the channel did not make a closed cutter. The path probably repeats a point."), Index));
			bAnyFailed = true;
			continue;
		}

		PathFractureFaceOutwards(Part);
		PCGMeshFractureCutter::EnsureNormals(Part);
		FMeshIndexMappings Mappings;
		FDynamicMeshEditor(&Cutter.Get()).AppendMesh(&Part, Mappings);
		++NumParts;
	}

	// A path that failed has already said why. Cutting with the rest would silently drop part of the pattern.
	if (bAnyFailed || NumParts == 0)
	{
		return nullptr;
	}

	// One path cannot need a union unless it overlaps itself, which is exactly when the union matters, so it always runs.
	if (!PCGMeshFractureCutter::Finish(Cutter.Get(), bSelfUnionInput, LOCTEXT("NodeLabel", "Fracture | Path"), InContext))
	{
		return nullptr;
	}

	UPCGPathFractureFactoryData* Factory = InFactory
		? Cast<UPCGPathFractureFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGPathFractureFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	const FAxisAlignedBox3d Bounds = Cutter->GetBounds();
	Factory->CutterBounds = FBox(Bounds.Min, Bounds.Max);
	Factory->CuttingMesh = Cutter;
	Factory->CutDistribution = EMeshCutterCutDistribution::SingleCut;
	Factory->ChanceToFracture = 1.0f;
	Factory->bSplitIslands = bSplitIslands;
	Factory->CloseVertexDistance = CloseVertexDistance;
	Factory->VertexToSurfaceBridgeDistance = VertexToSurfaceBridgeDistance;
	Factory->bSelfUnionInput = bSelfUnionInput;
	Factory->NumPaths = NumParts;

	// The cutter as mesh data, for looking at and for selecting the pieces inside it.
	if (UPCGUtilsDynMeshData* CutterData = PCGUtilsAsyncObjects::NewObject<UPCGUtilsDynMeshData>(InContext))
	{
		FDynamicMesh3 Copy(Cutter.Get());
		CutterData->Initialize(MoveTemp(Copy), TArray<UMaterialInterface*>());
		FPCGTaggedData& CutterOutput = InContext->OutputData.TaggedData.Emplace_GetRef();
		CutterOutput.Data = CutterData;
		CutterOutput.Pin = PCGPathFractureConstants::CutterOutputPin;
	}

	UE_LOG(LogPCGUtilsFracture, Verbose, TEXT("Path Fracture: cutter built from %d path(s), %d tri(s)%s"),
		NumParts, Cutter->TriangleCount(), bSelfUnionInput ? TEXT(" (self-unioned)") : TEXT(""));
	return Factory;
}

#undef LOCTEXT_NAMESPACE
