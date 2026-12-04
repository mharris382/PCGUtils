// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGPathNeighborAttributes.h"
#include "PCGElement.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGPathOffset.generated.h"

/** How the offset outline turns a convex corner. Concave corners always meet where the two offset edges cross. */
UENUM(BlueprintType)
enum class EPCGUtilsPathOffsetJoin : uint8
{
	/** Extend both edges until they meet, up to Mitre Limit; a sharper corner is squared off. */
	Mitre,
	/** An arc of radius |Distance| round the corner, with Round Segments Per Quarter segments per 90 degrees. */
	Round,
	/**
	 * Squared off: corners turning more than 90 degrees are cut flat at |Distance| beyond the corner, square to its
	 * bisector; gentler corners are mitred. (The engine's Clipper2 Square join.)
	 */
	Square
};

/** Which plane each path is offset in. */
UENUM(BlueprintType)
enum class EPCGUtilsPathOffsetPlane : uint8
{
	/** The plane square to Plane Normal. Points keep their height along it, so a path on a hill is offset in plan. */
	Normal,
	/** A plane fitted to each path's points (Newell's method), turned to face the same side as Plane Normal. */
	FitToPoints UMETA(DisplayName = "Fit To Points")
};

/** What an open path becomes. Closed paths are always offset as one-sided outlines (inset or outset). */
UENUM(BlueprintType)
enum class EPCGUtilsPathOffsetOpenMode : uint8
{
	/** A parallel open path at Distance to the side of travel (positive right, negative left). */
	Parallel,
	/** A closed outline round the path, |Distance| on both sides, with ends shaped by Outline Ends. */
	Outline
};

/** The ends of an open path's outline. */
UENUM(BlueprintType)
enum class EPCGUtilsPathOffsetOutlineEnds : uint8
{
	/** Cut square at the end points. */
	Butt,
	/** Squared off |Distance| beyond the end points. */
	Square,
	/** Half circles round the end points. */
	Round
};

/** How output points get attributes and point properties from the source path. */
UENUM(BlueprintType)
enum class EPCGUtilsPathOffsetInheritance : uint8
{
	/**
	 * Each output point maps to the nearest place on the source path: attributes that allow interpolation and the
	 * density, colour, bounds, steepness, scale and rotation are blended between the two source points either side,
	 * everything else comes from the nearer of them.
	 */
	Interpolate,
	/** Everything comes from the nearest source point. */
	Nearest,
	/** Points get default attribute values and default point properties. @Data and tags are still kept. */
	None
};

