// Copyright Max Harris

#include "Modifiers/PCGUtilsArrayModifier.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Geometry/PCGUtilsDynMeshArrayOp.h"
#include "Modifiers/PCGUtilsModifierStack.h"

#define LOCTEXT_NAMESPACE "PCGUtilsArrayModifier"

namespace PCGUtilsArrayModifier
{
	FVector PointLocation(const FMatrix& LocalToModifier)
	{
		return LocalToModifier.GetOrigin();
	}
}

FVector UPCGUtilsArrayModifier::AxisVector(EPCGUtilsAxis Axis)
{
	return PCGUtilsDynMeshArrayOp::AxisVector(static_cast<int32>(Axis));
}

FVector UPCGUtilsArrayModifier::GetStepTranslation(const FVector& BoundsSize) const
{
	FVector Step = FVector::ZeroVector;
	if (bUseRelativeOffset)
	{
		Step += RelativeOffset * BoundsSize;
	}
	if (bUseConstantOffset)
	{
		Step += ConstantOffset;
	}
	return Step;
}

int32 UPCGUtilsArrayModifier::ComputeCount(const FVector& BoundsSize, const FPCGUtilsModifierContext* Context) const
{
	using namespace PCGUtilsArrayModifier;

	int32 Result = Count;
	if (Mode != EPCGUtilsArrayMode::Circle && FitType == EPCGUtilsArrayFit::FitLength)
	{
		// Copies sit one step apart, so the spacing is how far a single step moves the copy's origin.
		FVector StepTranslation = GetStepTranslation(BoundsSize);
		if (Mode == EPCGUtilsArrayMode::Transform)
		{
			StepTranslation += ObjectOffset;
		}
		bool bStepTooShort = false;
		Result = PCGUtilsDynMeshArrayOp::FitLengthCount(Length, StepTranslation, bStepTooShort);
		if (bStepTooShort && Context)
		{
			Context->Warn(this, LOCTEXT("ZeroStepFit", "Array: Fit Length needs a step longer than zero; the step translation is (0, 0, 0), so only the original is kept."));
		}
	}

	const int32 Limit = FMath::Max(MaxCopies, 1);
	if (Result > Limit)
	{
		if (Context)
		{
			Context->Warn(this, FText::Format(LOCTEXT("TooManyCopies", "Array: {0} copies were asked for; only the first {1} are made."),
				FText::AsNumber(Result), FText::AsNumber(Limit)));
		}
		Result = Limit;
	}
	return FMath::Max(Result, 1);
}

void UPCGUtilsArrayModifier::GetLineCopyParts(int32 CopyIndex, const FVector& BoundsSize, FMatrix& OutRotationScale, FVector& OutTranslation) const
{
	PCGUtilsDynMeshArrayOp::LineCopyParts(CopyIndex, GetStepTranslation(BoundsSize), RotationStep, ScaleStep, OutRotationScale, OutTranslation);
}

TArray<FMatrix> UPCGUtilsArrayModifier::ComputeCopyMatrices(const FVector& BoundsSize, const FPCGUtilsModifierContext* Context) const
{
	using namespace PCGUtilsArrayModifier;

	const int32 NumCopies = ComputeCount(BoundsSize, Context);
	TArray<FMatrix> Matrices;
	Matrices.Reserve(NumCopies);

	// The placement maths is the shared Array op's, the same DynMesh | Array uses.
	switch (Mode)
	{
	case EPCGUtilsArrayMode::Line:
		PCGUtilsDynMeshArrayOp::MakeLineMatrices(NumCopies, GetStepTranslation(BoundsSize), RotationStep, ScaleStep, Matrices);
		break;
	case EPCGUtilsArrayMode::Transform:
		// One step: turn and scale about the origin, then move by the object offset and the step translation.
		// Every copy is the copy before it with one more step applied, so the copies spiral or grow.
		PCGUtilsDynMeshArrayOp::MakeRepeatedStepMatrices(NumCopies,
			PCGUtilsDynMeshArrayOp::RotationScaleMatrix(RotationStep, ScaleStep) * FTranslationMatrix(ObjectOffset + GetStepTranslation(BoundsSize)),
			Matrices);
		break;
	case EPCGUtilsArrayMode::Circle:
		PCGUtilsDynMeshArrayOp::MakeCircleMatrices(NumCopies, CircleCenter, AxisVector(CircleAxis), TotalAngle, Matrices);
		break;
	}
	return Matrices;
}

