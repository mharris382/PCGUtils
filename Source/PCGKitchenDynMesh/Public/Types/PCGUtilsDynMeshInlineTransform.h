// Copyright Max Harris

#pragma once

// Inline transform (2026-12-08): a reusable offset / rotation / scale with Blender-style axis constraints, a pivot and an
// orientation, applied to part of a mesh by one shared function. Used by topology nodes as a secondary operation on one of
// their Selection Outputs and once per pass by iterating nodes. Not an FTransform: each component has its own axis flags,
// and the frame it is applied in is built from the selection (median, bounds, normal, per island) when it runs.
// See Docs/PCGUtilsDynMesh.md, "Inline Transform".

#include "CoreMinimal.h"
#include "Selections/GeometrySelection.h"

#include "PCGUtilsDynMeshInlineTransform.generated.h"

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Which axes of the Orientation frame a component applies on, as Blender's axis constraints (X, Y, Z, or a plane such as
 * XY). All three (the default) is no constraint. A component's value on an axis that is off is ignored: no offset along
 * it, scale 1 along it, no rotation about it.
 */
UENUM(meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EPCGUtilsElementAxisFlags : uint8
{
	None = 0 UMETA(Hidden),
	X = 1 << 0,
	Y = 1 << 1,
	Z = 1 << 2
};
ENUM_CLASS_FLAGS(EPCGUtilsElementAxisFlags);

/** Where the transform is centred: the point rotation and scale act about. Blender's Pivot Point menu, plus the plugin's spaces. */
UENUM()
enum class EPCGUtilsDynMeshTransformPivot : uint8
{
	/** The average position of the selected vertices (Blender's Median Point). */
	SelectionMedian UMETA(DisplayName="Median Point"),
	/** A point in the selection's bounding box, measured along the Orientation axes; Pivot Anchor 0.5 is its centre (Blender's Bounding Box Center). */
	SelectionBounds UMETA(DisplayName="Selection Bounds"),
	/** Each connected island of the selection about its own point in its own bounds (Pivot Anchor), so islands scale and turn in place (Blender's Individual Origins). */
	IndividualOrigins UMETA(DisplayName="Individual Origins"),
	/** A point in the whole mesh's bounding box, measured along the Orientation axes (Pivot Anchor). With Actor Local orientation and anchor 0.5 this is DynMesh | Transform's DynMesh Local pivot. */
	MeshBounds UMETA(DisplayName="DynMesh Bounds"),
	/** The origin of the mesh's own coordinates, which for DynMesh data is the target actor's origin (Actor Local). */
	ActorOrigin UMETA(DisplayName="Actor Local Origin"),
	/** The world origin, found through the target actor's transform. */
	WorldOrigin UMETA(DisplayName="World Origin"),
	/**
	 * The origin of the Builder's own frame (Builder Local), as Mirror and Array use it. Realised DynMesh data has no
	 * Builder frame, so there it falls back to the mesh's bounds centre (DynMesh Local), as DynMesh | Transform does.
	 */
	BuilderOrigin UMETA(DisplayName="Builder Local Origin")
};

/** Which way the transform's X, Y and Z point. Blender's Transform Orientation menu, in the plugin's space terms. */
UENUM()
enum class EPCGUtilsDynMeshTransformOrientation : uint8
{
	/** The mesh's own axes, which for DynMesh data are the target actor's axes (Blender's Global for a mesh at the origin). */
	ActorLocal UMETA(DisplayName="Actor Local"),
	/** World axes, found through the target actor's transform (Blender's Global). */
	World UMETA(DisplayName="World"),
	/**
	 * The Builder's own frame (Builder Local), as Mirror and Array use it, so the transform turns with the seed. Realised
	 * DynMesh data has no Builder frame, so there it falls back to Actor Local axes, as DynMesh | Transform does.
	 */
	BuilderLocal UMETA(DisplayName="Builder Local"),
	/**
	 * Z is the average normal of the whole selection (area-weighted face normals; vertex normals for edge and vertex
	 * selections). X follows Tangent Reference so the sideways direction is stable. Blender's Normal.
	 */
	Normal UMETA(DisplayName="Normal"),
	/** As Normal, but per connected island of the selection: each island gets its own normal frame (Blender's Local / Individual). */
	IndividualNormals UMETA(DisplayName="Individual Normals")
};

/** Which way X points in a Normal frame: the reference direction flattened onto the plane at right angles to the normal. */
UENUM()
enum class EPCGUtilsDynMeshTangentReference : uint8
{
	/** Mesh +Z. On a face that already faces up or down, falls back to Forward. */
	Up,
	/** Mesh +X. Where the normal is along X, falls back to mesh +Y. */
	Forward,
	/** Outward: from the whole mesh's bounds centre towards the island's (or selection's) centre. A ring of faces round a coin gets X pointing out from the middle on every face. Falls back to Up where that is degenerate. */
	Radial
};

/**
 * An inline transform: offset, rotation and scale, each with its own axis flags, applied about a Pivot along an
 * Orientation. Off by default, and an enabled transform that changes nothing costs nothing.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshInlineTransform
{
	GENERATED_BODY()

	FPCGUtilsDynMeshInlineTransform();

	/** Apply this transform. Off (default): nothing below is used and nothing is computed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform")
	bool bEnabled = false;

	/** Movement along the Orientation axes, in mesh units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled"))
	FVector Offset = FVector::ZeroVector;

	/** The Orientation axes Offset applies along (Blender's axis constraint). All three by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled", Bitmask, BitmaskEnum="/Script/PCGKitchenDynMesh.EPCGUtilsElementAxisFlags"))
	int32 OffsetAxes = 7;

	/** Rotation about the pivot: Roll about X, Pitch about Y, Yaw about Z of the Orientation frame (applied after Scale). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled"))
	FRotator Rotation = FRotator::ZeroRotator;

	/** The Orientation axes Rotation turns about: X keeps Roll, Y keeps Pitch, Z keeps Yaw. All three by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled", Bitmask, BitmaskEnum="/Script/PCGKitchenDynMesh.EPCGUtilsElementAxisFlags"))
	int32 RotationAxes = 7;

	/** Scale about the pivot along the Orientation axes. 1 leaves an axis as it is; negative mirrors it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled"))
	FVector Scale = FVector::OneVector;

	/** The Orientation axes Scale applies along. Scale on an axis that is off is 1. All three by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled", Bitmask, BitmaskEnum="/Script/PCGKitchenDynMesh.EPCGUtilsElementAxisFlags"))
	int32 ScaleAxes = 7;

	/** Where rotation and scale are centred. Median Point by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled"))
	EPCGUtilsDynMeshTransformPivot Pivot = EPCGUtilsDynMeshTransformPivot::SelectionMedian;

	/**
	 * For Selection Bounds, Individual Origins and DynMesh Bounds: where in the box the pivot sits, per Orientation axis, 0
	 * at the minimum and 1 at the maximum. 0.5 on every axis (default) is the centre; (0.5, 0.5, 0) is the middle of the
	 * bottom. Values outside 0..1 place the pivot outside the box.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled && (Pivot == EPCGUtilsDynMeshTransformPivot::SelectionBounds || Pivot == EPCGUtilsDynMeshTransformPivot::IndividualOrigins || Pivot == EPCGUtilsDynMeshTransformPivot::MeshBounds)", EditConditionHides))
	FVector PivotAnchor = FVector(0.5);

	/** Which way X, Y and Z point for Offset, Rotation, Scale, the axis flags and the bounds the anchor is measured in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled"))
	EPCGUtilsDynMeshTransformOrientation Orientation = EPCGUtilsDynMeshTransformOrientation::ActorLocal;

	/** Normal orientations: which way X (sideways) points. Up (default), Forward, or Radial (outward from the mesh centre). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Transform", meta=(EditCondition="bEnabled && (Orientation == EPCGUtilsDynMeshTransformOrientation::Normal || Orientation == EPCGUtilsDynMeshTransformOrientation::IndividualNormals)", EditConditionHides))
	EPCGUtilsDynMeshTangentReference TangentReference = EPCGUtilsDynMeshTangentReference::Up;

	/** Offset with the axis flags applied (an axis that is off is 0). */
	FVector GetMaskedOffset() const;
	/** Rotation with the axis flags applied (X Roll, Y Pitch, Z Yaw). */
	FRotator GetMaskedRotation() const;
	/** Scale with the axis flags applied (an axis that is off is 1). */
	FVector GetMaskedScale() const;

	/** The local transform at Strength: offset and rotation angles times Strength, scale 1 + (Scale - 1) * Strength. */
	FTransform MakeLocalTransform(double Strength = 1.0) const;

	/** Disabled, or enabled with a masked transform that changes nothing. */
	bool IsIdentity() const;

	/** Every field, for cache identities built by hand (reflection covers it on node settings). */
	void AddToCrc(FArchive& Ar) const;
};

