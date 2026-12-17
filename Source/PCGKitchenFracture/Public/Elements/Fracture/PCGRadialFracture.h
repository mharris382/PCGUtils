// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Fracture/PCGVoronoiFracture.h"

#include "PCGRadialFracture.generated.h"

struct FRandomStream;

namespace PCGRadialFractureConstants
{
	/** Optional: one radial pattern per point, centred on the point and laid in the plane of its X and Y axes. */
	inline const FName CentersInputPin = TEXT("Centers");
}

/**
 * The radial site pattern, matching Fracture Mode's Radial tool (the engine's RadialScatterPoints v2): rings of
 * Voronoi sites round a centre, in the plane normal to an axis, which shatter into wedges like an impact.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENFRACTURE_API FPCGRadialFracturePattern
{
	GENERATED_BODY()

	/** Pattern radius: the outermost ring of sites sits here. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	float Radius = 50.0f;

	/** Sites per ring, so the number of wedges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1", UIMax="50"))
	int32 AngularSteps = 5;

	/** Rotates the whole pattern round the axis, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, Units="deg"))
	float AngleOffset = 0.0f;

	/** Random rotation of each wedge (the same for every ring), in degrees either way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", Units="deg"))
	float AngularNoise = 0.0f;

	/** Number of rings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1", UIMax="50"))
	int32 RadialSteps = 5;

	/** Ring spacing follows (ring + 1) ^ exponent: 1 spaces the rings evenly, above 1 the gaps widen outwards, below 1 they narrow. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.01", ClampMax="20", UIMax="10"))
	float RadialStepExponent = 1.0f;

	/** Rings are never closer together than this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.01", Units="cm"))
	float RadialMinStep = 1.0f;

	/** Random shift of each ring's radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	float RadialNoise = 0.0f;

	/** Random outward shift of each site. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Per Site Variability", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	float RadialVariability = 0.0f;

	/** Random turn of each site round the axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Per Site Variability", meta=(PCG_Overridable, ClampMin="0.0", Units="deg"))
	float AngularVariability = 0.0f;

	/** Random shift of each site along the axis, either way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Per Site Variability", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	float AxialVariability = 0.0f;

	void AddToCrc(FArchiveCrc32& Ar) const;
};

namespace PCGRadialFracture
{
	/**
	 * Appends one radial pattern's sites (RadialSteps x AngularSteps of them) round Center, in the plane normal to
	 * Axis, scaled by RadiusScale. Draws from Stream in the engine's order, so one pattern with the same seed
	 * matches Fracture Mode's Radial tool.
	 */
	PCGKITCHENFRACTURE_API void AppendSites(const FPCGRadialFracturePattern& Pattern, const FVector& Center, const FVector& Axis,
		double RadiusScale, FRandomStream& Stream, TArray<FVector>& OutSites);
}

/** One radial pattern's centre and axis, in the collection's space. */
USTRUCT()
struct FPCGRadialFractureCenter
{
	GENERATED_BODY()

	UPROPERTY()
	FVector Location = FVector::ZeroVector;

	UPROPERTY()
	FVector Axis = FVector::UpVector;

	UPROPERTY()
	double RadiusScale = 1.0;
};

/**
 * Radial fracture: a Voronoi fracture whose sites are laid out by FPCGRadialFracturePattern. With no Centers the
 * pattern is centred on the target's bounds (plus Center Offset); with Centers, every point adds a pattern and all
 * of them are cut as one Voronoi diagram.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture")
class PCGKITCHENFRACTURE_API UPCGRadialFractureFactoryData : public UPCGVoronoiFractureFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPCGRadialFracturePattern Pattern;

	/** From the Centers pin, already in the collection's space. Empty means one pattern on the bounds centre. */
	UPROPERTY()
	TArray<FPCGRadialFractureCenter> Centers;

	UPROPERTY()
	FVector CenterOffset = FVector::ZeroVector;

	UPROPERTY()
	FVector Axis = FVector::UpVector;

	virtual bool Fracture(
		FGeometryCollection& InOutCollection,
		const FDataflowTransformSelection& InTargetBones,
		FPCGContext* InContext,
		FPCGUtilsGeometryCollectionMutationResult& OutMutation) const override;

	virtual FString GetOperationDescription() const override;

	virtual void DescribeCut(const FGeometryCollection& InCollection, const FDataflowTransformSelection& InTargetBones,
		FPCGUtilsFractureCutRecord& OutCut) const override;
	virtual void ComputeBoneAttributes(const FGeometryCollection& InCollection, int32 InFirstNewBone,
		const FPCGUtilsFractureCutRecord& InCut, FPCGUtilsFractureBoneValues& InOutValues) const override;

protected:
	/** Centers, or the one pattern on the middle of InBounds when there are none. */
	TArray<FPCGRadialFractureCenter> ResolveCenters(const FBox& InBounds) const;

	/** Every pattern's sites, one centre after another, each ring by ring and wedge by wedge within a ring. */
	TArray<FVector> MakeSites(const FBox& InBounds) const;

	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	virtual FText GetWorldSpaceSettingName() const override;
};

/** Authoring node for radial fracture. Emits a Fracture operation for GC | Fracture to run. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Radial Impact Bullet Hole Shatter Ring Wedge Glass Fracture Break GC Geometry Collection Voronoi"))
class PCGKITCHENFRACTURE_API UPCGRadialFractureSettings : public UPCGUtilsFractureProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("RadialFracture"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** Center points are world space; the collection is in its source mesh's actor space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGRadialFracturePattern Pattern;

	/** No Centers connected: the pattern's centre, as an offset from the centre of the target's bounds, in the collection's space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Without Centers", meta=(PCG_Overridable))
	FVector CenterOffset = FVector::ZeroVector;

	/** No Centers connected: the axis the rings turn round, in the collection's space. The pattern lies in the plane normal to it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Without Centers", meta=(PCG_Overridable))
	FVector Axis = FVector::UpVector;

	/** Centers connected: multiply each pattern's Radius by its point's largest scale component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|With Centers", meta=(PCG_Overridable))
	bool bScaleRadiusByPointScale = false;

	/** Seeds the pattern noise and variability, Chance To Fracture and the cut. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	int32 RandomSeed = 0;

	/** Probability that each targeted bone is fractured. 1 fractures every target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", ClampMax="1.0"))
	float ChanceToFracture = 1.0f;

	/** Gap left between neighbouring pieces. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	float Grout = 0.0f;

	/** Split a fractured piece into separate bones when the cut leaves it in disconnected parts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bSplitIslands = true;

	/** Displace the fracture surfaces with noise. Expensive: it also subdivides every cut face (see Voronoi From Points). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Noise", meta=(PCG_Overridable))
	bool bAddSurfaceNoise = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Noise", meta=(EditCondition="bAddSurfaceNoise"))
	FPCGFractureNoiseSettings Noise;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bCentersAreWorldSpace = true;

	/** Where in the pattern each piece came from, as Bones attributes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsFractureRadialBoneAttributes RadialBoneAttributes;

	/** Whether each piece is grout, as a Bones attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsFractureGroutBoneAttributes GroutBoneAttributes;

protected:
	virtual void GatherBoneAttributes(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const override
	{
		Super::GatherBoneAttributes(Out);
		RadialBoneAttributes.Gather(Out);
		GroutBoneAttributes.Gather(Out);
	}

	virtual UPCGUtilsFractureFactoryData* CreateFractureFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
