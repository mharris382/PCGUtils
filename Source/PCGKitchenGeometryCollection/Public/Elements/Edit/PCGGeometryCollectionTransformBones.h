// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/PCGUtilsFractureElementBase.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionTransforms.h"

#include "PCGGeometryCollectionTransformBones.generated.h"

namespace PCGGeometryCollectionTransformBonesConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName PointsInputPin = TEXT("Points");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/**
 * Where a point sits relative to the bone it represents.
 *
 * This is not cosmetic: it is how the node recovers what the user changed. The incoming transform is compared
 * against the transform the same bone *would* produce under this convention, and only the difference is
 * applied - so picking the wrong one offsets every piece by its own pivot.
 */
UENUM()
enum class EPCGGeometryCollectionBonePointPivot : uint8
{
	/** What GC | Bones To Points emits: the centre of the piece's bounds, with the bone's rotation and scale. */
	PieceCentre,

	/** The bone's own origin, for points authored by hand rather than by GC | Bones To Points. */
	BoneOrigin
};

/** What it means for two points to name the same bone. */
UENUM()
enum class EPCGGeometryCollectionDuplicateBoneHandling : uint8
{
	/**
	 * Refuse the operation and name the bone.
	 *
	 * The default because the alternatives all silently discard one of the two transforms, and a duplicate is
	 * far more often an accidental merge upstream than a deliberate choice.
	 */
	Error,

	/** Keep the first point that names the bone, in input order. */
	First,

	/** Keep the last point that names the bone, in input order. */
	Last,

	/** Blend every point naming the bone: mean translation and scale, normalised-linear mean rotation. */
	Average
};

/** Where GC | Transform Bones takes each bone's new transform from. */
UENUM()
enum class EPCGGeometryCollectionTransformBonesMode : uint8
{
	/**
	 * Each bone gets a random transform from the Offset, Rotation and Scale ranges on the node, repeatable for
	 * the same collection and Seed. The default for new nodes.
	 */
	Random UMETA(DisplayName="Random Ranges"),

	/**
	 * Each bone takes the transform of the point that names it (GC | Bones To Points, then any point processing).
	 * Nodes saved before Random Ranges existed load in this mode.
	 */
	FromPoints UMETA(DisplayName="From Points")
};

/** The point a random rotation and scale turn about. */
UENUM()
enum class EPCGGeometryCollectionRandomTransformPivot : uint8
{
	/**
	 * The bone's centre: a piece's bounds centre, a cluster's mean of its children's centres. The same centre
	 * GC | Explode and Fracture Mode's explode view use, so a piece turns in place.
	 */
	BoneCenter,

	/** The bone's own origin. For a freshly fractured collection that is usually the collection origin. */
	BoneOrigin
};

/** How a random variation is rounded to a step. */
UENUM()
enum class EPCGGeometryCollectionVariationSnapping : uint8
{
	/** No rounding. */
	None,

	/** Round the random amount itself to the step (the result is the start plus a whole number of steps). */
	SnapVariation UMETA(DisplayName="Snap Variation"),

	/** Round the final value to the step (a position, rotation or scale on the step grid). */
	SnapResult UMETA(DisplayName="Snap Result")
};

