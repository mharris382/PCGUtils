// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGRoutePathOnDynMesh.generated.h"

namespace PCGRoutePathOnDynMeshConstants
{
	inline const FName MeshInputPin = TEXT("Mesh");
	inline const FName PathInputPin = TEXT("Path");
	inline const FName PathsOutputPin = TEXT("Paths");
}

/** What Route Path does with the guide path. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshRouteMode : uint8
{
	OnMesh UMETA(DisplayName="On Mesh", ToolTip="Every guide point is projected onto the mesh and the whole path follows the surface."),
	AroundMesh UMETA(DisplayName="Around Mesh", ToolTip="The path is only changed where it would pass through the mesh: those stretches follow the surface from where the path goes in to where it comes out. The rest of the path is left as drawn.")
};

/**
 * Turns a sparse guide path into a dense path that follows a DynMesh surface.
 *
 * Every guide point is projected onto the mesh once, then each consecutive pair of projected anchors is joined
 * by the shortest path across the actual triangle surface (a geodesic). The segments are concatenated into one
 * ordered path, so an authored A - B - C guide becomes a continuous mesh-constrained route.
 *
 * Intended for climbing vines, cables and ropes routed over generated architecture, cracks, erosion streaks and
 * other surface detailing where the path must hug the geometry rather than cut through space. This is a direct
 * bridge from PCG paths to DynMesh topology, not a general graph-pathfinding system: there are no heuristics,
 * costs, obstacles or flood fills here.
 *
 * A DynMesh Selection (or a connected Selector) restricts routing to the selected triangle region, which is how
 * a vine is kept to one wall of a larger mesh.
 *
 * Mode Around Mesh (palette entry DynMesh | Route Path Around) keeps the guide path as drawn and reroutes only the
 * stretches that pass through the mesh, over its surface.
 *
 * Every surface path of a node run is solved in parallel: one working copy of each mesh serves all the guide paths
 * routed across it.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="geodesic path route surface vine cable crack shortest DynMesh mesh vertex point inside get is"))
class PCGKITCHENDYNMESH_API UPCGRoutePathOnDynMeshSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	/** This node's element runs its own loop over the inputs, not the process base's, so it has no Cache Result. */
	virtual bool SupportsResultCache() const override { return false; }

	/** Own executor: it solves every segment of every path in parallel itself. True so the node shows Disable Parallel, which that loop honours. */
	virtual bool SupportsParallelInputs() const override { return true; }

	/** Reads the mesh and emits paths, so it can take the mesh and the selection from one bound Selector. */
	virtual bool OffersBoundSelectorInput() const override { return true; }

	/** Routing runs across triangles, so any incoming vertex/edge selection converts to its incident faces. */
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = UE::Geometry::EGeometryElementType::Face;
		return true;
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("RoutePathOnDynMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** Guide points and the routed path are world space; the mesh is in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	virtual void PostLoad() override;

	/**
	 * On Mesh: every guide point is projected onto the mesh and the whole path follows the surface. Around Mesh: the
	 * path is left as drawn except where it would pass through the mesh. There it follows the surface from the point
	 * it goes in to the point it comes out; a guide point inside the mesh moves to the closest surface point. Inside
	 * is decided by winding number, so Around Mesh expects a closed mesh; on an open mesh the answer near the opening
	 * is a best guess. A stretch whose ends lie on separate pieces of the mesh is left straight, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshRouteMode Mode = EPCGUtilsDynMeshRouteMode::OnMesh;

	/**
	 * Moves every routed point this far along the surface normal sampled under it, in mesh-local units: positive lifts
	 * the path off the surface (a cable that should not sink into the wall), negative pushes it in. Points Around Mesh
	 * left in open space are not moved. @Data mode reads a number from each guide path (default attribute NormalOffset);
	 * required in that mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDouble NormalOffset = FPCGUtilsInputShorthandDouble(0.0, TEXT("NormalOffset"));

	/**
	 * Around Mesh: write a Bool point attribute that is true on every point this node put on the surface because the
	 * guide path was inside the mesh there (the points where the path goes in and comes out, and everything between),
	 * and false on the points left as drawn. Optional, off by default.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshRouteMode::AroundMesh", EditConditionHides))
	bool bOutputIsInside = false;

	/** Name of the Is Inside point attribute (Bool). Written only when Output Is Inside is on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshRouteMode::AroundMesh && bOutputIsInside", EditConditionHides))
	FName IsInsideAttributeName = TEXT("IsInside");

	/**
	 * Farthest a guide point may sit from the mesh and still be accepted as an anchor, in mesh-local units.
	 * Zero means unlimited, matching the module's existing distance-limit convention, and lets a sparse authored
	 * guide path float well off the generated geometry. A guide point beyond this distance fails its adjoining
	 * segments with a graph warning instead of snapping to a far-away part of the mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0"))
	double MaxProjectionDistance = 0.0;

	/**
	 * Also route from the last guide point back to the first when the input path reports itself closed through
	 * Is Closed Attribute Name. The output then repeats no point at the join, matching the closed-path
	 * convention used by DynMesh Selection To Paths.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bRouteClosedPaths = true;

	/**
	 * Name of the @Data Bool closed-loop attribute. This is a hard contract with the rest of the PCGUtils path
	 * toolset: it is read from the input path to decide whether to close the route, and always written to the
	 * output so downstream path consumers can tell open from closed. Optional on input (absent means open);
	 * nothing is written to the output when this is None.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName IsClosedAttributeName = TEXT("IsClosed");

	/**
	 * Where each routed point's attributes and per-point values come from in the guide path.
	 *
	 * A routed path is the guide path moved onto the mesh, not a new dataset, so it keeps the guide path's
	 * attributes in every metadata domain, its tags and its target actor. Routing does add points the guide path
	 * never had - the geodesic solver inserts one at every triangle crossing - and this setting decides what
	 * those in-between points are given. Interpolate: blend between the two guide points a routed point falls
	 * between; attributes that allow interpolation (floats, doubles, vectors, rotators, quats, transforms) are
	 * weighted by how far along the span the point sits, everything else (strings, names, bools, soft object paths)
	 * comes from the nearer guide point. Nearest: copy every attribute from the single nearest guide point, with no
	 * blending; use this when an attribute that happens to be a float is really an identifier or an index. None: emit
	 * a standalone path that inherits nothing from the guide path (no attributes, no target actor, no per-point
	 * values); only appropriate when the guide path is a throwaway construction input.
	 *
	 * Transform, Steepness and Seed are always this node's own regardless of the mode: the surface-aligned frame
	 * is the whole point of routing, Steepness comes from Point Steepness, and Seed is recomputed from the
	 * routed position so points sharing a guide point do not share a seed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsAttributeInheritance MetadataInheritance = EPCGUtilsAttributeInheritance::Interpolate;

	/** Steepness assigned to every generated path point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0", ClampMax="1"))
	float PointSteepness = 1.0f;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bWorldSpace = true;

protected:
	virtual FName GetMainInputPinLabel() const override { return PCGRoutePathOnDynMeshConstants::MeshInputPin; }
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGRoutePathOnDynMeshElement : public FPCGUtilsDynMeshProcessBaseElement
{
public:
	/**
	 * The geodesic solver itself is worker-thread safe (it only touches an owned FDynamicMesh3), but resolving
	 * PCG data and the DynMesh target actor transform is not - matching every other PCGUtilsDynMesh element.
	 */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
