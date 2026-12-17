// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"

#include "PCGGeometryCollectionSelectBySize.generated.h"

class FGeometryCollection;

/** The one number a piece is measured by. */
UENUM()
enum class EPCGGeometryCollectionSizeMeasure : uint8
{
	/** Length of the bounding box diagonal, in cm. The box is the piece's own, so turning a piece changes nothing. */
	BoundsSize UMETA(DisplayName="Bounds Size"),

	/** Volume of the bounding box, in cm3. */
	BoundsVolume UMETA(DisplayName="Bounds Volume"),

	/** Surface area of the bounding box, in cm2. */
	BoundsArea UMETA(DisplayName="Bounds Area"),

	/** Volume enclosed by the piece's own faces, in cm3. Meaningful for a closed piece, which a fracture piece is. */
	Volume UMETA(DisplayName="Volume"),

	/** Area of the piece's own faces, in cm2. Surface Faces chooses which faces count. */
	SurfaceArea UMETA(DisplayName="Surface Area")
};

/** Which of a piece's faces Surface Area adds up. */
UENUM()
enum class EPCGGeometryCollectionSizeSurfaceFaces : uint8
{
	/** Every face of the piece. */
	All UMETA(DisplayName="Exterior And Interior"),

	/** Only faces that came from the source mesh. */
	Exterior UMETA(DisplayName="Exterior"),

	/** Only faces a fracture cut created. */
	Interior UMETA(DisplayName="Interior")
};

/** How the measure picks pieces. */
UENUM()
enum class EPCGGeometryCollectionSizeMode : uint8
{
	/** The Count pieces with the largest measure. */
	Largest UMETA(DisplayName="Largest"),

	/** The Count pieces with the smallest measure. */
	Smallest UMETA(DisplayName="Smallest"),

	/** Every piece whose measure is at least Threshold. */
	AtLeast UMETA(DisplayName="At Least"),

	/** Every piece whose measure is at most Threshold. */
	AtMost UMETA(DisplayName="At Most")
};

namespace PCGUtilsGeometryCollectionSize
{
	/**
	 * Measures one piece. Bounds measures use the piece's bone-local box scaled by the bone's global scale, so a
	 * turned piece measures the same as an unturned one; face measures are taken under the full global transform.
	 * A bone without geometry measures 0.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API double MeasureBone(
		const FGeometryCollection& InCollection,
		int32 InBoneIndex,
		const FTransform& InBoneToCollection,
		EPCGGeometryCollectionSizeMeasure InMeasure,
		EPCGGeometryCollectionSizeSurfaceFaces InSurfaceFaces);
}

/** Selects pieces by a measured size: the largest or smallest few, or everything past a threshold. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectBySizeFactoryData
	: public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGGeometryCollectionSizeMeasure Measure = EPCGGeometryCollectionSizeMeasure::BoundsSize;

	UPROPERTY()
	EPCGGeometryCollectionSizeSurfaceFaces SurfaceFaces = EPCGGeometryCollectionSizeSurfaceFaces::All;

	UPROPERTY()
	EPCGGeometryCollectionSizeMode Mode = EPCGGeometryCollectionSizeMode::Largest;

	UPROPERTY()
	int32 Count = 1;

	UPROPERTY()
	double Threshold = 100.0;

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;
	virtual void ApplyInversion(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FDataflowTransformSelection& InOutSelection) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * GC | Select | By Size: picks pieces by how big they are - bounding box size, volume or area, enclosed volume, or
 * surface area (exterior, interior or both).
 *
 * Largest and Smallest rank the pieces and keep a fixed number, so the same node works on any mesh without
 * retuning a threshold: "the one piece with the largest bounds" is the grout of a brick wall whatever the wall's
 * size. At Least and At Most compare against a constant instead. Only pieces are measured; lift the result to
 * clusters with the hierarchy selectors.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Size Physical Trait Bounds Bounding Box Volume Surface Area Largest Smallest Biggest Threshold Pieces Bones"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectBySizeSettings
	: public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectBySize"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** What each piece is measured by. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionSizeMeasure Measure = EPCGGeometryCollectionSizeMeasure::BoundsSize;

	/** Which faces Surface Area adds up: the original outside, the faces cuts created, or both. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable,
			EditCondition="Measure == EPCGGeometryCollectionSizeMeasure::SurfaceArea", EditConditionHides))
	EPCGGeometryCollectionSizeSurfaceFaces SurfaceFaces = EPCGGeometryCollectionSizeSurfaceFaces::All;

	/** Rank the pieces and keep a fixed number, or compare each one against a constant. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionSizeMode Mode = EPCGGeometryCollectionSizeMode::Largest;

	/** How many pieces to keep. Pieces with equal measures are kept in bone order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0",
			EditCondition="Mode == EPCGGeometryCollectionSizeMode::Largest || Mode == EPCGGeometryCollectionSizeMode::Smallest",
			EditConditionHides))
	int32 Count = 1;

	/** The value each piece's measure is compared against, in the measure's own unit (cm, cm2 or cm3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable,
			EditCondition="Mode == EPCGGeometryCollectionSizeMode::AtLeast || Mode == EPCGGeometryCollectionSizeMode::AtMost",
			EditConditionHides))
	double Threshold = 100.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