/** The frames an inline transform may need besides the mesh: captured by the caller from its invocation. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformFrames
{
	/** Mesh coordinates to world (the target actor's transform). Identity without an actor. Used by World pivot and orientation. */
	FTransform ActorTransform = FTransform::Identity;
	/** The Builder frame of the content (deferred mode only). Used by Builder Local pivot and orientation. */
	bool bHasBuilderFrame = false;
	FTransform BuilderFrame = FTransform::Identity;
};

/** What an inline transform moves: vertices, plus the faces when the selection is faces (for normals and islands). */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformTarget
{
	TArray<int32> Vertices;
	/** The selected faces for a face selection; empty for edge and vertex selections. */
	TArray<int32> Triangles;
};

/** One group of a transform target and the frame its transform is applied in: Orientation's axes at the group's Pivot. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformGroup
{
	/** The group's vertices: the whole target, or one connected island of it. */
	TArray<int32> Vertices;
	/** Maps the frame's coordinates into mesh coordinates: a vertex v becomes Frame(T(Frame^-1(v))). */
	FTransform Frame = FTransform::Identity;
};

namespace PCGUtilsDynMeshInlineTransforms
{
	/** A target that is the whole mesh: every vertex and every triangle. */
	PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformTarget TargetFromWholeMesh(const UE::Geometry::FDynamicMesh3& Mesh);

