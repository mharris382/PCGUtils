// Copyright Max Harris

#include "Elements/Fracture/PCGUniformVoronoiFracture.h"

#include "FractureEngineFracturing.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Helpers/PCGHelpers.h"
#include "Math/RandomStream.h"
#include "PCGContext.h"
#include "PCGUtilsFracture.h"
#include "PlanarCut.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"
#include "Elements/Fracture/PCGUtilsFractureGrout.h"

#define LOCTEXT_NAMESPACE "PCGUniformVoronoiFracture"

void UPCGUniformVoronoiFractureFactoryData::DescribeCut(
	const FGeometryCollection& InCollection, const FDataflowTransformSelection& InTargetBones, FPCGUtilsFractureCutRecord& OutCut) const
{
	Super::DescribeCut(InCollection, InTargetBones, OutCut);

	// FFractureEngineFracturing::UniformFracture scatters its sites itself and keeps them to itself, so this repeats its
	// steps: drop targets by chance, take the pieces under what is left, then scatter in their bounds.
	// PCGUtils.Fracture.Provenance.Uniform fails if the engine's steps change.
	FRandomStream Chance(RandomSeed);
	TArray<int32> Kept;
	for (int32 Bone = 0; Bone < InTargetBones.Num(); ++Bone)
	{
		if (InTargetBones.IsSelected(Bone) && Chance.GetFraction() < ChanceToFracture)
		{
			Kept.Add(Bone);
		}
	}
	TSet<int32> Cut;
	while (!Kept.IsEmpty())
	{
		const int32 Bone = Kept.Pop(EAllowShrinking::No);
		if (InCollection.SimulationType[Bone] == FGeometryCollection::ESimulationTypes::FST_Rigid)
		{
			Cut.Add(Bone);
		}
		else
		{
			Kept.Append(InCollection.Children[Bone].Array());
		}
	}

	TArray<FTransform> GlobalTransforms;
	PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(InCollection, GlobalTransforms);
	const int32 MinSites = FMath::Max(1, MinVoronoiSites);
	const int32 MaxSites = FMath::Max(MinSites, MaxVoronoiSites);
	auto Scatter = [&OutCut, MinSites, MaxSites](int32 CutBone, const FBox& Bounds, int32 Seed)
	{
		FPCGUtilsFractureDiagram& Diagram = OutCut.Diagrams.AddDefaulted_GetRef();
		Diagram.CutBone = CutBone;
		FRandomStream Stream(Seed);
		const FVector Extent(Bounds.Max - Bounds.Min);
		const int32 NumSites = Stream.RandRange(MinSites, MaxSites);
		for (int32 Site = 0; Site < NumSites; ++Site)
		{
			// Written exactly as the engine writes it: the order the three numbers are drawn in is the compiler's choice.
			Diagram.Sites.Emplace(Bounds.Min + FVector(Stream.FRand(), Stream.FRand(), Stream.FRand()) * Extent);
			Diagram.Seeds.Add(PCGHelpers::ComputeSeed(Seed, Site));
		}
	};

	FBox GroupBounds(ForceInit);
	for (const int32 Bone : Cut)
	{
		const FBox LocalBounds = PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(InCollection, Bone);
		if (InCollection.TransformToGeometryIndex[Bone] == INDEX_NONE)
		{
			continue;
		}
		const FBox Bounds = LocalBounds.TransformBy(GlobalTransforms[Bone]);
		if (bGroupFracture)
		{
			GroupBounds += Bounds;
		}
		else
		{
			Scatter(Bone, Bounds, RandomSeed + Bone);
		}
	}
	if (bGroupFracture && GroupBounds.IsValid)
	{
		Scatter(INDEX_NONE, GroupBounds, RandomSeed);
	}
}

