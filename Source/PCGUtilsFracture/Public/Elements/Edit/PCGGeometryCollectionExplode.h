// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionExplode.generated.h"

namespace PCGGeometryCollectionExplodeConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/** Which bones are pushed outward by their own offset. */
UENUM(BlueprintType)
enum class EPCGGeometryCollectionExplodeLevel : uint8
{
	/** Every piece (leaf geometry) moves by its own offset; clusters stay where they are. */
	Pieces,

	/**
	 * Every bone moves by its own offset, each independently of its parent: Fracture Mode's "All Levels" view.
	 * Pieces land where Pieces puts them; clusters move too.
	 */
	AllLevels,

	/**
	 * Bones at Level move by their own offset and carry everything beneath them rigidly; shallower bones stay.
	 * Fracture Mode's explode with a fracture level chosen.
	 */
	Level
};

/** The point the pieces are pushed away from. */
UENUM(BlueprintType)
enum class EPCGGeometryCollectionExplodeCenter : uint8
{
	/** The centre of the collection's bounds (all pieces, as currently placed). */
	BoundsCenter,

	/** The mean of the moving bones' centres: what Fracture Mode's explode slider uses. */
	MovingBonesAverage,

	/** Custom Center, in the collection's local space. */
	Custom
};

/**
 * Pushes Geometry Collection bones away from a centre, like the Explode slider in Fracture Mode, but by changing
 * the bones' real rest transforms rather than a preview offset.
 *
 * Each moving bone i is offset by (Center_i - Center) * Amount_i * Axis Scale, added to its collection-space
 * translation; Center_i is the bone's own centre (the centre of a piece's bounds, or the mean of a cluster's
 * children's centres, as in Fracture Mode). Everything about the input except those transforms is kept,
 * including its Bones and @Data attributes and its tags. Amount 0 everywhere passes the input through unchanged.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection GC Explode Exploded View Spread Separate Pieces Offset GeometryCollection"))
class PCGUTILSFRACTURE_API UPCGGeometryCollectionExplodeSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCExplode"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/**
	 * How far to push each bone, as a fraction of its distance from the centre: 0 leaves it, 1 doubles its
	 * distance (Fracture Mode's slider runs 0 to 1; any value is accepted, and a negative one pulls bones in).
	 * Attribute (a number, required in that mode; default 'ExplodeAmount'): a Bones attribute ('ExplodeAmount' or
	 * '@Bones.ExplodeAmount') gives each bone its own amount, read from the moving bone; '@Data.ExplodeAmount'
	 * gives one amount for the whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDouble Amount = FPCGUtilsPointShorthandDouble(0.5, TEXT("ExplodeAmount"));

	/** Multiplies the offset per axis: (1, 1, 1) explodes evenly, (1, 1, 0) only spreads pieces sideways. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FVector AxisScale = FVector::OneVector;

	/** Which bones move by their own offset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionExplodeLevel ExplodeLevel = EPCGGeometryCollectionExplodeLevel::Pieces;

	/** The hierarchy level whose bones move (root is 0), when Explode Level is Level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditCondition="ExplodeLevel == EPCGGeometryCollectionExplodeLevel::Level", EditConditionHides))
	int32 Level = 1;

	/** The point the bones are pushed away from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionExplodeCenter Center = EPCGGeometryCollectionExplodeCenter::BoundsCenter;

	/** The centre, in the collection's local space, when Center is Custom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Center == EPCGGeometryCollectionExplodeCenter::Custom", EditConditionHides))
	FVector CustomCenter = FVector::ZeroVector;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSFRACTURE_API FPCGGeometryCollectionExplodeElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
