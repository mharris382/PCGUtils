// Copyright Max Harris

#pragma once

#include "Elements/PCGUtilsDynMeshTopologyProcessBase.h"

#include "PCGDynMeshExtrudeToPaths.generated.h"

namespace PCGDynMeshExtrudeToPathsConstants
{
	inline const FName PathsPin = TEXT("Paths");
}

/** How the rim of the selected faces is matched to the paths. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeToPathsMatching : uint8
{
	/**
	 * Each path is a closed outline, and the rim loop whose shape is closest to it is fitted to it. Point count, order,
	 * start and winding do not matter and no attribute is needed, so the paths can come from any path operation
	 * (offsets, booleans, smoothing, resampling).
	 */
	ByShape UMETA(DisplayName="By Shape"),
	/**
	 * Each path point names the rim vertex it moves by vertex ID. Needs paths from DynMesh | Selection To Paths with
	 * Output Vertex Index on, one point per rim vertex.
	 */
	ByVertexID UMETA(DisplayName="By Vertex ID"),
	/**
	 * The selected faces are removed and the area is rebuilt from the paths. Each connected selected area takes the
	 * paths that lie inside it (an inset) or around it (an outset); the area between its rim and the paths is filled
	 * with clean triangles that join only points that can see each other, with no edge crossing a path. One rim may
	 * take any number of paths (an offset can split one outline into several), and paths can come in levels (the
	 * Iteration Attribute): each level is joined to the one before it, and the last is filled. Nothing inside the
	 * selected faces survives.
	 */
	Rebuild UMETA(DisplayName="Rebuild")
};

/** What becomes of the selected faces in By Shape matching. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeToPathsInnerFaces : uint8
{
	/**
	 * The selected faces stay, with their rim fitted onto the path: the rim's vertices move onto it and the path's
	 * extra corners are inserted into the rim edges. Interior vertices, UVs and the surface's own shape survive.
	 */
	Keep UMETA(DisplayName="Keep Faces"),
	/**
	 * The selected faces are cut out and replaced by a flat fill of the path. The cap is clean whatever the path
	 * looks like, but has no interior vertices: right for a flat top, wrong for a shaped surface.
	 */
	Refill UMETA(DisplayName="Refill From Path")
};

/** What the vertices inside the selected faces do when their rim is moved to the paths. */
UENUM()
enum class EPCGUtilsDynMeshExtrudeToPathsInterior : uint8
{
	/** They stay where they are. Right for an inset, where the rim moves within the surface. */
	Keep UMETA(DisplayName="Keep In Place"),
	/** They move by the average of how far the rim of their area moved. Right for an extrude, where the faces are carried along. */
	FollowRim UMETA(DisplayName="Follow The Rim")
};