bool UPCGUniformVoronoiFractureFactoryData::Fracture(
	FGeometryCollection& InOutCollection,
	const FDataflowTransformSelection& InTargetBones,
	FPCGContext* InContext,
	FPCGUtilsGeometryCollectionMutationResult& OutMutation) const
{
	// Checked here rather than left to the backend: FFractureEngineFracturing reports every failure as a bare
	// INDEX_NONE, so anything not caught up front becomes indistinguishable afterwards.
	if (!InTargetBones.AnySelected())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("NoTargets", "Uniform Voronoi Fracture was given no target bones."), InContext);
		return false;
	}

	TArray<FString> MissingAttributes;
	if (!PCGUtilsGeometryCollectionHelpers::ValidateFractureRequirements(InOutCollection, MissingAttributes))
	{
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("MalformedCollection",
				"Uniform Voronoi Fracture received a Geometry Collection missing the attribute(s) it requires: "
				"{0}. This is a bug in whichever node produced the collection, not a setting you can change."),
			FText::FromString(FString::Join(MissingAttributes, TEXT(", ")))), InContext);
		return false;
	}

	// A Voronoi diagram of one site has no dividing planes, so it can never cut anything.
	const int32 MinSites = FMath::Max(1, MinVoronoiSites);
	const int32 MaxSites = FMath::Max(MinSites, MaxVoronoiSites);
	if (MaxSites < 2)
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("TooFewSites",
				"Uniform Voronoi Fracture needs at least 2 sites to define a cut. Raise Max Voronoi Sites."),
			InContext);
		return false;
	}

	const int32 BonesBefore = InOutCollection.NumElements(FGeometryCollection::TransformGroup);

	FUniformFractureSettings Settings;
	// Identity: the collection already lives in the source DynMesh's local space, and the sites are generated
	// from the collection's own bounds, so there is no space to reconcile.
	Settings.Transform = FTransform::Identity;
	Settings.MinVoronoiSites = MinSites;
	Settings.MaxVoronoiSites = MaxSites;
	// Left at the engine default; Fracture GC owns the internal-material override so that one control applies
	// to every fracture operation rather than each type exposing its own.
	Settings.InternalMaterialID = 0;
	Settings.RandomSeed = RandomSeed;
	Settings.ChanceToFracture = ChanceToFracture;
	Settings.GroupFracture = bGroupFracture;
	const FIslandSplitSettings AuthoredIslands(
		bSplitIslands, static_cast<double>(CloseVertexDistance), static_cast<double>(VertexToSurfaceBridgeDistance));
	Settings.SplitIslands = PCGUtilsFractureGrout::GetCutIslandSettings(AuthoredIslands, Grout).bSplitIslands;
	Settings.CloseVertexDistance = static_cast<double>(CloseVertexDistance);
	Settings.VertexToSurfaceBridgeDistance = static_cast<double>(VertexToSurfaceBridgeDistance);
	Settings.Grout = Grout;
	Noise.ApplyTo(Settings.NoiseSettings, bAddSurfaceNoise);
	// Collision sampling seeds Chaos simulation, which a transient modelling intermediate never reaches.
	Settings.AddSamplesForCollision = false;
	Settings.CollisionSampleSpacing = 0.0f;

	const int32 ResultGeometryIndex =
		FFractureEngineFracturing::UniformFracture(InOutCollection, InTargetBones, Settings);

	// With Group Fracture off the result is only that of the last bone cut, so an uncut last bone does not mean that
	// nothing was cut.
	if (ResultGeometryIndex == INDEX_NONE && InOutCollection.NumElements(FGeometryCollection::TransformGroup) == BonesBefore)
	{
		const FBox CollectionBounds = PCGUtilsGeometryCollectionHelpers::ComputeCollectionBounds(InOutCollection);
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("CutProducedNothing",
				"Uniform Voronoi Fracture cut nothing across {0} target bone(s) occupying {1} to {2}. A Grout "
				"of {3} large enough to consume every piece, or a Chance To Fracture of {4} filtering every "
				"target, will both do this."),
			FText::AsNumber(InTargetBones.NumSelected()),
			FText::FromString(CollectionBounds.Min.ToCompactString()),
			FText::FromString(CollectionBounds.Max.ToCompactString()),
			FText::AsNumber(Grout), FText::AsNumber(ChanceToFracture)), InContext);
		return false;
	}

	if (LabelsGrout())
	{
		PCGUtilsFractureGrout::LabelAndSplit(InOutCollection, BonesBefore, PCGUtilsFractureGrout::EGroutChild::Last, AuthoredIslands);
	}

	const int32 BonesAfter = InOutCollection.NumElements(FGeometryCollection::TransformGroup);

	// Same shape as the points-driven path: the cutter appends, so every bone below BonesBefore keeps its
	// meaning and only the bones that were cut changed.
	OutMutation = FPCGUtilsGeometryCollectionMutationResult::Fracture(
		BonesAfter > BonesBefore ? BonesBefore : INDEX_NONE);

	UE_LOG(LogPCGUtilsFracture, Verbose,
		TEXT("Uniform Voronoi Fracture: %d-%d sites, group=%d, bones %d -> %d"),
		MinSites, MaxSites, bGroupFracture ? 1 : 0, BonesBefore, BonesAfter);
	return true;
}

