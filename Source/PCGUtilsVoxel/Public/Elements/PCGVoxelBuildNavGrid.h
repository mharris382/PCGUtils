// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/Creation/PrimitiveBuilder/PCGUtilsPrimitiveFittingDetails.h"
#include "Elements/PCGVoxelSettingsBase.h"
#include "PCGElement.h"

#include "PCGVoxelBuildNavGrid.generated.h"

namespace PCGVoxelBuildNavGridPins
{
	inline const FName VoxelGrid = TEXT("VoxelGrid");
	inline const FName Bounds = TEXT("Bounds");
	inline const FName Vtx = TEXT("Vtx");
	inline const FName Edges = TEXT("Edges");
}

/** How the agent using a nav grid moves. */
UENUM(BlueprintType)
enum class EPCGVoxelNavAgentType : uint8
{
	/** Moves freely through empty space, keeping Surface Clearance from filled cells. */
	Flying,
	/**
	 * Stands on the surface of filled cells: on the face that points along Primary Surface Axis, stepping up and down
	 * by Step Height (and jumping, with Enable Jumping), or on any face with Can Climb.
	 */
	Surface,
};

/** The face a surface agent stands on: the agent's up. It falls the other way. */
UENUM(BlueprintType)
enum class EPCGVoxelNavUpAxis : uint8
{
	PositiveZ UMETA(DisplayName="+Z"),
	NegativeZ UMETA(DisplayName="-Z"),
	PositiveX UMETA(DisplayName="+X"),
	NegativeX UMETA(DisplayName="-X"),
	PositiveY UMETA(DisplayName="+Y"),
	NegativeY UMETA(DisplayName="-Y"),
};

/** Which empty space a flying nav grid fills when no Bounds limit it further. */
UENUM(BlueprintType)
enum class EPCGVoxelNavFlyingSpace : uint8
{
	/** Every empty cell in the set's bounds grown by Padding cells on each side (or in Bounds, when connected). */
	PaddedBox UMETA(DisplayName="Padded Box"),
	/** Only empty space no path through empty cells leads out of: a sealed interior. */
	EnclosedOnly UMETA(DisplayName="Enclosed Only"),
	/** Only empty space joined to the outside. */
	OutsideOnly UMETA(DisplayName="Outside Only"),
};

