// Copyright Max Harris

#include "Elements/Fracture/PCGRadialFracture.h"

#include "Data/PCGBasePointData.h"
#include "Elements/Fracture/PCGUtilsFracturePieces.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Math/RandomStream.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGRadialFracture"

void FPCGRadialFracturePattern::AddToCrc(FArchiveCrc32& Ar) const
{
	FPCGRadialFracturePattern Local = *this;
	Ar << Local.Radius << Local.AngularSteps << Local.AngleOffset << Local.AngularNoise << Local.RadialSteps << Local.RadialStepExponent
		<< Local.RadialMinStep << Local.RadialNoise << Local.RadialVariability << Local.AngularVariability << Local.AxialVariability;
}

void PCGRadialFracture::AppendSites(const FPCGRadialFracturePattern& Pattern, const FVector& Center, const FVector& Axis,
	const double RadiusScale, FRandomStream& Stream, TArray<FVector>& OutSites)
{
	// A port of FRadialScatterPointsDataflowNode_v2::Evaluate (GeometryCollectionNodes), the Radial tool's sites.
	const int32 AngularSteps = FMath::Max(1, Pattern.AngularSteps);
	const int32 RadialSteps = FMath::Max(1, Pattern.RadialSteps);
	const double Radius = FMath::Max(0.0, static_cast<double>(Pattern.Radius) * RadiusScale);
	const double AngularStep = 2.0 * UE_DOUBLE_PI / AngularSteps;

	FVector Up = Axis.GetSafeNormal();
	if (Up.IsNearlyZero())
	{
		Up = FVector::UpVector;
	}
	FVector BasisX, BasisY;
	Up.FindBestAxisVectors(BasisX, BasisY);

	// One noise offset per wedge, shared by every ring.
	TArray<double> AngleStepOffsets;
	AngleStepOffsets.SetNumUninitialized(AngularSteps);
	for (double& Offset : AngleStepOffsets)
	{
		Offset = FMath::DegreesToRadians(Stream.FRandRange(-1.0f, 1.0f) * Pattern.AngularNoise);
	}

	// Ring radii follow (ring + 1) ^ exponent, the first pulled half a step in (there is no site at the centre),
	// then normalized so the last ring sits at Radius.
	TArray<double> RingRadii;
	RingRadii.SetNumUninitialized(RadialSteps);
	double StepOffset = 0.0;
	for (int32 Ring = 0; Ring < RadialSteps; ++Ring)
	{
		double Position = FMath::Pow(static_cast<double>(Ring + 1), static_cast<double>(Pattern.RadialStepExponent)) + StepOffset;
		if (Ring == 0)
		{
			Position *= 0.5;
			StepOffset = -Position;
		}
		RingRadii[Ring] = Position;
	}
	const double Normalize = RingRadii.Last() > 0.0 ? Radius / RingRadii.Last() : 0.0;
	for (double& RingRadius : RingRadii)
	{
		RingRadius *= Normalize;
	}
	for (double& RingRadius : RingRadii)
	{
		RingRadius += Stream.FRandRange(-static_cast<float>(FMath::Min(RingRadius, static_cast<double>(Pattern.RadialNoise))), Pattern.RadialNoise);
	}
	RingRadii.Sort();
	double LastRadius = 0.0;
	for (int32 Ring = 0; Ring < RadialSteps; ++Ring)
	{
		const double MinStep = Ring == 0 ? Pattern.RadialMinStep * 0.5 : Pattern.RadialMinStep;
		if (RingRadii[Ring] - LastRadius < MinStep)
		{
			RingRadii[Ring] = LastRadius + MinStep;
		}
		LastRadius = RingRadii[Ring];
	}

	// The engine adds a hair of radial jitter to work round a Voro++ failure on perfectly regular sites.
	const double RadialVariability = FMath::Max(Radius > 1.0 ? 0.0001 : 0.0, static_cast<double>(Pattern.RadialVariability));

	OutSites.Reserve(OutSites.Num() + RadialSteps * AngularSteps);
	for (int32 Ring = 0; Ring < RadialSteps; ++Ring)
	{
		double Angle = FMath::DegreesToRadians(static_cast<double>(Pattern.AngleOffset));
		for (int32 Wedge = 0; Wedge < AngularSteps; ++Wedge, Angle += AngularStep)
		{
			const double UseAngle = Angle + AngleStepOffsets[Wedge] + FMath::DegreesToRadians(Stream.FRand() * Pattern.AngularVariability);
			const double UseRadius = RingRadii[Ring] + Stream.FRand() * RadialVariability;
			const FVector Offset = UseRadius * (FMath::Cos(UseAngle) * BasisX + FMath::Sin(UseAngle) * BasisY);
			OutSites.Add(Center + Offset + Up * (Stream.FRandRange(-1.0f, 1.0f) * Pattern.AxialVariability));
		}
	}
}

