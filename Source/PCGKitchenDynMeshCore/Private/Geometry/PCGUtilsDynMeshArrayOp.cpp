// Copyright Max Harris

#include "Geometry/PCGUtilsDynMeshArrayOp.h"

#include "Components/SplineComponent.h"
#include "Data/PCGSplineStruct.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshIndexMappings.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "DynamicMeshEditor.h"
#include "IndexTypes.h"

namespace PCGUtilsDynMeshArrayOp
{
	namespace Private
	{
		using namespace UE::Geometry;

		constexpr double FitBoundsTolerance = UE_DOUBLE_KINDA_SMALL_NUMBER;

		/** Makes Mesh ready to take copies of Source: emptied when the original is not kept, and carrying Source's attributes. */
		void PrepareTarget(FDynamicMesh3& Mesh, const FDynamicMesh3& Source, bool bKeepOriginal)
		{
			if (!bKeepOriginal)
			{
				// What UDynamicMesh::Reset leaves: an empty mesh with triangle groups, attributes and material IDs.
				Mesh.Clear();
				Mesh.EnableTriangleGroups();
				Mesh.EnableAttributes();
				Mesh.Attributes()->EnableMaterialID();
			}
			// As Geometry Script's AppendMeshTransformed does (Enable All Matching): nothing the source carries is dropped.
			Mesh.EnableMatchingAttributes(Source, false, false);
		}

		/** Appends Copy to Mesh, through Matrix when given. Returns the appended triangle ID range [first, end). */
		FIndex2i AppendOne(FDynamicMesh3& Mesh, FDynamicMeshEditor& Editor, const FDynamicMesh3& Copy, const FMatrix* Matrix)
		{
			const int32 FirstTriangle = Mesh.MaxTriangleID();
			FMeshIndexMappings Mappings;
			if (!Matrix)
			{
				Editor.AppendMesh(&Copy, Mappings);
			}
			else
			{
				const FMatrix Position = *Matrix;
				const double Determinant = Position.RotDeterminant();
				// A normal goes through the inverse transpose. The cofactor matrix is that times the determinant, so only
				// the determinant's sign is needed, and a flattening matrix (determinant 0) still gives the flat side's normal.
				const FMatrix Cofactor = Position.TransposeAdjoint();
				const double Sign = Determinant < 0.0 ? -1.0 : 1.0;
				Editor.AppendMesh(&Copy, Mappings,
					[Position](int, const FVector3d& Point) { return FVector3d(Position.TransformPosition(FVector(Point))); },
					[Cofactor, Sign](int, const FVector3d& Normal)
					{
						const FVector Carried(Cofactor.TransformVector(FVector(Normal)));
						return FVector3d((Carried * Sign).GetSafeNormal());
					},
					Determinant < 0.0);
			}
			return FIndex2i(FirstTriangle, Mesh.MaxTriangleID());
		}

		FDynamicMeshPolygroupAttribute* FindOrAddLayer(FDynamicMesh3& Mesh, FName Name)
		{
			if (!Mesh.HasAttributes())
			{
				Mesh.EnableAttributes();
			}
			FDynamicMeshAttributeSet* Attributes = Mesh.Attributes();
			for (int32 Index = 0; Index < Attributes->NumPolygroupLayers(); ++Index)
			{
				if (Attributes->GetPolygroupLayer(Index)->GetName() == Name)
				{
					return Attributes->GetPolygroupLayer(Index);
				}
			}
			const int32 Index = Attributes->NumPolygroupLayers();
			Attributes->SetNumPolygroupLayers(Index + 1);
			FDynamicMeshPolygroupAttribute* Layer = Attributes->GetPolygroupLayer(Index);
			Layer->SetName(Name);
			for (const int32 TriangleID : Mesh.TriangleIndicesItr())
			{
				Layer->SetValue(TriangleID, 0);
			}
			return Layer;
		}

		/** CopyRanges[k] is copy k's triangle ID range [first, end). */
		void Finish(FDynamicMesh3& Mesh, TConstArrayView<FIndex2i> CopyRanges, const FPCGUtilsDynMeshArrayOptions& Options)
		{
			if (!Options.CopyIndexLayerName.IsNone())
			{
				FDynamicMeshPolygroupAttribute* Layer = FindOrAddLayer(Mesh, Options.CopyIndexLayerName);
				for (int32 Copy = 0; Copy < CopyRanges.Num(); ++Copy)
				{
					for (int32 TriangleID = CopyRanges[Copy].A; TriangleID < CopyRanges[Copy].B; ++TriangleID)
					{
						if (Mesh.IsTriangle(TriangleID))
						{
							Layer->SetValue(TriangleID, Copy);
						}
					}
				}
			}
			if (Options.bMerge)
			{
				// Welding joins edges and vertices; triangle IDs, and so the copy index layer, are unchanged.
				FMergeCoincidentMeshEdges Merger(&Mesh);
				Merger.MergeVertexTolerance = FMath::Max(Options.MergeDistance, 0.0);
				Merger.MergeSearchTolerance = 2.0 * Merger.MergeVertexTolerance;
				Merger.Apply();
			}
		}
	}

