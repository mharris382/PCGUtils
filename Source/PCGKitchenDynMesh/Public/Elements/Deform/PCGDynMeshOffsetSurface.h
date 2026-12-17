// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Geometry/PCGUtilsDynMeshProperties.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshOffsetSurface.generated.h"

/**
 * Mesh directions, each sign of each axis on its own (a bitmask). The same flag names and bit values as the voxel
 * module's EPCGVoxelDirections, declared here because PCGUtilsDynMesh does not depend on PCGUtilsVoxel.
 */
UENUM(meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EPCGUtilsDynMeshOffsetDirections : uint8
{
	None = 0 UMETA(Hidden),
	PosX = 1 << 0 UMETA(DisplayName="+X"),
	NegX = 1 << 1 UMETA(DisplayName="-X"),
	PosY = 1 << 2 UMETA(DisplayName="+Y"),
	NegY = 1 << 3 UMETA(DisplayName="-Y"),
	PosZ = 1 << 4 UMETA(DisplayName="+Z"),
	NegZ = 1 << 5 UMETA(DisplayName="-Z"),
	All = PosX | NegX | PosY | NegY | PosZ | NegZ UMETA(Hidden),
};
ENUM_CLASS_FLAGS(EPCGUtilsDynMeshOffsetDirections);

/** Which way each vertex moves. */
UENUM()
enum class EPCGUtilsDynMeshOffsetMode : uint8
{
	/**
	 * A shell offset: each vertex moves along the angle-weighted average of the faces around it, lengthened so every
	 * one of those faces ends up Amount away and parallel to where it was. A box grown by 10 is a box 20 bigger with
	 * square corners (its corners move 10 on each axis, 17.3 in all). Capped by Max Corner Stretch.
	 */
	ParallelFaces UMETA(DisplayName="Parallel Faces"),
	/**
	 * Each vertex moves Amount along its vertex normal (the angle-weighted average of the faces around it, unit
	 * length). Corners round off: a box grown this way is smaller than with Parallel Faces, and its faces tilt.
	 */
	VertexNormals UMETA(DisplayName="Vertex Normals"),
};

/** Which faces the offset moves, on a mesh that came from a fracture. */
UENUM()
enum class EPCGUtilsDynMeshOffsetSurfaceFaces : uint8
{
	/** Every face. */
	All UMETA(DisplayName="All"),
	/** Only faces of the surface the source had before it was fractured (1 in the Internal Faces Layer). */
	OriginalSurface UMETA(DisplayName="Original Surface"),
	/** Only faces a fracture made (2 in the Internal Faces Layer). */
	CutFaces UMETA(DisplayName="Cut Faces"),
};

/** What happens to the faces next to the moved ones. */
UENUM()
enum class EPCGUtilsDynMeshOffsetUnmovedFaces : uint8
{
	/**
	 * The rim of the moved faces moves by every face around it, so it goes outwards as well as up and the faces next to
	 * it tilt. Growing the front of a brick makes the front wider.
	 */
	Follow UMETA(DisplayName="Follow"),
	/**
	 * The rim slides along the faces that are not moved until the moved faces are Amount away, so those faces only get
	 * longer or shorter. Growing the front of a brick leaves its width alone, and neighbouring bricks still meet.
	 */
	KeepTheirPlanes UMETA(DisplayName="Keep Their Planes"),
};

/**
 * Offsets the surface of a DynMesh: every vertex moves along its outward normal, so a positive Amount grows the mesh
 * and a negative one shrinks it. The mesh counterpart of Voxel | Offset Surface, with the same Directions and Amount
 * Scale. Topology, UVs, colors, materials and PolyGroups are kept; only vertex positions (and normals) change.
 * With a DynMesh Selection or a Selector, only the selected vertices move; their direction still comes from every
 * face around them, selected or not, unless Unmoved Faces is Keep Their Planes.
 *
 * Also takes a Geometry Collection, and then runs on each piece: see Docs/PCGUtilsDynMesh/PieceInputs.md.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh mesh selection selector offset surface grow shrink inset outset shell thicken thin fatten erode dilate normal normals push Geometry Collection GC piece pieces bones fracture brick bricks wall rock"))
class PCGKITCHENDYNMESH_API UPCGDynMeshOffsetSurfaceSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshOffsetSurfaceSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshOffsetSurface"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;

	// One class, two palette entries: the whole surface, and only the original surface of fractured pieces.
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** Only vertices move, so a GC's pieces stay closed. */
	virtual bool AcceptsPieceInputs() const override { return true; }

	/**
	 * How far the surface moves, in mesh units (times Amount Scale). Positive grows along the outward normals,
	 * negative shrinks. A shrink larger than the mesh's local thickness turns that part inside out; the node then warns.
	 *
	 * On a GC, @Data mode reads each piece's own value: the bone's attribute, or else the collection's @Data.
	 * @Data mode reads one value per input from the input's @Data domain: a number (Integer32, Integer64, Float or
	 * Double; default attribute 'OffsetAmount'). The attribute is required on every input: an input without it, or
	 * with a non-numeric value, fails with an error and is skipped; the constant is never a fallback. Builder inputs
	 * are refused in @Data mode, because a Builder has no @Data until it is realized.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandDouble Amount;

	/**
	 * Which faces move, by the side they face (default all six), in the mesh's own coordinate space (DynMesh data is
	 * target-actor-local by convention, so these are the actor's axes, not world axes). Each sign of an axis is its own
	 * flag. A vertex keeps the part of its offset along an axis only when the direction its surface faces on that axis
	 * is on: +Z alone raises the top of a box (or lowers it, with a negative Amount) and leaves the sides and bottom
	 * where they are; the four sideways directions offset sideways only. None leaves every vertex as it is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, Bitmask, BitmaskEnum="/Script/PCGKitchenDynMesh.EPCGUtilsDynMeshOffsetDirections"))
	int32 Directions = static_cast<int32>(EPCGUtilsDynMeshOffsetDirections::All);

	/**
	 * Multiplies the offset per axis of the mesh's own coordinate space: (1, 1, 0) leaves every vertex's height alone,
	 * (1, 1, 2) moves tops and bottoms twice as far as the sides, (0, 0, 0) leaves the mesh alone, and a negative axis
	 * flips the offset along that axis (the mesh can grow sideways and shrink vertically). Default constant (1, 1, 1).
	 *
	 * @Data mode reads one value per input from the input's @Data domain: a Vector, or a number used on all three axes
	 * (default attribute 'AmountScale'). Required on every input in that mode; the constant is never a fallback. Builder inputs are
	 * refused in @Data mode.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandVector AmountScale;

	/** Parallel Faces (default) keeps faces parallel and corners square, like the voxel node's box offset; Vertex Normals moves each vertex along its normal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshOffsetMode Mode = EPCGUtilsDynMeshOffsetMode::ParallelFaces;

	/**
	 * Which faces move, on a mesh made of fractured pieces: all of them, only the surface the source had before it was
	 * fractured, or only the faces the fracture made. A GC's pieces always know which is which; a DynMesh does when it
	 * comes from GC | To DynMesh with Tag Internal Faces on. Together with a Selection or Selector, only faces that both
	 * choose move.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshOffsetSurfaceFaces Surface = EPCGUtilsDynMeshOffsetSurfaceFaces::All;

	/**
	 * Surface is not All: the PolyGroup layer (an integer per triangle) that says which faces a fracture made: 1 original
	 * surface, 2 cut face. Required on every input then; an input without it is an error. The default is the layer GC
	 * pieces and GC | To DynMesh write.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Surface != EPCGUtilsDynMeshOffsetSurfaceFaces::All", EditConditionHides))
	FName InternalFacesLayerName = TEXT("GeometryCollectionInternalFaces");

	/**
	 * Parallel Faces, when only some faces move (Surface, a Selection or a Selector): what happens to the faces next to
	 * them. Follow lets the rim move with the direction of every face around it, so those faces tilt. Keep Their Planes
	 * slides the rim along them, so they only get longer or shorter: use it for bricks, and for pieces that must still
	 * meet their neighbours. It is also exact where uneven faces meet, so irregular pieces keep flat, parallel faces.
	 *
	 * With Keep Their Planes a triangle or PolyGroup selection says which faces move; a vertex or edge selection moves the
	 * faces whose corners are all selected. Where an unmoved face lies in the same plane as a moved one, their shared
	 * vertices stay.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGUtilsDynMeshOffsetMode::ParallelFaces", EditConditionHides))
	EPCGUtilsDynMeshOffsetUnmovedFaces UnmovedFaces = EPCGUtilsDynMeshOffsetUnmovedFaces::Follow;

	/**
	 * Keep Their Planes: unmoved faces around a vertex whose directions are closer than this count as one plane, so the
	 * small bumps of a noisy cut do not pin the rim in place. Must be above 0 and below 90.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="0.1", ClampMax="89.0", Units="deg",
			EditCondition="Mode == EPCGUtilsDynMeshOffsetMode::ParallelFaces && UnmovedFaces == EPCGUtilsDynMeshOffsetUnmovedFaces::KeepTheirPlanes", EditConditionHides))
	double PlaneTolerance = 15.0;

	/**
	 * Parallel Faces: how far a vertex may be pushed, as a multiple of Amount, to keep the faces around it parallel.
	 * Where faces meet at a sharp angle the exact push grows without limit (a box corner needs 1.73, a 150 degree fold
	 * almost 4), so it is capped here; past the cap those faces end up nearer than Amount. Must be 1 or more.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="1.0", EditCondition="Mode == EPCGUtilsDynMeshOffsetMode::ParallelFaces", EditConditionHides))
	double MaxCornerStretch = 4.0;

	/**
	 * Treat vertices at the same position as one: they get one offset, worked out from all the faces around any of
	 * them, so a mesh with split vertices along its hard edges (a box with flat-shaded faces, say) does not tear open.
	 * With a selection, a coincident group moves when any of its vertices is selected. Off: each vertex uses only its
	 * own faces, and split vertices separate.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bTreatCoincidentAsOne = true;

	/** Vertices closer than this (mesh units) count as coincident. Must be 0 or more; 0 means exactly the same position. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="0.0", EditCondition="bTreatCoincidentAsOne", EditConditionHides))
	double CoincidentTolerance = 0.001;

	/**
	 * Recompute the normals of the triangles around moved vertices afterwards (the normal overlay, keeping its hard
	 * edges, and per-vertex normals if the mesh has them). Off leaves the stored normals as they were.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bRecomputeNormals = true;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext* InContext) const override;

	/** Only vertices move, so a Builder's active selection survives; a Builder has no @Data, so only with constants. */
	virtual bool SupportsDeferredBuilderProcessing() const override { return Amount.IsConstant() && AmountScale.IsConstant(); }
	virtual FText GetBuilderInputRejectionReason() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGDynMeshOffsetSurfaceElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};

/** Moves vertices along their (shell-adjusted) normals; captured from the settings while the node executes. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshOffsetSurfaceOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	FPCGUtilsInputShorthandDouble Amount;
	FPCGUtilsInputShorthandVector AmountScale;
	int32 Directions = static_cast<int32>(EPCGUtilsDynMeshOffsetDirections::All);
	EPCGUtilsDynMeshOffsetMode Mode = EPCGUtilsDynMeshOffsetMode::ParallelFaces;
	EPCGUtilsDynMeshOffsetSurfaceFaces Surface = EPCGUtilsDynMeshOffsetSurfaceFaces::All;
	FName InternalFacesLayerName;
	EPCGUtilsDynMeshOffsetUnmovedFaces UnmovedFaces = EPCGUtilsDynMeshOffsetUnmovedFaces::Follow;
	double PlaneTolerance = 15.0;
	double MaxCornerStretch = 4.0;
	bool bTreatCoincidentAsOne = true;
	double CoincidentTolerance = 0.001;
	bool bRecomputeNormals = true;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;

	/** The faces that turned inside out, over every piece of the input. */
	virtual void LogIslandReport(const FPCGUtilsDynMeshProcessInvocation& Invocation, const FPCGUtilsDynMeshIslandReport& Report) const override;
};