/**
 * Extrudes or insets the selected faces to a rim you supply as paths.
 *
 * The selected faces are separated from the faces around them along their boundary and joined back with a strip of
 * new faces, as Extrude Faces and Inset Faces do. The difference is where the separated rim goes: onto the paths,
 * instead of along a direction or by a distance. Whether the result is an inset, an extrude or something in between
 * is decided only by where the paths are.
 *
 * By Shape (the default) treats each path as a closed outline. Each rim loop of the selection is fitted to the path
 * nearest it in shape; the strip is triangulated between the rim and the path whatever their point counts, joining
 * every rim vertex to the run of path corners nearest it. Every path corner becomes a vertex, so the result has
 * exactly the path's shape. Feed it Selection To Paths followed by any path operations - a Clipper2 offset, a
 * boolean, a smooth - with no attribute bookkeeping.
 *
 * By Vertex ID is the older one-for-one mode: each path point names the rim vertex it moves.
 *
 * Rebuild (the default) is the mode for path offsets. It does not fit a rim to one path: it removes the selected
 * faces and fills between each selected area's rim and all the paths that lie inside (or around) it, so one rim can
 * end on several paths, and levels of paths (an iterated offset) become rings one inside the next. See
 * PCGUtilsDynMeshPathRings for how the rings are triangulated.
 *
 * Requires a selection: with the whole mesh selected there is no rim.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh mesh selection selector extrude inset offset faces path paths rim boundary vertex id outline shape clipper"))
class PCGUTILSDYNMESH_API UPCGDynMeshExtrudeToPathsSettings : public UPCGUtilsDynMeshTopologyProcessBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshExtrudeToPaths"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;
	virtual void PostLoad() override;

	/**
	 * How rim and paths are matched. Rebuild (default) removes the selected faces and fills between their rim and the
	 * paths that lie inside or around it, level by level: the one to use with path offsets. By Shape fits each rim loop
	 * to the one closest path outline and keeps the faces. By Vertex ID moves each rim vertex to the point naming it.
	 * Nodes saved before Rebuild existed load as By Shape; before By Shape existed, as By Vertex ID.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshExtrudeToPathsMatching Matching = EPCGUtilsDynMeshExtrudeToPathsMatching::Rebuild;

	/**
	 * Rebuild: optional @Data attribute (int32 or int64) on each path giving its level: the lowest value is the level
	 * nearest the rim, and each higher value is joined to the one below it. It is what an iterated path offset writes
	 * (PCGEx Clipper2 Offset writes Iteration). A path without it is level 0, so paths from a single offset need
	 * nothing. None reads no attribute: every path is one level. A tag of the form Name:Value is read when the
	 * attribute is missing. The @Data. prefix is optional.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::Rebuild", EditConditionHides))
	FName IterationAttribute = TEXT("Iteration");

	/**
	 * Rebuild: also fill the area inside the last level of paths (for an outset, the selected area itself). Off leaves
	 * a hole there, edged by the last level.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::Rebuild", EditConditionHides))
	bool bFillInside = true;

	/** By Shape: whether the selected faces are kept with their rim fitted to the path, or replaced by a flat fill of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::ByShape", EditConditionHides))
	EPCGUtilsDynMeshExtrudeToPathsInnerFaces InnerFaces = EPCGUtilsDynMeshExtrudeToPathsInnerFaces::Keep;

	/**
	 * By Shape: the largest shape distance (mean distance between rim and path outline, both ways) at which a rim loop
	 * and a path still match. A rim loop with no path within it stays where it is; a path with no rim loop is unused.
	 * Both are logged. Zero matches at any distance.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0.0", EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::ByShape", EditConditionHides))
	double MaxMatchDistance = 0.0;

	/**
	 * By Vertex ID: point attribute (int32, required on every point of Paths) naming the mesh vertex the point belongs
	 * to. It is what DynMesh | Selection To Paths writes when Output Vertex Index is on, under the same default name.
	 * By Shape reads no attribute.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::ByVertexID", EditConditionHides))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/**
	 * The path points are in world space and are brought into the mesh's own space (the PCG target actor's) before
	 * they are used. Leave on when the paths came from Selection To Paths with Output To World Space on, which is
	 * its default. Turn off when they were output mesh-local.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bPathsInWorldSpace = true;

	/**
	 * What the vertices inside the selected faces do. Faces with no vertex of their own inside are not affected.
	 * Does not apply to Refill From Path, which has no interior vertices.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::ByVertexID || (Matching == EPCGUtilsDynMeshExtrudeToPathsMatching::ByShape && InnerFaces == EPCGUtilsDynMeshExtrudeToPathsInnerFaces::Keep)", EditConditionHides))
	EPCGUtilsDynMeshExtrudeToPathsInterior InteriorVertices = EPCGUtilsDynMeshExtrudeToPathsInterior::Keep;

	/** UVs of the new strip faces (and of a refilled cap) are planar-projected and scaled by this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	float UVScale = 1.0f;

	/** Which faces come out as the result selection: the faces that were selected, the new strip, or both. */
	// No longer offered (2026-12-12): the named Selection Outputs give each region its own pin. The row only shows on a
	// node saved with another value than Cap / Inner Faces, so that graph keeps its result and can be set back.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", AdvancedDisplay,
		meta=(EditCondition="ResultRegion != EPCGUtilsDynMeshFaceRegionResult::Faces", EditConditionHides))
	EPCGUtilsDynMeshFaceRegionResult ResultRegion = EPCGUtilsDynMeshFaceRegionResult::Faces;

	/** The inner faces: the selected faces after their rim moved to the paths; in Rebuild, the fill inside the last level (region value 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Inner"))
	FPCGUtilsDynMeshSelectorOutputSettings InnerOutput;

	/** The strip: the new faces between the old rim and the paths; in Rebuild, every level's ring (region value 2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Strip"))
	FPCGUtilsDynMeshSelectorOutputSettings StripOutput;

	/** The path edges that bound the inner faces: the edges between the inner faces and the strip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Inner Loop"))
	FPCGUtilsDynMeshSelectorOutputSettings InnerLoopOutput;

	/** The original rim: the edges between the strip and the faces round it, plus the strip's open edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections", meta=(DisplayName="Outer Loop"))
	FPCGUtilsDynMeshSelectorOutputSettings OuterLoopOutput;

	virtual void GetSelectorOutputs(TArray<FPCGUtilsDynMeshSelectorOutputDeclaration>& OutOutputs) const override;

	virtual bool RequiresSelection() const override { return true; }
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Face;
		return true;
	}

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TSharedPtr<FPCGUtilsDynMeshTopologyOperation> CreateTopologyOperation(FPCGContext* Context) const override;
};