FString UPCGUniformVoronoiFractureFactoryData::GetOperationDescription() const
{
	return MinVoronoiSites == MaxVoronoiSites
		? FString::Printf(TEXT("Uniform Voronoi (%d sites)"), MinVoronoiSites)
		: FString::Printf(TEXT("Uniform Voronoi (%d-%d sites)"), MinVoronoiSites, MaxVoronoiSites);
}

void UPCGUniformVoronoiFractureFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (!bFullDataCrc)
	{
		return;
	}

	int32 LocalMin = MinVoronoiSites;
	int32 LocalMax = MaxVoronoiSites;
	int32 LocalSeed = RandomSeed;
	float LocalChance = ChanceToFracture;
	float LocalGrout = Grout;
	bool bLocalGroup = bGroupFracture;
	bool bLocalSplit = bSplitIslands;
	float LocalCloseVertex = CloseVertexDistance;
	float LocalBridge = VertexToSurfaceBridgeDistance;
	Ar << LocalMin;
	Ar << LocalMax;
	Ar << LocalSeed;
	Ar << LocalChance;
	Ar << LocalGrout;
	Ar << bLocalGroup;
	Ar << bLocalSplit;
	Ar << LocalCloseVertex;
	Ar << LocalBridge;

	Noise.AddToCrc(Ar, bAddSurfaceNoise);
}

#if WITH_EDITOR
FText UPCGUniformVoronoiFractureSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Fracture | Uniform Voronoi");
}

FText UPCGUniformVoronoiFractureSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Breaks a Geometry Collection into roughly evenly-sized pieces, scattering its own Voronoi sites "
		"through the bounds of whatever it is fracturing. This is the equivalent of Fracture Mode's Uniform "
		"button and needs no point input. Emits a Fracture operation - connect it to Fracture GC, which "
		"decides which bones it applies to. Use Voronoi Fracture From Points instead when you want to place "
		"the cells yourself from a PCG or PCGEx scatter.");
}

FString UPCGUniformVoronoiFractureSettings::GetAdditionalTitleInformation() const
{
	return MinVoronoiSites == MaxVoronoiSites
		? FString::Printf(TEXT("%d sites"), MinVoronoiSites)
		: FString::Printf(TEXT("%d-%d sites"), MinVoronoiSites, MaxVoronoiSites);
}
#endif

UPCGUtilsFractureFactoryData* UPCGUniformVoronoiFractureSettings::CreateFractureFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	if (MaxVoronoiSites < MinVoronoiSites)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("SwappedSiteRange",
				"Uniform Voronoi Fracture has Max Voronoi Sites ({0}) below Min ({1}); using {1} for both."),
			FText::AsNumber(MaxVoronoiSites), FText::AsNumber(MinVoronoiSites)), InContext);
	}

	UPCGUniformVoronoiFractureFactoryData* Factory = InFactory
		? Cast<UPCGUniformVoronoiFractureFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGUniformVoronoiFractureFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->MinVoronoiSites = FMath::Max(1, MinVoronoiSites);
	Factory->MaxVoronoiSites = FMath::Max(Factory->MinVoronoiSites, MaxVoronoiSites);
	Factory->RandomSeed = RandomSeed;
	Factory->ChanceToFracture = ChanceToFracture;
	Factory->Grout = Grout;
	Factory->bGroupFracture = bGroupFracture;
	Factory->bSplitIslands = bSplitIslands;
	Factory->CloseVertexDistance = CloseVertexDistance;
	Factory->VertexToSurfaceBridgeDistance = VertexToSurfaceBridgeDistance;
	Factory->bAddSurfaceNoise = bAddSurfaceNoise;
	Factory->Noise = Noise;
	return Factory;
}

#undef LOCTEXT_NAMESPACE
