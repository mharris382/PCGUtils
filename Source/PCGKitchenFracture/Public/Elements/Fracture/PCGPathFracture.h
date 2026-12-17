// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/Fracture/PCGMeshFracture.h"
#include "Factories/PCGUtilsFractureProvider.h"

#include "PCGPathFracture.generated.h"

namespace PCGPathFractureConstants
{
	/** The paths to cut along: point data in path order, or splines. */
	inline const FName PathsInputPin = TEXT("Paths");
	/** The cutter that was built, as DynMesh data in the collection's space. */
	inline const FName CutterOutputPin = TEXT("Cutter");
}

/** What a closed path cuts. Open paths always cut a channel along the path. */
UENUM(BlueprintType)
enum class EPCGPathFractureClosedPathMode : uint8
{
	/** Cut a channel along the loop, like an open path that meets itself. The material inside the loop stays one piece. */
	Boundary UMETA(DisplayName = "Boundary"),
	/** Cut out everything the loop encloses, down to Depth: a pothole. Width and Cross Section are not used. */
	Filled UMETA(DisplayName = "Filled")
};

/** The shape of the channel, seen along the path. */
UENUM(BlueprintType)
enum class EPCGPathFractureCrossSection : uint8
{
	/** Flat bottom, straight sides: Width across all the way down. */
	Rectangle UMETA(DisplayName = "Rectangle"),
	/** A V: Width across at the path, a point at Depth. */
	Wedge UMETA(DisplayName = "V"),
	/** A half ellipse: Width across at the path, rounded down to Depth. */
	Round UMETA(DisplayName = "Round")
};

/** Which way the cut goes into the material. */
UENUM(BlueprintType)
enum class EPCGPathFractureCutDirection : uint8
{
	/** Opposite each path point's up axis (its rotation's Z), so a path laid on a surface cuts into that surface. */
	PathDown UMETA(DisplayName = "Path Down"),
	/** One direction for every path: Fixed Direction. */
	Fixed UMETA(DisplayName = "Fixed")
};

/** A path fracture is a mesh fracture whose cutter was built from paths. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture")
class PCGKITCHENFRACTURE_API UPCGPathFractureFactoryData : public UPCGMeshFractureFactoryData
{
	GENERATED_BODY()

public:
	/** Paths that went into the cutter. */
	UPROPERTY()
	int32 NumPaths = 0;

	/** Each path's own cutter before they were joined into CuttingMesh, in the order of the Paths pin. */
	TArray<TSharedPtr<const UE::Geometry::FDynamicMesh3>> PathCutters;

	virtual FString GetOperationDescription() const override;
	virtual void ComputeBoneAttributes(const FGeometryCollection& InCollection, int32 InFirstNewBone,
		const FPCGUtilsFractureCutRecord& InCut, FPCGUtilsFractureBoneValues& InOutValues) const override;
};