	FVector AxisVector(int32 Axis)
	{
		return Axis == 0 ? FVector::XAxisVector : (Axis == 1 ? FVector::YAxisVector : FVector::ZAxisVector);
	}

	FMatrix RotationScaleMatrix(const FRotator& Rotation, const FVector& Scale)
	{
		// Row-vector convention: scale first, then rotate.
		return FScaleMatrix(Scale) * FRotationMatrix(Rotation);
	}

	int32 FitLengthCount(double Length, const FVector& StepTranslation, bool& bOutStepTooShort)
	{
		// Copies sit one step apart, so the spacing is how far a single step moves the copy's origin.
		const double Distance = StepTranslation.Size();
		bOutStepTooShort = Distance <= ShortestFitStep;
		if (bOutStepTooShort)
		{
			return 1;
		}
		// The original, plus one copy for every whole step that fits inside Length.
		const int32 WholeSteps = FMath::FloorToInt32(Length / Distance + FitSlackSteps);
		return FMath::Max(WholeSteps, 0) + 1;
	}

	void LineCopyParts(int32 CopyIndex, const FVector& StepTranslation, const FRotator& RotationStep, const FVector& ScaleStep,
		FMatrix& OutRotationScale, FVector& OutTranslation)
	{
		const FMatrix OneStep = RotationScaleMatrix(RotationStep, ScaleStep);
		OutRotationScale = FMatrix::Identity;
		for (int32 Index = 0; Index < CopyIndex; ++Index)
		{
			OutRotationScale = OutRotationScale * OneStep;
		}
		OutTranslation = StepTranslation * static_cast<double>(CopyIndex);
	}

	void MakeLineMatrices(int32 NumCopies, const FVector& StepTranslation, const FRotator& RotationStep, const FVector& ScaleStep,
		TArray<FMatrix>& OutMatrices)
	{
		OutMatrices.Reserve(OutMatrices.Num() + FMath::Max(NumCopies, 0));
		for (int32 Copy = 0; Copy < NumCopies; ++Copy)
		{
			FMatrix RotationScale;
			FVector Translation;
			LineCopyParts(Copy, StepTranslation, RotationStep, ScaleStep, RotationScale, Translation);
			OutMatrices.Add(RotationScale * FTranslationMatrix(Translation));
		}
	}

	void MakeRepeatedStepMatrices(int32 NumCopies, const FMatrix& OneStep, TArray<FMatrix>& OutMatrices)
	{
		OutMatrices.Reserve(OutMatrices.Num() + FMath::Max(NumCopies, 0));
		FMatrix Current = FMatrix::Identity;
		for (int32 Copy = 0; Copy < NumCopies; ++Copy)
		{
			if (Copy > 0)
			{
				Current = Current * OneStep;
			}
			OutMatrices.Add(Current);
		}
	}

	void MakeCircleMatrices(int32 NumCopies, const FVector& Center, const FVector& Axis, double TotalAngleDegrees, TArray<FMatrix>& OutMatrices)
	{
		const bool bFullRing = FMath::Abs(TotalAngleDegrees) >= 360.0 - UE_KINDA_SMALL_NUMBER;
		const int32 Divisions = bFullRing ? FMath::Max(NumCopies, 1) : FMath::Max(NumCopies - 1, 1);
		const double StepRadians = FMath::DegreesToRadians(TotalAngleDegrees) / static_cast<double>(Divisions);
		OutMatrices.Reserve(OutMatrices.Num() + FMath::Max(NumCopies, 0));
		for (int32 Copy = 0; Copy < NumCopies; ++Copy)
		{
			const FQuat Rotation(Axis, StepRadians * Copy);
			OutMatrices.Add(FTranslationMatrix(-Center) * FQuatRotationMatrix(Rotation) * FTranslationMatrix(Center));
		}
	}