/** Rotation axes that are replaced rather than added to. */
UENUM(meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EPCGGeometryCollectionRotationAxes : uint8
{
	None = 0 UMETA(Hidden),
	Pitch = 1 << 0,
	Yaw = 1 << 1,
	Roll = 1 << 2
};
ENUM_CLASS_FLAGS(EPCGGeometryCollectionRotationAxes);

/**
 * Moves, rotates and scales Geometry Collection bones, either randomly from ranges on the node (Random Ranges,
 * the default) or from point transforms (From Points, completing the round trip GC | Bones To Points starts).
 *
 * Random Ranges is PCGEx Transform Points for bones: each bone draws an offset, a rotation and a scale from the
 * Min/Max ranges, from a random stream seeded by the node Seed and the bone's rest centre, so the same
 * collection gives the same result and adding or removing other bones does not reshuffle it.
 *
 * In From Points mode everything in between is ordinary PCG: move, rotate, randomise, filter, project or
 * otherwise process the bone points with any node in the library, then apply the result. This element
 * contributes only the bookkeeping that ordinary point nodes cannot do - proving the indices still address the
 * collection they were read from, and writing a collection-space transform correctly through a parent-relative
 * hierarchy.
 *
 * Moving a cluster moves everything beneath it, with every internal relationship preserved exactly, because
 * child transforms are stored relative to their parent and are simply not touched.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection GC Transform Bones Move Rotate Scale Random Jitter Offset Apply From Points GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionTransformBonesSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCTransformBones"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual bool UseSeed() const override { return Mode == EPCGGeometryCollectionTransformBonesMode::Random; }
	virtual void Serialize(FArchive& Ar) override;

	/**
	 * Random Ranges: each bone gets a random transform from the ranges below (no Points pin). Without a
	 * Selection every piece moves; with one, exactly the selected bones (clusters included) move.
	 * From Points: each bone takes the transform of the point naming it, on the Points pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionTransformBonesMode Mode = EPCGGeometryCollectionTransformBonesMode::Random;

	// --- Random Ranges: position ----------------------------------------------------------------------

	/**
	 * Smallest random offset per axis, in cm. Attribute (a Vector, required in that mode; default 'OffsetMin'):
	 * a Bones attribute gives each bone its own minimum, '@Data.OffsetMin' one for the whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Position",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandVector OffsetMin = FPCGUtilsPointShorthandVector(FVector::ZeroVector, TEXT("OffsetMin"));

	/**
	 * Largest random offset per axis, in cm. Attribute (a Vector, required in that mode; default 'OffsetMax'):
	 * a Bones attribute gives each bone its own maximum, '@Data.OffsetMax' one for the whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Position",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandVector OffsetMax = FPCGUtilsPointShorthandVector(FVector::ZeroVector, TEXT("OffsetMax"));

	/**
	 * Offset along the collection's axes instead of the bone's own (rotated) axes. Off matches PCGEx Transform
	 * Points' default; for an unrotated fractured piece the two are the same.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Position",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	bool bAbsoluteOffset = false;

	/** Round the random offset, or the resulting pivot position (collection space), to Offset Snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Position",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	EPCGGeometryCollectionVariationSnapping SnapPosition = EPCGGeometryCollectionVariationSnapping::None;

	/** Step per axis for position snapping, in cm. An axis with a step of 0 or less is not snapped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Position",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random && SnapPosition != EPCGGeometryCollectionVariationSnapping::None", EditConditionHides))
	FVector OffsetSnap = FVector(100.0);

	// --- Random Ranges: rotation ----------------------------------------------------------------------

	/** Start every bone from no rotation (in collection space) before the random rotation is applied. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	bool bResetRotation = false;

	/**
	 * Smallest random rotation (Pitch, Yaw, Roll in degrees). Attribute (a Rotator, required in that mode;
	 * default 'RotationMin'): a Bones attribute gives each bone its own minimum, '@Data.RotationMin' one for the
	 * whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandRotator RotationMin = FPCGUtilsPointShorthandRotator(FRotator::ZeroRotator, TEXT("RotationMin"));

	/**
	 * Largest random rotation (Pitch, Yaw, Roll in degrees). Attribute (a Rotator, required in that mode;
	 * default 'RotationMax'): a Bones attribute gives each bone its own maximum, '@Data.RotationMax' one for the
	 * whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandRotator RotationMax = FPCGUtilsPointShorthandRotator(FRotator::ZeroRotator, TEXT("RotationMax"));

	/**
	 * Axes whose random angle replaces the bone's angle instead of adding to it, as in PCGEx Transform Points.
	 * Angles combine as Pitch/Yaw/Roll components, which for a bone that already has a large rotation is not the
	 * same as turning it about its own axes.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, Bitmask, BitmaskEnum="/Script/PCGKitchenGeometryCollection.EPCGGeometryCollectionRotationAxes",
			EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	uint8 AbsoluteRotation = 0;

	/** Round the random rotation, or the resulting rotation, to Rotation Snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	EPCGGeometryCollectionVariationSnapping SnapRotation = EPCGGeometryCollectionVariationSnapping::None;

	/** Step per axis for rotation snapping, in degrees. An axis with a step of 0 or less is not snapped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Rotation",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random && SnapRotation != EPCGGeometryCollectionVariationSnapping::None", EditConditionHides))
	FRotator RotationSnap = FRotator(90.0);

	// --- Random Ranges: scale -------------------------------------------------------------------------

	/** Start every bone from a scale of 1 before the random scale multiplies it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	bool bResetScale = false;

	/**
	 * Smallest random scale factor per axis (multiplies the bone's scale). Attribute (a Vector, required in that
	 * mode; default 'ScaleMin'): a Bones attribute gives each bone its own minimum, '@Data.ScaleMin' one for the
	 * whole collection. A factor of 0 cannot be stored; such a bone is left unchanged with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandVector ScaleMin = FPCGUtilsPointShorthandVector(FVector::OneVector, TEXT("ScaleMin"));

	/**
	 * Largest random scale factor per axis. Attribute (a Vector, required in that mode; default 'ScaleMax'): a
	 * Bones attribute gives each bone its own maximum, '@Data.ScaleMax' one for the whole collection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	FPCGUtilsPointShorthandVector ScaleMax = FPCGUtilsPointShorthandVector(FVector::OneVector, TEXT("ScaleMax"));

	/**
	 * One random factor for all three axes, drawn between the X components of Scale Min and Scale Max. Keeps
	 * clusters free of shear; non-uniform scale on a cluster whose children are rotated cannot be represented.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	bool bUniformScale = false;

	/** Round the random factor, or the resulting scale, to Scale Snap. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	EPCGGeometryCollectionVariationSnapping SnapScale = EPCGGeometryCollectionVariationSnapping::None;

	/** Step per axis for scale snapping. An axis with a step of 0 or less is not snapped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Scale",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random && SnapScale != EPCGGeometryCollectionVariationSnapping::None", EditConditionHides))
	FVector ScaleSnap = FVector(0.1);

	// --- Random Ranges: pivot -------------------------------------------------------------------------

	/** The point each bone rotates and scales about; the offset moves this point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::Random", EditConditionHides))
	EPCGGeometryCollectionRandomTransformPivot Pivot = EPCGGeometryCollectionRandomTransformPivot::BoneCenter;

	// --- From Points: transform -----------------------------------------------------------------------

	/** Apply the change in position. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	bool bApplyTranslation = true;

	/** Apply the change in orientation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	bool bApplyRotation = true;

	/**
	 * Apply the change in scale.
	 *
	 * Off by default. A non-uniform scale on a bone whose children are rotated relative to it produces shear,
	 * which a transform cannot represent - so the result would silently differ from what the points asked for.
	 * Safe on leaf pieces; think before enabling it on a cluster.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	bool bApplyScale = false;

	// --- Targets --------------------------------------------------------------------------------------

	/** What to do when a bone and one of its ancestors are both targeted (by points, or by the Selection). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionNestedBoneHandling NestedBoneHandling =
		EPCGGeometryCollectionNestedBoneHandling::Topmost;

	/** What to do when two points name the same bone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	EPCGGeometryCollectionDuplicateBoneHandling DuplicateBoneHandling =
		EPCGGeometryCollectionDuplicateBoneHandling::Error;

	// --- Points ---------------------------------------------------------------------------------------

	/**
	 * The incoming points are in the PCG target actor's world space rather than the collection's local space.
	 *
	 * Must match the setting GC | Bones To Points emitted them with, which also defaults to world space.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	bool bPointsAreWorldSpace = true;

	/** Which transform on the bone the incoming point is measured against. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	EPCGGeometryCollectionBonePointPivot PointPivot = EPCGGeometryCollectionBonePointPivot::PieceCentre;

	/**
	 * Required integer point attribute holding Geometry Collection bone indices, as written by GC Bones To Points.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	FName BoneIndexAttributeName = PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute;

	/**
	 * Require the points' recorded source collection state to match the collection being transformed.
	 *
	 * Leave this on. Bone indices are only meaningful against one exact collection state - fracture and prune
	 * both reindex them - so applying stale indices does not fail, it silently moves the wrong pieces.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	bool bValidateSourceIdentity = true;

	/**
	 * Optional Integer64 point attribute (or @Data attribute) naming the GC data each point was made from, as GC |
	 * Bones To Points writes it. When the points carry it, each GC input takes only its own points, whatever the input
	 * order and even after the points of several GCs were merged; points made from no GC on this node are ignored
	 * with one warning. When absent every point is offered to every GC as before (Validate Source Identity applies).
	 * None turns identity routing off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	FName DataIdAttributeName = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

	/** Integer64 point attribute with the source collection lineage id. Required by Validate Source Identity on points without a Data Id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	FName SourceIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	/** Integer64 point attribute with the exact source collection state. Required by Validate Source Identity on points without a Data Id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	FName SourceStateIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	/** Optional Integer32 point attribute with the source revision, used only to word the stale-points error. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Points", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints", EditConditionHides))
	FName SourceRevisionAttributeName = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	/** True when From Points would change nothing, so the whole input can be passed through untouched. */
	bool AppliesNothing() const { return !bApplyTranslation && !bApplyRotation && !bApplyScale; }

	bool IsFromPoints() const { return Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints; }

	/** What loading a node saved before Random Ranges existed does before its saved properties are read. */
	void ApplyLegacyLoadDefaults() { Mode = EPCGGeometryCollectionTransformBonesMode::FromPoints; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionTransformBonesElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

namespace PCGUtilsGeometryCollectionTransformBones
{
	/**
	 * The From Points step of GC | Transform Bones for one GC: reads the node's Points pin (and optional Selection pin)
	 * off Context, moves the bones the points name and adds the result to Context's output on OutputPin, with Input's
	 * tags. InputData is the collection to move (Input.Data, or a copy of it with other changes). When nothing can be
	 * applied it adds InputData unchanged or, after an error it logged, nothing. bQuietWhenUnmoved: points that ask for
	 * no move pass InputData through without a warning and without a new revision. Shared with GC | Apply Points By Bone.
	 */
	PCGKITCHENGEOMETRYCOLLECTION_API void ApplyFromPoints(
		FPCGContext* Context, const UPCGGeometryCollectionTransformBonesSettings* Settings, const FPCGTaggedData& Input,
		const UPCGGeometryCollectionData* InputData, const FTransform& LocalToWorld, FName OutputPin, bool bQuietWhenUnmoved);
}