void UPCGUtilsArrayModifier::ModifyPoints(const FPCGUtilsModifierContext& Context, const UPCGBasePointData* In, TArray<UPCGBasePointData*>& Out) const
{
	using namespace PCGUtilsArrayModifier;

	const int32 NumPoints = In ? In->GetNumPoints() : 0;
	if (NumPoints == 0)
	{
		Out.Add(const_cast<UPCGBasePointData*>(In));
		return;
	}

	// Each point in component space, and the input's bounds there (Blender uses the whole mesh's local bounds).
	const FMatrix WorldToModifier = Context.ModifierToWorld.ToInverseMatrixWithScale();
	const FMatrix ModifierToWorld = Context.ModifierToWorld.ToMatrixWithScale();
	TArray<FMatrix> LocalToModifier;
	LocalToModifier.Reserve(NumPoints);
	FBox Bounds(ForceInit);
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		const FMatrix Matrix = In->GetTransform(Index).ToMatrixWithScale() * WorldToModifier;
		LocalToModifier.Add(Matrix);
		Bounds += In->GetLocalBounds(Index).TransformBy(Matrix);
	}
	const FVector BoundsSize = Bounds.IsValid ? Bounds.GetSize() : FVector::ZeroVector;

	const TArray<FMatrix> CopyMatrices = ComputeCopyMatrices(BoundsSize, &Context);
	const int32 NumCopies = CopyMatrices.Num();

	// Place every copy of every point, then drop merged ones.
	struct FPlaced
	{
		int32 Source;
		int32 Copy;
		FMatrix LocalToModifier;
	};
	TArray<FPlaced> Placed;
	Placed.Reserve(NumCopies * NumPoints);
	for (int32 Copy = 0; Copy < NumCopies; ++Copy)
	{
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			const FMatrix& Local = LocalToModifier[Index];
			FMatrix Result;
			if (Mode == EPCGUtilsArrayMode::Line)
			{
				// Linear position; rotation and scale compound about the point's own pivot.
				FMatrix RotationScale;
				FVector Translation;
				GetLineCopyParts(Copy, BoundsSize, RotationScale, Translation);
				const FVector Pivot = PointLocation(Local);
				Result = Local * FTranslationMatrix(-Pivot) * RotationScale * FTranslationMatrix(Pivot + Translation);
			}
			else if (Mode == EPCGUtilsArrayMode::Circle && !bAlignToRing)
			{
				const FVector Pivot = PointLocation(Local);
				Result = Local * FTranslationMatrix(CopyMatrices[Copy].TransformPosition(Pivot) - Pivot);
			}
			else
			{
				Result = Local * CopyMatrices[Copy];
			}
			Placed.Add({Index, Copy, Result});
		}
	}

	if (bMerge && NumCopies > 1)
	{
		const double MergeDistanceSquared = FMath::Square(MergeDistance);
		auto Location = [&](int32 Copy, int32 Index) { return Placed[Copy * NumPoints + Index].LocalToModifier.GetOrigin(); };
		TBitArray<> Keep(true, Placed.Num());
		for (int32 Copy = 1; Copy < NumCopies; ++Copy)
		{
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				if (FVector::DistSquared(Location(Copy, Index), Location(Copy - 1, Index)) <= MergeDistanceSquared)
				{
					Keep[Copy * NumPoints + Index] = false;
				}
			}
		}
		if (bMergeFirstAndLast && NumCopies > 2)
		{
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				if (FVector::DistSquared(Location(NumCopies - 1, Index), Location(0, Index)) <= MergeDistanceSquared)
				{
					Keep[(NumCopies - 1) * NumPoints + Index] = false;
				}
			}
		}
		TArray<FPlaced> Kept;
		Kept.Reserve(Placed.Num());
		for (int32 Index = 0; Index < Placed.Num(); ++Index)
		{
			if (Keep[Index])
			{
				Kept.Add(Placed[Index]);
			}
		}
		Placed = MoveTemp(Kept);
	}

	TArray<int32> SourceIndices;
	TArray<int32> CopyIndices;
	SourceIndices.Reserve(Placed.Num());
	CopyIndices.Reserve(Placed.Num());
	for (const FPlaced& Item : Placed)
	{
		SourceIndices.Add(Item.Source);
		CopyIndices.Add(Item.Copy);
	}

	UPCGBasePointData* Result = FPCGUtilsModifierHelpers::NewPointsFrom(Context, In, SourceIndices);
	TPCGValueRange<FTransform> Transforms = Result->GetTransformValueRange();
	for (int32 Index = 0; Index < Placed.Num(); ++Index)
	{
		Transforms[Index] = FTransform(Placed[Index].LocalToModifier * ModifierToWorld);
	}

	if (bWriteCopyIndex)
	{
		FPCGUtilsModifierHelpers::WritePointInt(Result, CopyIndexAttributeName, CopyIndices);
	}
	Out.Add(Result);
}

