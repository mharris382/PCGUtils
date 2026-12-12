// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "CurveOps/TriangulateCurvesOp.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshPathToMesh.generated.h"

namespace PCGDynMeshPathToMeshConstants
{
	inline const FName SelectionsPin = TEXT("Selections");
}

/**
 * Fills each closed path (or spline) with a triangulated DynMesh, optionally extruded into a solid.
 *
 * A replacement for the engine's Spline To Mesh that:
 *   - takes paths (point data marked closed by a @Data Boolean) directly, with no Create Spline step;
 *   - with Input Splines on, takes splines and 2D polygons exactly like the engine node;
 *   - copies the input's @Data attributes onto the output mesh;
 *   - frames the mesh at the path centroid, or at a transform the input carries in @Data;
 *   - can make the faces point toward an up direction whatever way the path winds;
 *   - cuts holes from other paths on the same pin that carry a tag (Has Hole Paths);
 *   - can inset the surface, leaving a border band along the outline and around every hole;
 *   - writes vertex colors (and chosen weight maps) from the path's points;
 *   - can output selections of the inset faces, the hole rims and the vertices at the path points.
 *
 * It asks nothing of its input that the engine node does not: an open path or spline is treated as closed by
 * default (Open Curves, as in the engine node), and the @Data closed flag on a path is optional.
 *
 * Coordinate space matches the engine node: vertices are stored relative to the mesh frame, and the frame
 * (a world transform) is written to the @Data Mesh Transform attribute. This is a creation node; it has no
 * DynMesh input, so there is no selection to honour.
 *
 * Exposed as two palette entries: DynMesh | Path To Mesh and DynMesh | Spline To Mesh.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), Category = "PCGUtils|DynMesh|Creation",
	meta = (Keywords = "DynMesh mesh path paths spline splines polygon closed fill cap floor triangulate extrude create"))
class PCGUTILSDYNMESH_API UPCGDynMeshPathToMeshSettings : public UPCGDynamicMeshBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshPathToMeshSettings();
	virtual void Serialize(FArchive& Ar) override;

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshCreation);
	}
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;

	/** Gives the shorthand members their plain override labels (Thickness, ThicknessAttribute, ...). */
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
	/** True when any Selection Output is on: the Selections pin exists. */
	bool HasSelectionOutputs() const { return bOutputInsetSelector || bOutputHoleSelector || bOutputPathVertSelector; }

	// ── Input ─────────────────────────────────────────────────────────────────

	/**
	 * Off: the In pin takes paths (point data, points in path order). On: it takes splines and 2D polygons, like
	 * the engine's Spline To Mesh. Not overridable, because it changes the In pin's type.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	bool bInputSplines = false;

	/**
	 * Optional, paths only. A @Data Boolean that marks a path as closed or open (the PCGEx convention). A path
	 * without it, or with this name empty, counts as closed. An open path follows Open Curves. The @Data. prefix
	 * is optional. Splines report their own closed state.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, EditCondition = "!bInputSplines", EditConditionHides))
	FName ClosedAttributeName = TEXT("IsClosed");

	/** Splines only. How far the triangulated outline may stray from the spline curve before more vertices are added. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings",
		meta = (PCG_Overridable, ClampMin = 0.001, EditCondition = "bInputSplines", EditConditionHides))
	double ErrorTolerance = 1.0;

	/**
	 * On: an open path or spline is skipped without a message and makes no mesh. Off: Open Curves decides what to do
	 * with it. A path is open when its Closed Attribute is false; a spline reports its own state.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bIgnoreOpenPaths = false;

	// ── Triangulation ─────────────────────────────────────────────────────────

	/** Whether and how to flatten the outline before filling it. Offset needs a flattened outline. 2D polygons always use Best Fit Plane. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Triangulation", meta = (PCG_Overridable))
	EFlattenCurveMethod FlattenMethod = EFlattenCurveMethod::DoNotFlatten;

	// ── Offset ────────────────────────────────────────────────────────────────
	// Named and ordered as on Path | Offset: Distance, Join, Mitre Limit, then what is particular to this node.

	/** Grows (positive) or shrinks (negative) the outline before filling it. Needs a Flatten Method. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset",
		meta = (PCG_Overridable, DisplayName = "Distance", EditCondition = "FlattenMethod != EFlattenCurveMethod::DoNotFlatten", EditConditionHides))
	double CurveOffset = 0.0;

	/** The shape of the corners of an offset outline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset",
		meta = (PCG_Overridable, DisplayName = "Join", EditCondition = "FlattenMethod != EFlattenCurveMethod::DoNotFlatten && CurveOffset != 0", EditConditionHides))
	EOffsetJoinMethod JoinMethod = EOffsetJoinMethod::Square;

	/** How far a mitre corner may reach before it is squared off. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset",
		meta = (PCG_Overridable, DisplayName = "Mitre Limit", ClampMin = 0.0, EditCondition = "FlattenMethod != EFlattenCurveMethod::DoNotFlatten && CurveOffset != 0 && JoinMethod == EOffsetJoinMethod::Miter", EditConditionHides))
	double MiterLimit = 1.0;

	/** Outer Side grows or shrinks the filled shape; Both Sides makes a band of Distance width along the outline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset",
		meta = (PCG_Overridable, DisplayName = "Closed Curves", EditCondition = "FlattenMethod != EFlattenCurveMethod::DoNotFlatten && CurveOffset != 0", EditConditionHides))
	EOffsetClosedCurvesMethod OffsetClosedCurves = EOffsetClosedCurvesMethod::OffsetOuterSide;

	/**
	 * What to do with an open path or spline. Treat As Closed (the default, as in the engine node) joins its ends
	 * and fills it. Offset makes a band of Distance width along it instead, and needs a Flatten Method and a
	 * Distance; without them the input is treated as closed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset", meta = (PCG_Overridable))
	EOffsetOpenCurvesMethod OpenCurves = EOffsetOpenCurvesMethod::TreatAsClosed;

	/** The shape of the ends of an offset open curve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Offset",
		meta = (PCG_Overridable, EditCondition = "FlattenMethod != EFlattenCurveMethod::DoNotFlatten && OpenCurves != EOffsetOpenCurvesMethod::TreatAsClosed && CurveOffset != 0", EditConditionHides))
	EOpenCurveEndShapes EndShapes = EOpenCurveEndShapes::Square;

	// ── Facing ────────────────────────────────────────────────────────────────

	/**
	 * Turn the faces so they point toward Up Direction, whichever way the path winds. Off: faces follow the
	 * winding (counter-clockwise seen from above faces up), as in the engine node.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Facing", meta = (PCG_Overridable))
	bool bFaceUpDirection = true;

	/**
	 * World-space direction the faces should point toward. In @Data mode, a required @Data Vector attribute on
	 * each input (default @Data.Normal); a missing or non-Vector attribute fails that input, the constant is not
	 * a fallback. Its length does not matter, but it must not be zero.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Facing",
		meta = (PCG_Overridable, EditCondition = "bFaceUpDirection", EditConditionHides))
	FPCGUtilsInputShorthandVector UpDirection;

	/** Reverses the faces. With Face Up Direction on, this makes them face away from Up Direction instead. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Facing", meta = (PCG_Overridable))
	bool bFlipResult = false;

	// ── Extrusion ─────────────────────────────────────────────────────────────

	/**
	 * Above 0, extrudes the fill into a solid this thick, toward the side the faces point. In @Data mode, a
	 * required numeric @Data attribute on each input (default @Data.Thickness, must be 0 or more); a missing or
	 * non-numeric attribute fails that input, the constant is not a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Extrusion", meta = (PCG_Overridable))
	FPCGUtilsInputShorthandDoubleAbs Thickness;

	/** Extrusion direction. Left at +Z with Extrude In Local Space on, the fill extrudes straight along its normals. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Extrusion", meta = (PCG_Overridable))
	FVector ExtrusionVector = FVector::ZAxisVector;

	/** On: Extrusion Vector is relative to each vertex normal (+Z is along the normal). Off: it is a world direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Extrusion", meta = (PCG_Overridable))
	bool bExtrudeInLocalSpace = true;

	// ── Holes ─────────────────────────────────────────────────────────────────

	/**
	 * On: inputs on the In pin that carry Hole Path Tag are holes, not shapes. Each is cut out of every shape it
	 * overlaps (seen along the shape's plane normal) and makes no mesh of its own. Cutting needs a flat outline:
	 * with Flatten Method on Do Not Flatten the shape is cut on its best-fit plane and its heights are put back
	 * afterwards. Not overridable with the tag, because together they decide which inputs make a mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Holes")
	bool bHasHolePaths = false;

	/** The data tag that marks an input as a hole. Matched whole, case sensitive (a tag "Hole:1" does not match "Hole"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Holes",
		meta = (EditCondition = "bHasHolePaths", EditConditionHides))
	FString HolePathTag = TEXT("Hole");

	// ── Inset ─────────────────────────────────────────────────────────────────

	/**
	 * Insets the surface: the faces shrink inward by Inset Amount from the outline and outward from every hole, and
	 * a band of new faces fills the gap. With Thickness, only the side the faces point toward is inset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Inset", meta = (PCG_Overridable))
	bool bInsetSurface = false;

	/**
	 * Width of the band, in the same units as Thickness. 0 makes no band. In @Data mode, a required numeric @Data attribute on each
	 * shape (default @Data.InsetAmount, must be 0 or more); a missing or non-numeric attribute fails that input, the
	 * constant is not a fallback. An amount wider than half the narrowest part of the shape folds the inset faces
	 * over each other; the node warns when that happens.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Inset",
		meta = (PCG_Overridable, EditCondition = "bInsetSurface", EditConditionHides))
	FPCGUtilsInputShorthandDoubleAbs InsetAmount;

	// ── Vertex Data ───────────────────────────────────────────────────────────

	/**
	 * Paths only. Carry the path's point values onto the mesh vertices. A vertex at a path point takes that point's
	 * value; any other vertex takes the value at the nearest place on the outline (or hole), interpolated between the
	 * two points either side. Splines and 2D polygons have no points, so nothing is written for them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Vertex Data", meta = (PCG_Overridable))
	bool bForwardPointAttributesToVertices = true;

	/** Write the mesh's vertex colors from Vertex Color Source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Vertex Data",
		meta = (PCG_Overridable, EditCondition = "bForwardPointAttributesToVertices", EditConditionHides))
	bool bWriteVertexColor = true;

	/**
	 * Optional. The point property or attribute the vertex colors are read from (a Vector4, or anything that converts
	 * to one). Default: the point color. An input without it gets no vertex colors, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Vertex Data",
		meta = (PCG_Overridable, EditCondition = "bForwardPointAttributesToVertices && bWriteVertexColor", EditConditionHides))
	FPCGAttributePropertyInputSelector VertexColorSource;

	/**
	 * Optional. Numeric point attributes to write as vertex weight maps of the same name (the per-vertex number a
	 * DynMesh can carry, read by the nodes that take a weight map). An input without one of them, or with it as a
	 * non-numeric type, skips that name with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Vertex Data",
		meta = (EditCondition = "bForwardPointAttributesToVertices", EditConditionHides))
	TArray<FName> VertexWeightAttributes;

	// ── Mesh Transform ────────────────────────────────────────────────────────

	/**
	 * Store the mesh in the PCG target actor's local space, the space the other DynMesh nodes expect. The frame is
	 * then the actor's transform and the three options below are not used. Off: the frame options below decide.
	 * On by default; nodes saved before 2026-12-11 keep it off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh Transform", meta = (PCG_Overridable))
	bool bConvertWorldToActorLocal = true;

	/**
	 * Frame the mesh with a transform read from the input's @Data, when the input carries it. Takes priority over
	 * Use Centroid. An input without the attribute falls back to the next option; one with it as a non-Transform
	 * type falls back too, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh Transform", meta = (PCG_Overridable))
	bool bUseTransformAttribute = true;

	/**
	 * Optional. The @Data Transform attribute to frame the mesh with, for example the component transform written
	 * by Get Component Data. The @Data. prefix is optional.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh Transform",
		meta = (PCG_Overridable, EditCondition = "bUseTransformAttribute", EditConditionHides))
	FName TransformAttributeName = TEXT("RelativeTransform");

	/**
	 * Frame the mesh at the average of the path's points (a spline's control points), with no rotation or scale.
	 * Off: a spline or polygon uses its own transform, as in the engine node, and a path uses the world origin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh Transform", meta = (PCG_Overridable))
	bool bUseCentroid = true;

	/**
	 * The @Data Transform attribute written on every output: the frame the mesh vertices are relative to, in
	 * world space. Always written, because the mesh cannot be placed without it; MeshTransform matches the
	 * engine's Spline To Mesh, so downstream nodes keep working.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Mesh Transform", meta = (PCG_Overridable))
	FName MeshTransformAttributeName = TEXT("MeshTransform");

	// ── Data ──────────────────────────────────────────────────────────────────

	/** Copy every @Data attribute of the input onto its output mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output", meta = (PCG_Overridable))
	bool bCopyDataAttributes = true;

	/** Paths only. Also copy the Closed Attribute. Off by default: a filled mesh is not a path, so the flag means nothing on it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Output",
		meta = (PCG_Overridable, EditCondition = "bCopyDataAttributes && !bInputSplines", EditConditionHides))
	bool bCopyClosedAttribute = false;

	// ── Selection Outputs ─────────────────────────────────────────────────────

	/**
	 * Adds the Selections pin and puts on it, per mesh, a selection of the inset faces (the faces inside the band).
	 * Needs Inset Surface with an amount above 0; otherwise that mesh has no such selection. Not overridable,
	 * because it adds a pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs")
	bool bOutputInsetSelector = false;

	/** The data tag put on the inset selection, so it can be told from the others on the Selections pin. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs",
		meta = (PCG_Overridable, EditCondition = "bOutputInsetSelector", EditConditionHides))
	FString InsetSelectorTag = TEXT("Inset");

	/** What the inset selection holds: the faces, or their vertices or edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs",
		meta = (PCG_Overridable, EditCondition = "bOutputInsetSelector", EditConditionHides))
	EPCGUtilsDynMeshSelectionElementType InsetSelectorDomain = EPCGUtilsDynMeshSelectionElementType::Triangle;

	/**
	 * Adds the Selections pin and puts on it, per mesh that had holes cut, a selection of the hole rims: the edges
	 * that run along a hole path (on a solid, on both sides). Not overridable, because it adds a pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs")
	bool bOutputHoleSelector = false;

	/** The data tag put on the hole selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs",
		meta = (PCG_Overridable, EditCondition = "bOutputHoleSelector", EditConditionHides))
	FString HoleSelectorTag = TEXT("Hole");

	/** What the hole selection holds: the rim edges, or their vertices or the faces that touch them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs",
		meta = (PCG_Overridable, EditCondition = "bOutputHoleSelector", EditConditionHides))
	EPCGUtilsDynMeshSelectionElementType HoleSelectorDomain = EPCGUtilsDynMeshSelectionElementType::Edge;

	/**
	 * Adds the Selections pin and puts on it, per mesh, a vertex selection of the vertices that sit at the path's
	 * points (on a solid, the side the path lies on). Not overridable, because it adds a pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs")
	bool bOutputPathVertSelector = false;

	/** The data tag put on the path vertex selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings|Selection Outputs",
		meta = (PCG_Overridable, EditCondition = "bOutputPathVertSelector", EditConditionHides))
	FString PathVertSelectorTag = TEXT("PathVerts");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGUTILSDYNMESH_API FPCGDynMeshPathToMeshElement : public IPCGDynamicMeshBaseElement
{
public:
	/** Resolving the target actor (Convert World To Actor Local) needs the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