	FVector LineMeshTranslation(int32 CopyIndex, const FVector& StepTranslation, const FVector& RelativeOffset, const FVector& ScaleStep,
		const FVector& BoundsSize)
	{
		FVector Translation = StepTranslation * static_cast<double>(CopyIndex);
		if (CopyIndex <= 0)
		{
			return Translation;
		}
		// Each copy scales about its own centre, so its size on an axis is |Scale Step|^c of the source's. For the corners
		// to step by Relative Offset x the previous copy's size, the centre moves by the sum of the earlier sizes plus half
		// the size the copy lost (or gained).
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Relative = RelativeOffset[Axis];
			const double Scale = FMath::Abs(ScaleStep[Axis]);
			if (Relative == 0.0 || FMath::IsNearlyEqual(Scale, 1.0, UE_DOUBLE_SMALL_NUMBER))
			{
				continue;
			}
			double SumOfSizes = 0.0;
			double Power = 1.0;
			for (int32 Index = 0; Index < CopyIndex; ++Index)
			{
				SumOfSizes += Power;
				Power *= Scale;
			}
			const double Size = BoundsSize[Axis];
			Translation[Axis] += Relative * Size * (SumOfSizes - CopyIndex) + (Relative > 0.0 ? 0.5 : -0.5) * Size * (Power - 1.0);
		}
		return Translation;
	}

	FTransform TranslationInFrame(const FVector& Translation, const FTransform& Frame)
	{
		return Frame.Inverse() * FTransform(Translation) * Frame;
	}

	FMatrix MatrixInFrame(const FMatrix& InFrame, const FTransform& Frame)
	{
		return Frame.ToInverseMatrixWithScale() * InFrame * Frame.ToMatrixWithScale();
	}

	void MakeSteppedTransforms(int32 Count, const FVector& Step, const FTransform& Frame, TArray<FTransform>& OutTransforms)
	{
		OutTransforms.Reserve(OutTransforms.Num() + FMath::Max(0, Count - 1));
		for (int32 CopyIndex = 1; CopyIndex < Count; ++CopyIndex)
		{
			OutTransforms.Add(TranslationInFrame(Step * CopyIndex, Frame));
		}
	}

	FTransform PlacementInMesh(const FTransform& WorldPlacement, const FTransform& ActorTransform, const FTransform& ArrayFrame)
	{
		return ArrayFrame.Inverse() * WorldPlacement.GetRelativeTransform(ActorTransform);
	}

	int32 SplineCopyCount(double SplineLength, double Spacing)
	{
		return FMath::FloorToInt32(SplineLength / Spacing) + 1;
	}

	void MakeSplineWorldTransforms(const FPCGSplineStruct& Spline, double Spacing, bool bFitSpacing, bool bUseSplineScale,
		TArray<FTransform>& OutWorldTransforms)
	{
		const double SplineLength = Spline.GetSplineLength();
		const int32 SampleCount = SplineCopyCount(SplineLength, Spacing);
		const double EffectiveSpacing = bFitSpacing && SampleCount > 1
			? SplineLength / static_cast<double>(SampleCount - 1)
			: Spacing;
		OutWorldTransforms.Reserve(OutWorldTransforms.Num() + FMath::Max(SampleCount, 0));
		for (int32 SampleIndex = 0; SampleIndex < SampleCount; ++SampleIndex)
		{
			const double Distance = FMath::Min(SplineLength, EffectiveSpacing * SampleIndex);
			const float InputKey = Spline.GetInputKeyAtDistanceAlongSpline(Distance);
			OutWorldTransforms.Add(Spline.GetTransformAtSplineInputKey(InputKey, ESplineCoordinateSpace::World, bUseSplineScale));
		}
	}

	FPCGUtilsDynMeshArrayFitBounds ComputeFitBounds(const FBox& SourceInBounds, const FVector& BoundsMin, const FVector& BoundsMax,
		const FVector& StepInBounds, bool bFitPerfectly)
	{
		using Private::FitBoundsTolerance;

		FPCGUtilsDynMeshArrayFitBounds Out;
		const FVector SourceSize = SourceInBounds.GetSize();
		const FVector TargetSize = BoundsMax - BoundsMin;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (SourceSize[Axis] > TargetSize[Axis] + FitBoundsTolerance)
			{
				Out.Result = FPCGUtilsDynMeshArrayFitBounds::EResult::SourceTooLarge;
				Out.FailedAxis = Axis;
				Out.SourceSize = SourceSize[Axis];
				Out.TargetSize = TargetSize[Axis];
				return Out;
			}
		}
		if (StepInBounds.IsNearlyZero())
		{
			Out.Result = FPCGUtilsDynMeshArrayFitBounds::EResult::ZeroStep;
			return Out;
		}

		double MaxIntervals = TNumericLimits<double>::Max();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Available = FMath::Max(0.0, TargetSize[Axis] - SourceSize[Axis]);
			if (StepInBounds[Axis] > FitBoundsTolerance)
			{
				Out.Start[Axis] = BoundsMin[Axis] - SourceInBounds.Min[Axis];
				MaxIntervals = FMath::Min(MaxIntervals, Available / StepInBounds[Axis]);
			}
			else if (StepInBounds[Axis] < -FitBoundsTolerance)
			{
				Out.Start[Axis] = BoundsMax[Axis] - SourceInBounds.Max[Axis];
				MaxIntervals = FMath::Min(MaxIntervals, Available / -StepInBounds[Axis]);
			}
			else
			{
				Out.Start[Axis] = (BoundsMin[Axis] + BoundsMax[Axis]) * 0.5 - SourceInBounds.GetCenter()[Axis];
			}
		}
		// No axis took a limit: the step is too small on every axis to count as moving.
		if (!FMath::IsFinite(MaxIntervals) || MaxIntervals == TNumericLimits<double>::Max())
		{
			Out.Result = FPCGUtilsDynMeshArrayFitBounds::EResult::NoMovingAxis;
			return Out;
		}

		// Clamped so a tiny step in a huge box cannot overflow the count; the caller's own limit is far below this.
		Out.CopyCount = static_cast<int32>(FMath::Min(FMath::FloorToDouble(MaxIntervals + FitBoundsTolerance), 1.0e9)) + 1;
		Out.Step = StepInBounds;
		if (bFitPerfectly && Out.CopyCount > 1)
		{
			double Scale = TNumericLimits<double>::Max();
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (FMath::Abs(StepInBounds[Axis]) > FitBoundsTolerance)
				{
					Scale = FMath::Min(Scale,
						(TargetSize[Axis] - SourceSize[Axis]) / (FMath::Abs(StepInBounds[Axis]) * static_cast<double>(Out.CopyCount - 1)));
				}
			}
			if (FMath::IsFinite(Scale) && Scale != TNumericLimits<double>::Max())
			{
				Out.Step *= Scale;
			}
		}
		return Out;
	}

	void EnsureCopyIndexLayer(UE::Geometry::FDynamicMesh3& Mesh, FName Name)
	{
		if (!Name.IsNone())
		{
			Private::FindOrAddLayer(Mesh, Name);
		}
	}

	void AppendCopies(UE::Geometry::FDynamicMesh3& Mesh, TConstArrayView<FMatrix> CopyMatrices, const FPCGUtilsDynMeshArrayOptions& Options)
	{
		using namespace UE::Geometry;

		// The source is appended to the mesh it came from, so it is copied first.
		const FDynamicMesh3 Source = Mesh;
		Private::PrepareTarget(Mesh, Source, Options.bKeepOriginal);

		TArray<FIndex2i> CopyRanges;
		CopyRanges.Reserve(CopyMatrices.Num() + 1);
		if (Options.bKeepOriginal)
		{
			CopyRanges.Add(FIndex2i(0, Mesh.MaxTriangleID()));
		}
		FDynamicMeshEditor Editor(&Mesh);
		for (const FMatrix& Matrix : CopyMatrices)
		{
			CopyRanges.Add(Private::AppendOne(Mesh, Editor, Source, &Matrix));
		}
		Private::Finish(Mesh, CopyRanges, Options);
	}

	void AppendSteppedCopies(UE::Geometry::FDynamicMesh3& Mesh, int32 NumAddedCopies,
		TFunctionRef<void(int32 CopyIndex, UE::Geometry::FDynamicMesh3& Current)> Step, const FPCGUtilsDynMeshArrayOptions& Options)
	{
		using namespace UE::Geometry;

		FDynamicMesh3 Current = Mesh;
		Private::PrepareTarget(Mesh, Current, /*bKeepOriginal=*/true);

		TArray<FIndex2i> CopyRanges;
		CopyRanges.Reserve(FMath::Max(NumAddedCopies, 0) + 1);
		CopyRanges.Add(FIndex2i(0, Mesh.MaxTriangleID()));
		FDynamicMeshEditor Editor(&Mesh);
		for (int32 CopyIndex = 1; CopyIndex <= NumAddedCopies; ++CopyIndex)
		{
			Step(CopyIndex, Current);
			CopyRanges.Add(Private::AppendOne(Mesh, Editor, Current, nullptr));
		}
		Private::Finish(Mesh, CopyRanges, Options);
	}
}
