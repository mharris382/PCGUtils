// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/Function.h"

namespace UE::Geometry { class FDynamicMesh3; }
struct FPCGSplineStruct;

/**
 * The one Array implementation for meshes (2026-12-18). DynMesh | Array and the Array modifier both work out where the
 * copies go and hand the list here; nothing else in the plugin appends array copies to a mesh.
 *
 * Everything in this file works on plain values and an FDynamicMesh3: no UObject, no PCG context, no game thread. It
 * may run on a worker thread for several meshes at once.
 */

/** What happens to the mesh besides where the copies go. */
struct FPCGUtilsDynMeshArrayOptions
{
	/**
	 * True: the mesh stays as copy 0 and the copies are added to it. False: the mesh is replaced by the copies (point,
	 * spline and fit-in-bounds placements, where the source's own position is not one of the places).
	 */
	bool bKeepOriginal = true;

	/** Weld open edges of the result that lie within MergeDistance of each other, so touching copies become one shell. */
	bool bMerge = false;

	/** Merge only: how close two open edges' vertices must be to weld, in the mesh's units. Negative values are read as 0. */
	double MergeDistance = 1.0;

	/**
	 * When not None: a PolyGroup layer of this name holds each triangle's copy number (the first copy is 0). The layer
	 * is added when the mesh has none of that name; an existing one is overwritten for every triangle.
	 */
	FName CopyIndexLayerName = NAME_None;
};

/** Where copies go when as many as fit are placed in an oriented box (DynMesh | Array's Fit Bounds mode). */
struct FPCGUtilsDynMeshArrayFitBounds
{
	enum class EResult : uint8
	{
		Ok,
		/** The source is larger than the box on FailedAxis (SourceSize against TargetSize). */
		SourceTooLarge,
		/** The step is zero. */
		ZeroStep,
		/** No axis of the step moves the copies, so no count can be found. */
		NoMovingAxis
	};

	EResult Result = EResult::Ok;
	int32 FailedAxis = INDEX_NONE;
	double SourceSize = 0.0;
	double TargetSize = 0.0;

	/** Number of copies that fit, the first one included. */
	int32 CopyCount = 0;
	/** Translation of the first copy and the step between copies, both along the box's axes. */
	FVector Start = FVector::ZeroVector;
	FVector Step = FVector::ZeroVector;
};

namespace PCGUtilsDynMeshArrayOp
{
	/** A step shorter than this cannot be fitted into a length: the count would be meaningless. */
	constexpr double ShortestFitStep = UE_KINDA_SMALL_NUMBER;
	/** Slack, as a fraction of one step, so a Length that is a whole number of steps keeps its last copy. */
	constexpr double FitSlackSteps = 1.0e-4;

	//~ Where the copies go. Pure maths, shared by meshes, points and paths.

	/** The unit vector of axis 0 (X), 1 (Y) or anything else (Z). */
	PCGKITCHENDYNMESHCORE_API FVector AxisVector(int32 Axis);

	/** Scale, then rotate (row-vector convention: a point times the matrix). */
	PCGKITCHENDYNMESHCORE_API FMatrix RotationScaleMatrix(const FRotator& Rotation, const FVector& Scale);

	/**
	 * Fit Length: the original plus one copy for every whole step that fits inside Length. bOutStepTooShort is set, and
	 * 1 returned, when the step is shorter than ShortestFitStep.
	 */
	PCGKITCHENDYNMESHCORE_API int32 FitLengthCount(double Length, const FVector& StepTranslation, bool& bOutStepTooShort);

	/** A line: the pure rotation/scale part of copy CopyIndex (Rotation Step and Scale Step compounded), and its translation, kept apart. */
	PCGKITCHENDYNMESHCORE_API void LineCopyParts(int32 CopyIndex, const FVector& StepTranslation, const FRotator& RotationStep,
		const FVector& ScaleStep, FMatrix& OutRotationScale, FVector& OutTranslation);

	/** A line: NumCopies matrices, copy 0 first (identity). Rotation and scale are about the origin and never turn the line. */
	PCGKITCHENDYNMESHCORE_API void MakeLineMatrices(int32 NumCopies, const FVector& StepTranslation, const FRotator& RotationStep,
		const FVector& ScaleStep, TArray<FMatrix>& OutMatrices);

	/** One step applied again for every copy: NumCopies matrices, copy 0 first (identity), copy k = copy k - 1 times OneStep. */
	PCGKITCHENDYNMESHCORE_API void MakeRepeatedStepMatrices(int32 NumCopies, const FMatrix& OneStep, TArray<FMatrix>& OutMatrices);

	/**
	 * A circle: NumCopies matrices, copy 0 first (identity), each turned about Axis through Center. At 360 degrees or
	 * more the copies divide the ring evenly with no duplicate at the seam; less spreads them from the original to the
	 * last copy inclusive.
	 */
	PCGKITCHENDYNMESHCORE_API void MakeCircleMatrices(int32 NumCopies, const FVector& Center, const FVector& Axis,
		double TotalAngleDegrees, TArray<FMatrix>& OutMatrices);