/**
 * Builds a navigation graph from a voxel set, as a PCGEx cluster: Vtx (one point per vertex) and Edges (one point per
 * connection), paired by the PCGEx tags and attributes, so every PCGEx cluster node (pathfinding, refinement, flood
 * fill) reads it with no bridge node. Each connected island is its own Edges data, all sharing the input's Vtx data.
 *
 * Flying: the agent fits in every empty cell where its box (Agent Size) keeps Surface Clearance from every filled cell.
 * Uncompressed, each such cell is a vertex with edges to its face neighbours (and, with diagonals, to edge and corner
 * neighbours when no corner is cut). Compressed (default), those cells are merged into boxes: one vertex at each box's
 * centre, portal vertices on the faces boxes share, hub cubes round each centre (Hub Cubes), and every edge a
 * straight line inside one box.
 *
 * Surface: the agent stands on filled cells, up being Primary Surface Axis. Vertices are the cells it can stand in;
 * edges walk to the side, stepping up or down by Step Height. With Enable Jumping, jump edges cross gaps, climb ledges
 * and drop off them within the agent's jump limits (edge outputs IsJump, JumpRise, IsOneWay). With Can Climb it may
 * stand on any face instead, and moves round edges and corners.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="voxel voxels nav navigation grid graph cluster pcgex vtx edges flying fly agent path pathfinding air"))
class PCGUTILSVOXEL_API UPCGVoxelBuildNavGridSettings : public UPCGVoxelSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelBuildNavGrid"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** How the agent moves: Flying through empty space, or Surface (standing on filled cells). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGVoxelNavAgentType AgentNavType = EPCGVoxelNavAgentType::Flying;

	/**
	 * The agent's size in cells along the grid's X, Y and Z (each greater than 0). Each axis is rounded up to whole
	 * cells; the agent needs that many empty cells, and a vertex sits at the middle of them (an even count puts it on a
	 * cell boundary). Constant, or one value per input from @Data (Vector, default attribute AgentSize).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandVector AgentSize = FPCGUtilsInputShorthandVector(FVector(1.0, 1.0, 2.0), TEXT("AgentSize"));

	/** Treat thin gaps in the set (slots and holes narrower than 2 x Gap Radius + 1 cells) as filled: the agent never enters them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bIgnoreGaps = true;

	/** Gaps narrower than 2 x this + 1 cells count as filled (1: one-cell slots). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bIgnoreGaps", ClampMin=1, ClampMax=16, UIMin=1, UIMax=8))
	int32 GapRadius = 1;

	/** Also connect edge and corner neighbours (up to 26 per vertex), where every cell the move passes beside is a vertex too, so no corner is cut. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bEnableDiagonals = false;

	/** The node stops with an error when the box of cells it works over has more cells than this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1"))
	int64 MaxCells = 64 * 1024 * 1024;

	/** Flying: which empty space to fill. Bounds, when connected, limits it further. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Flying", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Flying", EditConditionHides))
	EPCGVoxelNavFlyingSpace FlyingSpace = EPCGVoxelNavFlyingSpace::PaddedBox;

	/** Flying: cells of empty space added round the set's bounds on every side (no Bounds connected). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Flying", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Flying", EditConditionHides, ClampMin=0, UIMin=0, UIMax=16))
	int32 Padding = 2;

	/**
	 * Flying: how far, in cells, the agent's box keeps from each filled cell's box (0: it may touch; 1: never in a cell
	 * next to one, diagonals included). Per filled point (an attribute gives hazardous cells a wider berth), or constant.
	 * Optional attribute: Double, 0 or greater, default name SurfaceClearance.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Flying", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Flying", EditConditionHides))
	FPCGUtilsPointShorthandDoubleAbs SurfaceClearance = FPCGUtilsPointShorthandDoubleAbs(1.0, TEXT("SurfaceClearance"));

	/**
	 * Flying: how far, in cells, a cell's box lies from every filled cell's box (Euclidean, box to box) to count as
	 * aerial. 0: every empty cell is aerial.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Flying", meta=(PCG_Overridable, ClampMin=0, UIMin=0, UIMax=16))
	int32 AerialCellDistance = 2;

	/**
	 * Surface: the agent may stand on any face of a filled cell (walls and ceilings too) and moves round outside edges
	 * and corners; Primary Surface Axis, Step Height and jumping do not apply. Compression and hub cubes work as in
	 * Flying, over the cells that touch a filled cell.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Surface", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface", EditConditionHides))
	bool bCanClimb = false;

	/** Surface: the agent's up, in the grid's frame. It stands on the face of a filled cell that points this way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Surface", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb", EditConditionHides))
	EPCGVoxelNavUpAxis PrimarySurfaceAxis = EPCGVoxelNavUpAxis::PositiveZ;

	/**
	 * Surface: the most cells the agent steps up or down when it moves to the side; the cells above the lower side must
	 * be clear for it to pass. Rounded down to whole cells, 0 or greater (0: flat floors only). Constant, or one value per
	 * input from @Data (Double, default attribute StepHeight).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Surface", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb", EditConditionHides))
	FPCGUtilsInputShorthandDoubleAbs StepHeight = FPCGUtilsInputShorthandDoubleAbs(1.0, TEXT("StepHeight"));

	/**
	 * Surface: where along up a vertex sits in the cell the agent stands in. 1: on the filled cell's face; 0: the cell's
	 * centre; -1: half a cell above the centre. From -1 to 1. With Can Climb it moves towards (or away from) the faces
	 * the cell touches, on vertices at a cell centre. Constant, or one value per input from @Data (Double, default
	 * attribute SurfaceVtxOffset).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Surface", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface", EditConditionHides))
	FPCGUtilsInputShorthandDouble SurfaceVtxOffset = FPCGUtilsInputShorthandDouble(0.0, TEXT("SurfaceVtxOffset"));

	/**
	 * Surface: move vertices by how far the filled points' bounds reach past their cells (a surface offset from Voxel |
	 * Offset Surface, for example), so they sit on the visible surface rather than the cell face.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Surface", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface", EditConditionHides))
	bool bUseSurfaceOffset = false;

	/**
	 * Surface, not climbing: add jump edges where walking cannot go: across gaps in the floor, up ledges taller than Step
	 * Height and down drops deeper than it, within Jump Distance, Jump Height and Max Drop Height. Jumps start from the
	 * last cell before the edge and land on the nearest cell at each height in each direction, and the agent's box must fit along the jump: up from
	 * the take-off, across at the higher end plus Jump Arc Height, down to the landing. Thin gaps Ignore Gaps fills are
	 * walked over, not jumped. PCGEx edges have no direction: IsOneWay and JumpRise tell which way a jump can go.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb"))
	bool bEnableJumping = false;

	/**
	 * Jumping: the farthest the agent jumps to the side, in cells, centre to centre (a gap of Jump Distance - 1 cells).
	 * 1 or greater. Constant, or one value per input from @Data (Double, default attribute JumpDistance).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb && bEnableJumping"))
	FPCGUtilsInputShorthandDoubleAbs JumpDistance = FPCGUtilsInputShorthandDoubleAbs(3.0, TEXT("JumpDistance"));

	/**
	 * Jumping: the most cells the agent rises in a jump, take-off to landing. Rounded down to whole cells. Constant, or
	 * one value per input from @Data (Double, default attribute JumpHeight).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb && bEnableJumping"))
	FPCGUtilsInputShorthandDoubleAbs JumpHeight = FPCGUtilsInputShorthandDoubleAbs(2.0, TEXT("JumpHeight"));

	/**
	 * Jumping: the most cells the agent falls in a jump or off a ledge. Rounded down to whole cells. A jump within Max
	 * Drop Height one way but over Jump Height the other is one way (IsOneWay). Constant, or one value per input from
	 * @Data (Double, default attribute MaxDropHeight).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb && bEnableJumping"))
	FPCGUtilsInputShorthandDoubleAbs MaxDropHeight = FPCGUtilsInputShorthandDoubleAbs(4.0, TEXT("MaxDropHeight"));

	/**
	 * Jumping: headroom in cells the jump needs above its higher end, all the way across: a low ceiling over a gap blocks
	 * the jump. Rounded up to whole cells, 0 or greater. Constant, or one value per input from @Data (Double, default
	 * attribute JumpArcHeight).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb && bEnableJumping"))
	FPCGUtilsInputShorthandDoubleAbs JumpArcHeight = FPCGUtilsInputShorthandDoubleAbs(1.0, TEXT("JumpArcHeight"));

	/** Jumping: jump only along the grid's two side axes, not at angles (far fewer edges). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Jumping", meta=(PCG_Overridable, EditCondition="AgentNavType==EPCGVoxelNavAgentType::Surface && !bCanClimb && bEnableJumping"))
	bool bJumpAlongAxesOnly = false;

	/**
	 * Merge the cells the agent fits in into boxes instead of one vertex per cell: each box gets a centre vertex, the
	 * faces boxes share get portal vertices (one per Compression Size tile), and every edge is a straight line inside
	 * one box, so it never leaves free space. Two boxes with the same face meet centre to centre with no portal.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable))
	bool bEnableCompression = true;

	/**
	 * Compression: the largest box side, in cells, near surfaces (every cell when aerial collapse is off), and the
	 * widest portal tile on a shared face. Rounded to whole cells, 1 or greater. Constant, or one value per input from
	 * @Data (Double, default attribute CompressionSize).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable, EditCondition="bEnableCompression"))
	FPCGUtilsInputShorthandDoubleAbs CompressionSize = FPCGUtilsInputShorthandDoubleAbs(4.0, TEXT("CompressionSize"));

	/**
	 * Compression: nested cubes round the centre of each box two or more portals open into, so paths through a box bend
	 * round its middle instead of all meeting at one centre vertex. Cube c of N sits (c + 1) / (N + 1) of the way from
	 * the centre to the box's extent (one cube: halfway). Its corners join the centre (the innermost cube) or the cube
	 * inside it, its sides join along the lattice, and each portal joins its centre and the outermost cube's nearest
	 * point (every point tied for nearest). 0: portals join only the centre. Each cube adds up to 8 vertices and about 20
	 * edges per box at 1 subdivision; keep it low.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable, EditCondition="bEnableCompression", ClampMin=0, UIMin=0, UIMax=3))
	int32 HubCubes = 1;

	/**
	 * Compression: steps along each side of a hub cube's surface (1: just its corners). A cube of n steps has
	 * 6 n^2 + 2 points and more edges; it gives portals a closer point to join.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable, EditCondition="bEnableCompression && HubCubes > 0", ClampMin=1, UIMin=1, UIMax=4))
	int32 HubSubdivisions = 1;

	/**
	 * Flying, compression: cells at least Aerial Cell Distance from every filled cell are aerial; merge them into boxes
	 * up to Aerial Cell Collapse Size instead of Compression Size. Aerial and near cells never share a box.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable, EditCondition="bEnableCompression"))
	bool bCollapseAerialCells = true;

	/** Flying, aerial collapse: the largest box of aerial cells, in cells along X, Y and Z (each 1 or greater). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Compression", meta=(PCG_Overridable, EditCondition="bEnableCompression && bCollapseAerialCells"))
	FIntVector AerialCellCollapseSize = FIntVector(16);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputSurfaceDistance = true;

	/** Optional output on Vtx, Double: distance in world units from the vertex's cell centre to the nearest filled cell's box. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputSurfaceDistance"))
	FName SurfaceDistanceAttribute = TEXT("SurfaceDistance");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputNearestVoxelIndex = false;

	/**
	 * Optional output on Vtx, Integer32: index in the input of the point filling the nearest filled cell (a chunk's own
	 * point for a chunked set); -1 when the set is empty. Gaps Ignore Gaps fills are not counted as filled here.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputNearestVoxelIndex"))
	FName NearestVoxelIndexAttribute = TEXT("NearestVoxelIndex");

	/** When two filled cells are equally near, the one lying further along the first axis wins, then the second, then the third. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputNearestVoxelIndex"))
	EPCGUtilsAxisOrder NearestVoxelAxisPriority = EPCGUtilsAxisOrder::XYZ;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsAerial = true;

	/**
	 * Optional output on Vtx, Boolean: true for a vertex in aerial space (Aerial Cell Distance from every filled cell).
	 * A box centre takes its box's cells; a portal is aerial when the boxes on both sides are.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputIsAerial"))
	FName IsAerialAttribute = TEXT("IsAerial");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsPortal = true;

	/**
	 * Optional output on Vtx, Boolean: true on a portal vertex (on a face two boxes share). Portals keep paths in free
	 * space between boxes; downstream they can be dropped from a found path to smooth it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputIsPortal"))
	FName IsPortalAttribute = TEXT("IsPortal");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputChunkSize = true;

	/**
	 * Optional output on Vtx, Vector: the size in cells of the box a centre vertex stands for ((1, 1, 1) uncompressed);
	 * (0, 0, 0) on portals and hub cube points, which tells centres from the rest.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputChunkSize"))
	FName ChunkSizeAttribute = TEXT("ChunkSize");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsJump = true;

	/** Optional output on Edges, Boolean, written when jumping is on: true on a jump edge, false on a walking edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputIsJump"))
	FName IsJumpAttribute = TEXT("IsJump");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputJumpRise = true;

	/**
	 * Optional output on Edges, Double, written when jumping is on: on a jump, how far in world units the landing at the edge's second vertex (the
	 * end of PCGEx/EData) lies above the first, along the agent's up; negative when it is below. 0 on other edges.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputJumpRise"))
	FName JumpRiseAttribute = TEXT("JumpRise");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputIsOneWay = true;

	/**
	 * Optional output on Edges, Boolean, written when jumping is on: true on a jump the agent can only take downwards (its rise is over Jump Height
	 * but its drop within Max Drop Height); JumpRise says which end is lower. False on every other edge.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputIsOneWay"))
	FName IsOneWayAttribute = TEXT("IsOneWay");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSVOXEL_API FPCGVoxelBuildNavGridElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