void UPCGUtilsArrayModifier::ModifyPath(const FPCGUtilsModifierContext& Context, const UPCGSplineData* In, TArray<UPCGSplineData*>& Out) const
{
	const FPCGUtilsModifierPath Source = FPCGUtilsModifierHelpers::ReadPath(Context, In);
	if (Source.Num() == 0)
	{
		Out.Add(const_cast<UPCGSplineData*>(In));
		return;
	}

	FBox Bounds(ForceInit);
	for (const FSplinePoint& Point : Source.Points)
	{
		Bounds += Point.Position;
	}
	const TArray<FMatrix> CopyMatrices = ComputeCopyMatrices(Bounds.GetSize(), &Context);

	for (int32 Copy = 0; Copy < CopyMatrices.Num(); ++Copy)
	{
		FPCGUtilsModifierPath CopyPath;
		CopyPath.bClosed = Source.bClosed;
		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			CopyPath.Add(FPCGUtilsModifierHelpers::TransformSplinePoint(Source.Points[Index], CopyMatrices[Copy]), Source.SourceIndices[Index]);
		}
		UPCGSplineData* Result = FPCGUtilsModifierHelpers::WritePath(Context, In, CopyPath);
		if (bWriteCopyIndex)
		{
			FPCGUtilsModifierHelpers::WriteDataInt(Result, CopyIndexAttributeName, Copy);
		}
		Out.Add(Result);
	}
}

FVector UPCGUtilsArrayModifier::GetLineMeshTranslation(int32 CopyIndex, const FVector& BoundsSize) const
{
	return PCGUtilsDynMeshArrayOp::LineMeshTranslation(CopyIndex, GetStepTranslation(BoundsSize),
		bUseRelativeOffset ? RelativeOffset : FVector::ZeroVector, ScaleStep, BoundsSize);
}

void UPCGUtilsArrayModifier::ModifyMesh(const FPCGUtilsModifierContext& Context, UE::Geometry::FDynamicMesh3& Mesh) const
{
	using namespace PCGUtilsArrayModifier;
	using namespace UE::Geometry;

	if (Mesh.VertexCount() == 0)
	{
		return;
	}

	// The mesh's bounds in modifier space, as Blender measures the object's local bounds.
	const FBox Bounds = PCGUtilsDynMeshSpaceHelpers::ComputeBoundsInFrame(Mesh, Context.ModifierToWorld);
	const FVector BoundsSize = Bounds.GetSize();
	const FVector Centre = Bounds.GetCenter();

	const TArray<FMatrix> CopyMatrices = ComputeCopyMatrices(BoundsSize, &Context);
	if (CopyMatrices.Num() <= 1)
	{
		return;
	}

	// Each added copy's matrix in the mesh's coordinates; the shared Array op appends them.
	TArray<FMatrix> InMesh;
	InMesh.Reserve(CopyMatrices.Num() - 1);
	for (int32 Copy = 1; Copy < CopyMatrices.Num(); ++Copy)
	{
		FMatrix InModifier = CopyMatrices[Copy];
		if (Mode == EPCGUtilsArrayMode::Line)
		{
			FMatrix RotationScale;
			FVector Unused;
			GetLineCopyParts(Copy, BoundsSize, RotationScale, Unused);
			InModifier = FTranslationMatrix(-Centre) * RotationScale * FTranslationMatrix(Centre + GetLineMeshTranslation(Copy, BoundsSize));
		}
		InMesh.Add(PCGUtilsDynMeshArrayOp::MatrixInFrame(InModifier, Context.ModifierToWorld));
	}

	FPCGUtilsDynMeshArrayOptions Options;
	Options.bMerge = bMerge;
	Options.MergeDistance = MergeDistance;
	Options.CopyIndexLayerName = bWriteCopyIndex ? CopyIndexAttributeName : FName(NAME_None);
	PCGUtilsDynMeshArrayOp::AppendCopies(Mesh, InMesh, Options);
}

#if WITH_EDITOR
bool UPCGUtilsArrayModifier::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}
	const FName Name = InProperty ? InProperty->GetFName() : NAME_None;
	if (Name == GET_MEMBER_NAME_CHECKED(UPCGUtilsArrayModifier, RelativeOffset) || Name == GET_MEMBER_NAME_CHECKED(UPCGUtilsArrayModifier, bUseRelativeOffset) ||
		Name == GET_MEMBER_NAME_CHECKED(UPCGUtilsArrayModifier, ConstantOffset) || Name == GET_MEMBER_NAME_CHECKED(UPCGUtilsArrayModifier, bUseConstantOffset))
	{
		return Mode != EPCGUtilsArrayMode::Circle;
	}
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