	/**
	 * The one place Pivot and Orientation are resolved. Splits the target into groups (each connected island for Individual
	 * Origins or Individual Normals, else the whole target) and gives each its frame, read from the mesh as it is now. Only
	 * Transform's Pivot, Pivot Anchor, Orientation and Tangent Reference are read; its values, axis flags and Enabled are
	 * not. Apply uses this, and so does DynMesh | Transform, which applies its own values in the frames. OutNote as in Apply.
	 */
	PCGKITCHENDYNMESH_API void ResolveGroups(const UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target,
		const FPCGUtilsDynMeshInlineTransform& Transform, const FPCGUtilsDynMeshTransformFrames& Frames,
		TArray<FPCGUtilsDynMeshTransformGroup>& OutGroups, FString* OutNote = nullptr);

	/**
	 * A target from a mesh selection by the existing rules: a face selection moves the faces' corners (and gives its faces
	 * for normals and islands), an edge selection its edges' ends, a vertex selection its vertices.
	 */
	PCGKITCHENDYNMESH_API FPCGUtilsDynMeshTransformTarget TargetFromSelection(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FGeometrySelection& Selection);

	/**
	 * Transforms the target's vertices in place: for each group (each connected island for Individual Origins or
	 * Individual Normals, else the whole target) the frame F is built from Orientation and Pivot, and each vertex v becomes
	 * F(T(F^-1(v))), T being MakeLocalTransform(Strength). Exact for non-uniform scale in a turned frame (no FTransform
	 * composition). Afterwards the normals of every triangle touching a moved vertex are recomputed, as DynMesh |
	 * Transform does for a partial transform; tangents are not touched. Does nothing when disabled, identity, Strength 0 or
	 * the target is empty. Returns the number of vertices moved. OutNote, if given, receives a short note when a Normal
	 * frame had no usable normal and fell back to Actor Local axes.
	 */
	PCGKITCHENDYNMESH_API int32 Apply(UE::Geometry::FDynamicMesh3& Mesh, const FPCGUtilsDynMeshTransformTarget& Target,
		const FPCGUtilsDynMeshInlineTransform& Transform, const FPCGUtilsDynMeshTransformFrames& Frames, double Strength = 1.0,
		FString* OutNote = nullptr);
}