/**
 * Offsets each path in its plane by a distance: closed paths grow (positive) or shrink (negative), open paths get a
 * parallel path to one side or a closed outline. Closed paths use the engine's polygon offset
 * (UE::Geometry::PolygonsOffset, Clipper2 in GeometryAlgorithms), which removes the loops a large offset makes, so a
 * path can split into several (a neck pinched off) or vanish, and outward lobes merge.
 *
 * Each output path is the input data initialised from the input: @Data, tags and the target actor are kept, and every
 * output point takes its attributes from the nearest place on the source path (see Inheritance).
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), Category = "PCGUtils",
	meta = (Keywords = "path offset inset outset grow shrink expand contract buffer parallel outline stroke polygon clipper mitre miter round square",
		PCGUtilsDoc = "PCGUtils/PathOffset.md"))
class PCGUTILS_API UPCGPathOffsetSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	UPCGPathOffsetSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("PathOffset"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Paths); }
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * Offset distance in world units. Closed path: positive grows it, negative shrinks it, whatever its winding. Open
	 * path: positive is to the right of travel (Plane Normal up: for a path along +X with Z up, right is +Y), negative
	 * to the left; in Outline mode the size is used on both sides. In @Data mode a required numeric @Data attribute on
	 * each path (default @Data.OffsetDistance); a missing attribute fails that path, the constant is not a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FPCGUtilsInputShorthandDouble Distance;

	/** How convex corners are joined. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	EPCGUtilsPathOffsetJoin Join = EPCGUtilsPathOffsetJoin::Mitre;

	/**
	 * Mitre join: the largest distance a mitred corner may move, as a multiple of |Distance| (1 / cos(turn / 2): 1.414 at
	 * 90 degrees, 2 at 120, 4 at about 151, the same measure as an SVG miter limit). Sharper corners are squared off.
	 * Must be 1 or more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, ClampMin = "1.0", EditCondition = "Join == EPCGUtilsPathOffsetJoin::Mitre", EditConditionHides))
	double MitreLimit = 4.0;

	/** Round join and round outline ends: segments per 90 degrees of arc. At least 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1"))
	int32 RoundSegmentsPerQuarter = 8;

	// ── Plane ─────────────────────────────────────────────────────────────────

	/** Normal: offset square to Plane Normal. Fit To Points: offset in a plane fitted to each path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Plane", meta = (PCG_Overridable))
	EPCGUtilsPathOffsetPlane Plane = EPCGUtilsPathOffsetPlane::Normal;

	/**
	 * World-space direction (need not be unit length; must not be zero). Normal: the offset plane's normal. Fit To
	 * Points: the side the fitted normal is turned to. Also decides an open path's right: right = Plane Normal x direction.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Plane", meta = (PCG_Overridable))
	FVector PlaneNormal = FVector::UpVector;

	// ── Path ──────────────────────────────────────────────────────────────────

	/** How to tell whether a path is closed, as Path | Neighbor Attributes does. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path", meta = (PCG_Overridable))
	EPCGUtilsPathClosedMode ClosedMode = EPCGUtilsPathClosedMode::FromAttribute;

	/**
	 * @Data Boolean marking a closed path (the IsClosed convention of the plugin's path nodes and PCGEx). Read (optional:
	 * missing means open) when Closed Mode is From Attribute. Written as true on every closed output (an outline, or a
	 * closed input), so path nodes downstream read it as closed. Must not be None when Closed Mode is From Attribute.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path", meta = (PCG_Overridable))
	FName ClosedAttributeName = TEXT("IsClosed");

	/** What an open path becomes: a parallel path to one side, or a closed outline round it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path", meta = (PCG_Overridable))
	EPCGUtilsPathOffsetOpenMode OpenPathMode = EPCGUtilsPathOffsetOpenMode::Parallel;

	/** Outline mode: the shape of the two ends. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Path",
		meta = (PCG_Overridable, EditCondition = "OpenPathMode == EPCGUtilsPathOffsetOpenMode::Outline", EditConditionHides))
	EPCGUtilsPathOffsetOutlineEnds OutlineEnds = EPCGUtilsPathOffsetOutlineEnds::Butt;

	// ── Output ────────────────────────────────────────────────────────────────

	/** How output points take attributes and point properties from the source path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	EPCGUtilsPathOffsetInheritance Inheritance = EPCGUtilsPathOffsetInheritance::Interpolate;

	/** Write which piece of its input each output path is (an input can split into several). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bOutputPieceIndex = false;

	/**
	 * Optional output @Data Integer32, written when Output Piece Index is on: 0, 1, 2 ... over the outputs made from one
	 * input, in the order they are emitted. Overwrites an attribute of the same name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output",
		meta = (PCG_Overridable, EditCondition = "bOutputPieceIndex", EditConditionHides))
	FName PieceIndexAttributeName = TEXT("PieceIndex");

	/** Write whether each output closed path is a hole (an outward offset can enclose one). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bOutputIsHole = false;

	/**
	 * Optional output @Data Boolean, written when Output Is Hole is on: true for a closed output that bounds a hole inside
	 * another output (wound opposite to it), false otherwise. Overwrites an attribute of the same name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output",
		meta = (PCG_Overridable, EditCondition = "bOutputIsHole", EditConditionHides))
	FName IsHoleAttributeName = TEXT("IsHole");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILS_API FPCGPathOffsetElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