TArray<FPCGRadialFractureCenter> UPCGRadialFractureFactoryData::ResolveCenters(const FBox& InBounds) const
{
	if (!Centers.IsEmpty())
	{
		return Centers;
	}
	FPCGRadialFractureCenter Center;
	Center.Location = InBounds.GetCenter() + CenterOffset;
	Center.Axis = Axis;
	return {Center};
}

TArray<FVector> UPCGRadialFractureFactoryData::MakeSites(const FBox& InBounds) const
{
	FRandomStream Stream(RandomSeed);
	TArray<FVector> PatternSites;
	for (const FPCGRadialFractureCenter& Center : ResolveCenters(InBounds))
	{
		PCGRadialFracture::AppendSites(Pattern, Center.Location, Center.Axis, Center.RadiusScale, Stream, PatternSites);
	}
	return PatternSites;
}

void UPCGRadialFractureFactoryData::DescribeCut(
	const FGeometryCollection& InCollection, const FDataflowTransformSelection& InTargetBones, FPCGUtilsFractureCutRecord& OutCut) const
{
	// Not the Voronoi factory's: its Sites are empty here, because the pattern is laid out when it runs.
	UPCGUtilsFractureFactoryData::DescribeCut(InCollection, InTargetBones, OutCut);
	if (Centers.IsEmpty() && !OutCut.BoundsBefore.IsValid)
	{
		return;
	}
	FPCGUtilsFractureDiagram& Diagram = OutCut.Diagrams.AddDefaulted_GetRef();
	Diagram.Sites = MakeSites(OutCut.BoundsBefore);

	const int32 Wedges = FMath::Max(1, Pattern.AngularSteps);
	const int32 Rings = FMath::Max(1, Pattern.RadialSteps);
	Diagram.Seeds.Reserve(Diagram.Sites.Num());
	for (int32 Site = 0; Site < Diagram.Sites.Num(); ++Site)
	{
		const int32 CenterSeed = PCGHelpers::ComputeSeed(RandomSeed, Site / (Rings * Wedges));
		Diagram.Seeds.Add(PCGHelpers::ComputeSeed(CenterSeed, (Site / Wedges) % Rings, Site % Wedges));
	}
}

void UPCGRadialFractureFactoryData::ComputeBoneAttributes(const FGeometryCollection& InCollection, int32 InFirstNewBone,
	const FPCGUtilsFractureCutRecord& InCut, FPCGUtilsFractureBoneValues& InOutValues) const
{
	Super::ComputeBoneAttributes(InCollection, InFirstNewBone, InCut, InOutValues);

	TArray<TOptional<double>>* CenterIndices = InOutValues.Find(EPCGUtilsFractureBoneAttribute::CenterIndex);
	TArray<TOptional<double>>* RingIndices = InOutValues.Find(EPCGUtilsFractureBoneAttribute::Ring);
	TArray<TOptional<double>>* WedgeIndices = InOutValues.Find(EPCGUtilsFractureBoneAttribute::Wedge);
	TArray<TOptional<double>>* Distances = InOutValues.Find(EPCGUtilsFractureBoneAttribute::DistanceToCenter);
	TArray<TOptional<double>>* Seeds = InOutValues.Find(EPCGUtilsFractureBoneAttribute::RadialSeed);
	if (InCut.Diagrams.IsEmpty() || (!CenterIndices && !RingIndices && !WedgeIndices && !Distances && !Seeds))
	{
		return;
	}

	const int32 Wedges = FMath::Max(1, Pattern.AngularSteps);
	const int32 Rings = FMath::Max(1, Pattern.RadialSteps);
	const TArray<FPCGRadialFractureCenter> PatternCenters = ResolveCenters(InCut.BoundsBefore);

	TArray<PCGUtilsFracturePieces::FPieceSite> Pieces;
	PCGUtilsFracturePieces::FindSites(InCollection, InFirstNewBone, InCut, LabelsGrout(), Pieces);
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		const PCGUtilsFracturePieces::FPieceSite& Piece = Pieces[Index];
		if (Piece.Site == INDEX_NONE)
		{
			continue;
		}
		const int32 CenterIndex = Piece.Site / (Rings * Wedges);
		if (CenterIndices) { (*CenterIndices)[Index] = CenterIndex; }
		if (RingIndices) { (*RingIndices)[Index] = (Piece.Site / Wedges) % Rings; }
		if (WedgeIndices) { (*WedgeIndices)[Index] = Piece.Site % Wedges; }
		if (Seeds) { (*Seeds)[Index] = InCut.Diagrams[Piece.Diagram].Seeds[Piece.Site]; }
		if (Distances)
		{
			// The same fallback as AppendSites, so a zero axis measures in the plane the pattern was laid in.
			const FPCGRadialFractureCenter& Center = PatternCenters[CenterIndex];
			const FVector Up = Center.Axis.GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
			(*Distances)[Index] = FVector::VectorPlaneProject(Piece.Center - Center.Location, Up).Size();
		}
	}
}

