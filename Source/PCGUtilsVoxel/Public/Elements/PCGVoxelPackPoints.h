// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGVoxelSettingsBase.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "PCGElement.h"

#include "PCGVoxelPackPoints.generated.h"

/** Where a point's settle amount (0 = stays where it was, 1 = fully in its cell) comes from. */
UENUM(BlueprintType)
enum class EPCGVoxelSettleSource : uint8
{
	/** The same amount for every point. */
	Constant,
	/** A random amount between Min and Max, from the point's seed and the node seed. */
	Random,
	/** A point attribute (0 to 1). */
	Attribute,
	/**
	 * From how far the point is from its packed position (its own position to the centre of the cell or box it took):
	 * 1 within Min Radius, falling in a straight line to 0 at Max Radius. Near points pack in, far points stay loose.
	 */
	Distance,
};

/** A settle amount: how far, from 0 to 1, a point moves (or turns) from its own pose to its packed pose. */
USTRUCT(BlueprintType)
struct PCGUTILSVOXEL_API FPCGVoxelSettleAmount
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settle", meta=(PCG_Overridable))
	EPCGVoxelSettleSource Source = EPCGVoxelSettleSource::Constant;

	/** Constant only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settle", meta=(PCG_Overridable, ClampMin="0", ClampMax="1",
		EditCondition="Source == EPCGVoxelSettleSource::Constant", EditConditionHides))
	double Value = 1.0;

	/** Random only. Must not be above Max. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settle", meta=(PCG_Overridable, ClampMin="0", ClampMax="1",
		EditCondition="Source == EPCGVoxelSettleSource::Random", EditConditionHides))
	double Min = 0.0;

	/** Random only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settle", meta=(PCG_Overridable, ClampMin="0", ClampMax="1",
		EditCondition="Source == EPCGVoxelSettleSource::Random", EditConditionHides))
	double Max = 1.0;

	/** Attribute only. A numeric point attribute; every value must be from 0 to 1 (it is not clamped). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settle", meta=(PCG_Overridable,
		EditCondition="Source == EPCGVoxelSettleSource::Attribute", EditConditionHides))
	FPCGAttributePropertyInputSelector Attribute;
};

/** What the Grid's cells are to the loose points. */
UENUM(BlueprintType)
enum class EPCGVoxelPackGridCells : uint8
{
	/**
	 * The Grid is a solid body. Points pack into the empty cells against it: a cell is free when no Grid cell and no
	 * arrived point fills it, and it shares a face with a Grid cell or a point that already arrived across an allowed axis.
	 */
	Solid,
	/** The Grid's cells are the slots to fill: each point takes one of them. How graphs saved before 2026-12-01 worked. */
	Targets,
};

/** What happens to a point that finds no free cell within Max Radius. */
UENUM(BlueprintType)
enum class EPCGVoxelUnpackedPoints : uint8
{
	/** It stays where it is, with Packed = false. */
	Keep,
	/** It is removed from the output. */
	Remove,
};

/** What happens to a point that collides with an earlier one everywhere along its path, from its start to its cell. */
UENUM(BlueprintType)
enum class EPCGVoxelUnresolvedOverlap : uint8
{
	/** It is removed from the output. */
	Remove,
	/** It stays where its settle amount put it, with Overlapping = true. */
	Keep,
	/** It is left exactly as it came in and counts as not packed; its cell is free for a later point. */
	Return,
};

/** Which loose points move first. An earlier point takes the nearer cell and can block the path of a later one. */
UENUM(BlueprintType)
enum class EPCGVoxelPackOrder : uint8
{
	/**
	 * The point with the highest position settle amount goes first, so fully settled points fill their cells before
	 * any part-way point moves. Equal amounts go nearest first, then in input order.
	 */
	MostSettledFirst UMETA(DisplayName="Most Settled First"),
	/** The point with the least distance to a free cell (measured before anything is packed) goes first; ties in input order. */
	NearestFirst UMETA(DisplayName="Nearest First"),
	/** Points go in input order, the first input first. Sort upstream to set the order yourself. */
	InputOrder UMETA(DisplayName="Input Order"),
};

/** How loose points that carry a span are packed. */
UENUM(BlueprintType)
enum class EPCGVoxelInChunks : uint8
{
	/** A point with a span claims a free box of that many cells, all at once. */
	WholePiece UMETA(DisplayName="Whole Piece"),
	/** Every point is one voxel; spans are ignored. */
	OneCell UMETA(DisplayName="One Cell"),
};

/** How the Unfilled Cells output writes grid chunks. */
UENUM(BlueprintType)
enum class EPCGVoxelChunkOutput : uint8
{
	/** One point per unfilled cell. */
	Expand,
	/** A chunk nothing claimed stays one point; a partly claimed chunk splits into its unfilled cells. */
	Keep,
};