	/**
	 * A line on a mesh whose copies scale about their own bounds centre: copy CopyIndex's translation of that centre, for
	 * a source of the given bounds size, so that on every axis with a Relative Offset the copy's corner (Min for a positive
	 * offset, Max for a negative one) lands Relative Offset x the previous copy's size from the previous copy's corner.
	 * Equal to CopyIndex x StepTranslation when Scale Step is 1. Pass a zero RelativeOffset when it is not in use.
	 */
	PCGKITCHENDYNMESHCORE_API FVector LineMeshTranslation(int32 CopyIndex, const FVector& StepTranslation, const FVector& RelativeOffset,
		const FVector& ScaleStep, const FVector& BoundsSize);

	/** A translation along Frame's axes, as a transform in the coordinates Frame maps to. */
	PCGKITCHENDYNMESHCORE_API FTransform TranslationInFrame(const FVector& Translation, const FTransform& Frame);

	/** A matrix typed in Frame's coordinates, in the coordinates Frame maps to (scale kept, so a scaled frame shears as it should). */
	PCGKITCHENDYNMESHCORE_API FMatrix MatrixInFrame(const FMatrix& InFrame, const FTransform& Frame);

	/** Copies 1 .. Count - 1 of a plain stepped row (copy k is k x Step along Frame's axes), appended to OutTransforms. */
	PCGKITCHENDYNMESHCORE_API void MakeSteppedTransforms(int32 Count, const FVector& Step, const FTransform& Frame, TArray<FTransform>& OutTransforms);

	/**
	 * A world-space placement (a point, a spline frame) as a copy transform in the mesh's coordinates: the source, taken
	 * out of ArrayFrame (so the frame's origin is the pivot that lands on the placement), then put at the placement
	 * relative to the mesh's actor.
	 */
	PCGKITCHENDYNMESHCORE_API FTransform PlacementInMesh(const FTransform& WorldPlacement, const FTransform& ActorTransform, const FTransform& ArrayFrame);

	/** Number of regularly spaced copies along a spline of SplineLength: one at the start and one per whole Spacing. */
	PCGKITCHENDYNMESHCORE_API int32 SplineCopyCount(double SplineLength, double Spacing);

	/**
	 * World transforms of regularly spaced, tangent-oriented frames along Spline, appended to OutWorldTransforms.
	 * bFitSpacing redistributes them so the first and last land on the spline's ends. bUseSplineScale applies the
	 * spline's scale to the frames.
	 */
	PCGKITCHENDYNMESHCORE_API void MakeSplineWorldTransforms(const FPCGSplineStruct& Spline, double Spacing, bool bFitSpacing,
		bool bUseSplineScale, TArray<FTransform>& OutWorldTransforms);

	/**
	 * As many copies as fit in a box. SourceInBounds is the source's bounds along the box's axes, BoundsMin/BoundsMax the
	 * box, StepInBounds the step along those axes. An axis the step moves along starts at the box face the step leaves
	 * from; one it does not is centred. bFitPerfectly enlarges the step so the last copy touches the far face exactly.
	 */
	PCGKITCHENDYNMESHCORE_API FPCGUtilsDynMeshArrayFitBounds ComputeFitBounds(const FBox& SourceInBounds, const FVector& BoundsMin,
		const FVector& BoundsMax, const FVector& StepInBounds, bool bFitPerfectly);

	//~ The mesh.

	/**
	 * Makes sure Mesh has a PolyGroup layer called Name, adding it with 0 on every triangle when it has none. Changes no
	 * element ID. For a caller that arrays only a region: a region brings back only the layers the whole mesh already has.
	 */
	PCGKITCHENDYNMESHCORE_API void EnsureCopyIndexLayer(UE::Geometry::FDynamicMesh3& Mesh, FName Name);

	/**
	 * Appends one copy of Mesh per matrix (each maps a source position to the copy's, in the mesh's coordinates; row-vector
	 * convention). With Options.bKeepOriginal the mesh stays as copy 0 and the matrices are copies 1, 2, ...; without it
	 * the mesh is replaced, the matrices are copies 0, 1, ..., and an empty list leaves an empty mesh.
	 *
	 * Every copy keeps the source's overlays, material IDs, PolyGroups and weight layers. Normals are carried through
	 * the matrix (by its inverse transpose), so authored normals survive a turn or a scale; tangents are copied as they
	 * are. A mirroring matrix (negative determinant) has its triangles reversed so the copy still faces outward.
	 */
	PCGKITCHENDYNMESHCORE_API void AppendCopies(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<FMatrix> CopyMatrices,
		const FPCGUtilsDynMeshArrayOptions& Options);

	/**
	 * Appends NumAddedCopies copies, each made from the one before: Step(CopyIndex, Current) changes Current (which starts
	 * as a copy of Mesh and keeps its element IDs) into copy CopyIndex, for CopyIndex 1 .. NumAddedCopies, and the result
	 * is appended as it stands. For placements one matrix cannot express, such as a transform about each island's own
	 * pivot. Step owns the copy's normals and winding. Options as for AppendCopies; the original is always kept.
	 */
	PCGKITCHENDYNMESHCORE_API void AppendSteppedCopies(UE::Geometry::FDynamicMesh3& Mesh, int32 NumAddedCopies,
		TFunctionRef<void(int32 CopyIndex, UE::Geometry::FDynamicMesh3& Current)> Step, const FPCGUtilsDynMeshArrayOptions& Options);
}