bool UPCGRadialFractureFactoryData::Fracture(
	FGeometryCollection& InOutCollection,
	const FDataflowTransformSelection& InTargetBones,
	FPCGContext* InContext,
	FPCGUtilsGeometryCollectionMutationResult& OutMutation) const
{
	const FText OperationName = LOCTEXT("RadialName", "Radial Fracture");

	// The sites are built here, not when authored: without Centers the pattern sits on the target's bounds.
	const FBox Bounds = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(InOutCollection);
	if (Centers.IsEmpty() && !Bounds.IsValid)
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NoBounds", "{0} could not compute the collection's bounds, which place the pattern when no Centers are connected."),
			OperationName), InContext);
		return false;
	}

	return FractureWithSites(InOutCollection, InTargetBones, MakeSites(Bounds), OperationName, InContext, OutMutation);
}

FText UPCGRadialFractureFactoryData::GetWorldSpaceSettingName() const
{
	return LOCTEXT("CentersAreWorldSpace", "Convert To Local Space");
}

FString UPCGRadialFractureFactoryData::GetOperationDescription() const
{
	return Centers.IsEmpty()
		? FString::Printf(TEXT("Radial (%d x %d)"), Pattern.RadialSteps, Pattern.AngularSteps)
		: FString::Printf(TEXT("Radial (%d x %d, %d centres)"), Pattern.RadialSteps, Pattern.AngularSteps, Centers.Num());
}

void UPCGRadialFractureFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}
	Pattern.AddToCrc(Ar);
	FVector LocalOffset = CenterOffset;
	FVector LocalAxis = Axis;
	Ar << LocalOffset << LocalAxis;
	for (const FPCGRadialFractureCenter& Center : Centers)
	{
		FVector Location = Center.Location;
		FVector CenterAxis = Center.Axis;
		double Scale = Center.RadiusScale;
		Ar << Location << CenterAxis << Scale;
	}
}

void UPCGRadialFractureSettings::PostLoad()
{
	Super::PostLoad();
	MigrateLegacySpaceSwitch(bCentersAreWorldSpace, /*bOldDefault=*/true);
}

#if WITH_EDITOR
FText UPCGRadialFractureSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Fracture | Radial");
}

FText UPCGRadialFractureSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Shatters the targeted bones into rings of wedges round a centre, like an impact, matching Fracture Mode's "
		"Radial tool. With nothing on Centers the pattern is centred on the target's bounds (plus Center Offset) and "
		"lies in the plane normal to Axis. Connect points to Centers to place patterns instead: each point adds one, "
		"centred on the point and lying in its X/Y plane, and all of them are cut together as one Voronoi diagram. "
		"Emits a Fracture operation for GC | Fracture to run.");
}

FString UPCGRadialFractureSettings::GetAdditionalTitleInformation() const
{
	return FString::Printf(TEXT("%d rings x %d"), Pattern.RadialSteps, Pattern.AngularSteps);
}
#endif

TArray<FPCGPinProperties> UPCGRadialFractureSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGRadialFractureConstants::CentersInputPin, EPCGDataType::Point, true, true);
	return Pins;
}

UPCGUtilsFractureFactoryData* UPCGRadialFractureSettings::CreateFractureFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	UPCGRadialFractureFactoryData* Factory = InFactory
		? Cast<UPCGRadialFractureFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGRadialFractureFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	// PCG points are world space; the collection lives in its source DynMesh's local space.
	const FTransform LocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(
		InContext, /*MeshData=*/nullptr, /*bConvertToLocalSpace=*/true);

	TArray<FPCGRadialFractureCenter> Centers;
	for (const FPCGTaggedData& Input : InContext->InputData.GetInputsByPin(PCGRadialFractureConstants::CentersInputPin))
	{
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Input.Data);
		if (!Points)
		{
			continue;
		}
		for (const FTransform& PointTransform : Points->GetConstTransformValueRange())
		{
			const FTransform Local = bConvertWorldToLocal ? PointTransform.GetRelativeTransform(LocalToWorld) : PointTransform;
			FPCGRadialFractureCenter& Center = Centers.AddDefaulted_GetRef();
			Center.Location = Local.GetLocation();
			Center.Axis = Local.GetUnitAxis(EAxis::Z);
			Center.RadiusScale = bScaleRadiusByPointScale ? PointTransform.GetScale3D().GetAbsMax() : 1.0;
		}
	}

	Factory->Pattern = Pattern;
	Factory->Centers = MoveTemp(Centers);
	Factory->CenterOffset = CenterOffset;
	Factory->Axis = Axis;
	Factory->RandomSeed = RandomSeed;
	Factory->ChanceToFracture = ChanceToFracture;
	Factory->Grout = Grout;
	Factory->bSplitIslands = bSplitIslands;
	Factory->bAddSurfaceNoise = bAddSurfaceNoise;
	Factory->Noise = Noise;
	Factory->SiteSpaceTransform = LocalToWorld;
	Factory->bSitesWereTreatedAsWorldSpace = bConvertWorldToLocal;
	return Factory;
}

#undef LOCTEXT_NAMESPACE