/**
 * Packs loose points into the empty cells around a voxel grid, fully or part way: each point is a voxel that fell out
 * of the grid. Points move one after another (Order). Each finds a path, cell to cell through empty space and only
 * along the allowed Axes, to the nearest free cell within Max Radius that lies against the Grid body or a point that
 * already arrived, and reserves it. A settle amount below 1 stops a point part way along its path; with Prevent
 * Overlaps a point left part way blocks the cells it rests in, so later points path around it, pick another cell or
 * stop short of it. A point with no reachable cell is left exactly as it came in. Several voxel sets can be given on
 * Grid: each point goes to the set with the nearest free cell and the sets are solved side by side.
 * Out matches In point for point and keeps all metadata; Output Paths adds the route each packed point took.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="voxel voxels pack fill settle cubes fall snap grid place cells blocks"))
class PCGUTILSVOXEL_API UPCGVoxelPackPointsSettings : public UPCGVoxelSettingsBase
{
	GENERATED_BODY()

public:
	UPCGVoxelPackPointsSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelPackPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual bool UseSeed() const override { return true; }
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif

	/**
	 * What PostLoad does to a node saved before Grid Cells and Output Unfilled Cells existed, so it gives the same result:
	 * Grid Cells = Targets, and Output Unfilled Cells on until ApplyDeprecationBeforeUpdatePins finds out whether the
	 * old Unfilled Cells pin was connected (on if it was, off if not). Public for the migration test.
	 */
	void MigrateFromBeforeGridCells();

	/**
	 * Solid (default): the Grid is a body and points pack into the empty cells against it, never into its cells.
	 * Targets: the Grid's cells are the slots to fill (how older graphs worked; they load with Targets).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelPackGridCells GridCells = EPCGVoxelPackGridCells::Solid;

	/** Which points move first. Default Most Settled First. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelPackOrder Order = EPCGVoxelPackOrder::MostSettledFirst;

	/**
	 * How much a point prefers a snug cell over a near one (Grid Cells = Solid, single-cell points). A free cell scores
	 * 1 for each of its six faces that touches the body or an arrived point, and 0.8 for each of its twelve edges that
	 * does. Each score point is worth this many cells of distance: with 0.25, a notch scoring 3 is chosen over a flat
	 * face scoring 1 that is up to half a cell nearer. 0 picks the nearest cell only. Must not be negative.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0"))
	double CellScoreWeight = 0.25;

	/**
	 * How far (world units) a point looks for a free cell, measured in a straight line from the point to the centre of
	 * the cell (or of the box, for a point with a span). Must be greater than 0, and not below Min Radius. Also where the Distance
	 * settle reaches 0. Default constant 1000.
	 * Attribute (a number, required in that mode; default 'PackMaxRadius'): a point attribute or property gives each
	 * point its own radius; '@Data.PackMaxRadius' gives one per input. The constant is not a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDoubleAbs MaxRadius = FPCGUtilsPointShorthandDoubleAbs(1000.0, TEXT("PackMaxRadius"));

	/**
	 * Where the Distance settle starts to fall (world units, same measure as Max Radius): a point whose cell is within
	 * Min Radius settles fully, and the settle falls in a straight line to 0 at Max Radius. It does not change which
	 * cell a point takes, and it is only read when a settle uses Distance. Must not be above Max Radius. Default 0.
	 * Attribute (a number, required in that mode; default 'PackMinRadius'): a point attribute or property gives each
	 * point its own; '@Data.PackMinRadius' gives one per input. The constant is not a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDoubleAbs MinRadius = FPCGUtilsPointShorthandDoubleAbs(0.0, TEXT("PackMinRadius"));

	/**
	 * The grid axes a point may move along to reach its cell (default all three). An axis left out keeps the point in
	 * its own layer of cells along it: X | Y packs points sideways into the open sides of the body and never stacks
	 * them up or down, so no height is added. In Solid, a cell only counts as against the body across an allowed axis
	 * (with X | Y, resting on top of a cell is not enough). Leaving all out lets a point take only its own cell.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, Bitmask, BitmaskEnum="/Script/PCGUtilsVoxel.EPCGVoxelAxes"))
	int32 Axes = static_cast<int32>(EPCGVoxelAxes::All);

	/**
	 * Keep (default) leaves a point with no reachable free cell in range exactly as it came in (position, rotation,
	 * scale and bounds), with Packed = false; Remove drops it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelUnpackedPoints UnpackedPoints = EPCGVoxelUnpackedPoints::Keep;

	/** Whole Piece (default): a point with a span in In claims a box of that many cells. One Cell: spans are ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelInChunks InChunks = EPCGVoxelInChunks::WholePiece;

	/**
	 * Give each packed point bounds the size of the cells it fills, and scale 1. Bounds are never blended by the settle
	 * amount. Points that are not packed are not touched.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bSetBounds = true;

	/** How far each point moves along its path from its position to its cell centre. Default: all the way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Settle", meta=(PCG_Overridable))
	FPCGVoxelSettleAmount PositionSettle;

	/** How far each point turns from its rotation to the grid's. Default: all the way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Settle", meta=(PCG_Overridable))
	FPCGVoxelSettleAmount RotationSettle;

	/**
	 * Keep packed boxes (cell-sized, as placed) from intersecting each other and, in Solid, the Grid. A point left part
	 * way blocks the cells it rests in: later points path around it or pick another cell, and a later point that still
	 * runs into it stops just short of it. A point that collides where its settle amount puts it is moved further along
	 * its path, then back toward its start, to the first place that is free. Unresolved Overlap decides the rest.
	 * Points that are not packed are neither moved nor treated as obstacles.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Overlaps", meta=(PCG_Overridable))
	bool bPreventOverlaps = true;

	/** What happens to a point with no free place anywhere along its path. Default Return: it is left as it came in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Overlaps", meta=(PCG_Overridable, EditCondition="bPreventOverlaps"))
	EPCGVoxelUnresolvedOverlap UnresolvedOverlap = EPCGVoxelUnresolvedOverlap::Return;

	/** Bool written per point when Unresolved Overlap is Keep: whether it still overlaps another box. None to skip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Overlaps", meta=(PCG_Overridable))
	FName OverlappingAttribute = TEXT("Overlapping");

	/**
	 * Show the Unfilled Cells output pin: the Grid cells no point claimed, as a voxel set, one per Grid input. Off by
	 * default. It is only useful with Grid Cells = Targets; in Solid no point claims a Grid cell, so it holds the whole Grid.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bOutputUnfilledCells = false;

	/** How the Unfilled Cells output writes grid chunks. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputUnfilledCells"))
	EPCGVoxelChunkOutput UnfilledChunks = EPCGVoxelChunkOutput::Expand;

	/** Bool written per point: whether it found a cell. None to skip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName PackedAttribute = TEXT("Packed");

	/**
	 * Int32 written per point: the index of the Grid point whose cell it claimed (the first cell for a whole piece), or
	 * -1. Only Targets claims Grid cells; in Solid it is always -1. None to skip.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName TargetIndexAttribute = TEXT("VoxelTargetIndex");

	/** Float written per point: how far along its path it ended, 0 to 1, after overlaps were resolved. 0 when not packed. None to skip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName SettleAttribute = TEXT("Settle");

	/**
	 * Int32 written per point, optional: the turn it moved in, counted from 0 for each Grid input, or -1 when not
	 * packed. Use it to delay an animation so points arrive in the order they were packed. None to skip.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName OrderAttribute = TEXT("PackOrder");

	/**
	 * Int32 written per point, optional: the Order value of the earlier point this one depends on, or -1. For a point
	 * that reached its cell it is the arrived point its cell lies against (-1 when the cell touches the Grid body). For
	 * a point stopped short it is the point that blocked it. Together with Order this is the packing tree. None to skip.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName ParentAttribute = TEXT("PackParent");

	/** Int32 written per point, optional: the index of the Grid input it was packed against, or -1 when not packed. None to skip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName GridIndexAttribute = TEXT("PackGridIndex");

	/**
	 * Show the Paths output pin: for each In input, the route every packed point took, as points in travel order (its
	 * start, the centre of each cell it passed, its end). Each path point is a copy of its In point, metadata included.
	 * Off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Paths", meta=(PCG_Overridable))
	bool bOutputPaths = false;

	/** Int32 written per path point (always written on Paths): the index in Out of the point this path belongs to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Paths", meta=(PCG_Overridable, EditCondition="bOutputPaths"))
	FName PathPointIndexAttribute = TEXT("PackPointIndex");

	/** Float written per path point (always written on Paths): how far along the travelled path it is, 0 at the start to 1 at the end, by distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Paths", meta=(PCG_Overridable, EditCondition="bOutputPaths"))
	FName PathAlphaAttribute = TEXT("PackPathAlpha");

protected:
	/** Set by PostLoad on a node saved before 2026-12-01; ApplyDeprecationBeforeUpdatePins reads the old pin and clears it. */
	bool bCheckUnfilledPinOnLoad = false;

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSVOXEL_API FPCGVoxelPackPointsElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

namespace PCGVoxelPackPoints
{
	inline const FName GridLabel = TEXT("Grid");
	inline const FName UnfilledLabel = TEXT("Unfilled Cells");
	inline const FName PathsLabel = TEXT("Paths");

	/** Whether two oriented boxes intersect (separating axis test). Touching faces do not count. */
	PCGUTILSVOXEL_API bool BoxesOverlap(const FVector& CenterA, const FQuat& RotationA, const FVector& HalfA,
		const FVector& CenterB, const FQuat& RotationB, const FVector& HalfB);

	/**
	 * Of the rotations that map a box with half size Half onto itself (axis swaps between equal lengths, and flips),
	 * the one closest to Rotation. Both in grid space.
	 */
	PCGUTILSVOXEL_API FQuat ClosestBoxRotation(const FQuat& Rotation, const FVector& Half);
}