/**
 * Authoring node for path fracture: builds a closed cutter along each path and cuts with it, as Fracture | Mesh does.
 * Emits a Fracture operation for GC | Fracture to run.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Path Spline Crack Fissure Channel Groove Trench Pothole Cut Cutter Sweep Fracture Shatter Break GC Geometry Collection"))
class PCGKITCHENFRACTURE_API UPCGPathFractureSettings : public UPCGUtilsFractureProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("PathFracture"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** Paths are world space; the collection is in its source mesh's actor space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** What a closed path cuts: a channel along the loop, or everything the loop encloses. Open paths always cut a channel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable))
	EPCGPathFractureClosedPathMode ClosedPathMode = EPCGPathFractureClosedPathMode::Boundary;

	/** The channel's shape seen along the path. Not used by a closed path in Filled mode. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable))
	EPCGPathFractureCrossSection CrossSection = EPCGPathFractureCrossSection::Rectangle;

	/**
	 * The channel's full width at the path (not the half width), in cm. A constant, or in Attribute mode a number read
	 * from each path point and blended between points; an @Data attribute gives one width per path. Optional attribute;
	 * every value must be more than 0. Spline paths have no points, so they need the constant.
	 * Not used by a closed path in Filled mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDoubleAbs Width = FPCGUtilsPointShorthandDoubleAbs(10.0, TEXT("CutWidth"));

	/**
	 * How far the cut goes below the path along the cut direction, in cm. A constant, or in Attribute mode a number
	 * read from each path point and blended between points; an @Data attribute gives one depth per path. Optional
	 * attribute; every value must be more than 0. To cut right through, give a depth larger than the material.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDoubleAbs Depth = FPCGUtilsPointShorthandDoubleAbs(20.0, TEXT("CutDepth"));

	/**
	 * How far the cutter rises above the path, in cm, with straight sides. A path lying exactly on a surface needs
	 * some, so the cutter's top is clear of the surface instead of coincident with it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	double SurfaceOffset = 5.0;

	/** Which way the cut goes into the material. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", meta=(PCG_Overridable))
	EPCGPathFractureCutDirection CutDirection = EPCGPathFractureCutDirection::PathDown;

	/** The cut direction for every path, in the same space as the paths. Its length does not matter, but it must not be zero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter",
		meta=(PCG_Overridable, EditCondition="CutDirection == EPCGPathFractureCutDirection::Fixed", EditConditionHides))
	FVector FixedDirection = FVector(0.0, 0.0, -1.0);

	/**
	 * Point-data paths: off, the path runs straight from point to point and corners are mitred. On, it curves through
	 * the points like a spline. Spline paths always follow their curve.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Path", meta=(PCG_Overridable))
	bool bSmoothPointPaths = false;

	/** Extra cross-sections inside each curved segment (splines, and smoothed point paths). More follows the curve closer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Path", meta=(PCG_Overridable, ClampMin="0", UIMax="16"))
	int32 CurveSubdivisions = 4;

	/**
	 * Optional @Data Boolean on a point-data path that marks it closed ("IsClosed" or "@Data.IsClosed"). A path without
	 * it is open. Splines say for themselves whether they are closed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Path", meta=(PCG_Overridable))
	FName PathClosedAttributeName = TEXT("IsClosed");

	/**
	 * Self-union the combined cutter before cutting. Leave this on: where paths cross, or one path overlaps itself
	 * on a tight bend, the cutter has surfaces inside its own volume and the cut would leave slivers along them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Cutter", AdvancedDisplay, meta=(PCG_Overridable))
	bool bSelfUnionInput = true;

	/** Split a fractured piece into separate bones when the cut leaves it in disconnected parts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Split Islands", meta=(PCG_Overridable))
	bool bSplitIslands = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Split Islands",
		meta=(PCG_Overridable, EditCondition="bSplitIslands", Units="cm", ClampMin="0.0"))
	float CloseVertexDistance = 0.001f;

	/** If > 0, bridge separate islands whose surfaces are within this vertex-to-triangle distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Split Islands",
		meta=(PCG_Overridable, EditCondition="bSplitIslands", Units="cm", ClampMin="0.0"))
	float VertexToSurfaceBridgeDistance = 0.0f;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertPathsToLocalSpace = true;

	/** Which path cut each piece, as Bones attributes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsFracturePathBoneAttributes PathBoneAttributes;

	/** Whether each piece was inside the cutter, as a Bones attribute. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsFractureCutterBoneAttributes CutterBoneAttributes;

	/** Whether each piece is the channel a path cut (its grout), as a Bones attribute. A Filled loop is not grout. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsFractureGroutBoneAttributes GroutBoneAttributes;

protected:
	virtual void GatherBoneAttributes(TArray<FPCGUtilsFractureBoneAttributeRequest>& Out) const override
	{
		Super::GatherBoneAttributes(Out);
		PathBoneAttributes.Gather(Out);
		CutterBoneAttributes.Gather(Out);
		GroutBoneAttributes.Gather(Out);
	}

	virtual UPCGUtilsFractureFactoryData* CreateFractureFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
};
