// Copyright Max Harris

#include "Elements/Selections/PCGGeometryCollectionSelectBySize.h"

#include "FunctionLibraries/PCGUtilsGeometryCollectionHelpers.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"

#define LOCTEXT_NAMESPACE "PCGGCSelectBySize"

namespace
{
	/** Volume enclosed by a bone's faces: the divergence theorem over its triangles, so it needs no mesh build. */
	double ComputeBoneEnclosedVolume(
		const FGeometryCollection& InCollection, int32 InGeometryIndex, const FTransform& InBoneToCollection)
	{
		const int32 FaceStart = InCollection.FaceStart[InGeometryIndex];
		const int32 FaceCount = InCollection.FaceCount[InGeometryIndex];

		// Measured about the box centre rather than the origin: the sum is the same for a closed surface, and
		// small terms lose far less precision than large ones that cancel.
		const FVector Origin = InCollection.BoundingBox.IsValidIndex(InGeometryIndex)
			? InBoneToCollection.TransformPosition(FVector(InCollection.BoundingBox[InGeometryIndex].GetCenter()))
			: FVector::ZeroVector;

		double SignedVolume = 0.0;
		for (int32 Offset = 0; Offset < FaceCount; ++Offset)
		{
			const int32 FaceIndex = FaceStart + Offset;
			if (!InCollection.Indices.IsValidIndex(FaceIndex))
			{
				continue;
			}
			const FIntVector& Triangle = InCollection.Indices[FaceIndex];
			if (!InCollection.Vertex.IsValidIndex(Triangle.X)
				|| !InCollection.Vertex.IsValidIndex(Triangle.Y)
				|| !InCollection.Vertex.IsValidIndex(Triangle.Z))
			{
				continue;
			}

			const FVector A = InBoneToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.X])) - Origin;
			const FVector B = InBoneToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.Y])) - Origin;
			const FVector C = InBoneToCollection.TransformPosition(FVector(InCollection.Vertex[Triangle.Z])) - Origin;
			SignedVolume += FVector::DotProduct(A, FVector::CrossProduct(B, C));
		}
		return FMath::Abs(SignedVolume) / 6.0;
	}

	FString MeasureLabel(EPCGGeometryCollectionSizeMeasure InMeasure)
	{
		return StaticEnum<EPCGGeometryCollectionSizeMeasure>()
			->GetDisplayNameTextByValue(static_cast<int64>(InMeasure)).ToString();
	}
}

double PCGUtilsGeometryCollectionSize::MeasureBone(
	const FGeometryCollection& InCollection,
	int32 InBoneIndex,
	const FTransform& InBoneToCollection,
	EPCGGeometryCollectionSizeMeasure InMeasure,
	EPCGGeometryCollectionSizeSurfaceFaces InSurfaceFaces)
{
	if (!InCollection.TransformToGeometryIndex.IsValidIndex(InBoneIndex))
	{
		return 0.0;
	}
	const int32 GeometryIndex = InCollection.TransformToGeometryIndex[InBoneIndex];
	if (!InCollection.FaceStart.IsValidIndex(GeometryIndex))
	{
		return 0.0;
	}

	switch (InMeasure)
	{
	case EPCGGeometryCollectionSizeMeasure::BoundsSize:
	case EPCGGeometryCollectionSizeMeasure::BoundsVolume:
	case EPCGGeometryCollectionSizeMeasure::BoundsArea:
	{
		if (!InCollection.BoundingBox.IsValidIndex(GeometryIndex))
		{
			return 0.0;
		}
		const FBox LocalBox(InCollection.BoundingBox[GeometryIndex]);
		if (!LocalBox.IsValid)
		{
			return 0.0;
		}

		// The bone-local box under the bone's scale only. Transforming the box would re-box it on the collection's
		// axes, and a turned piece would then measure larger than the same piece unturned.
		const FVector Size = LocalBox.GetSize() * InBoneToCollection.GetScale3D().GetAbs();
		if (InMeasure == EPCGGeometryCollectionSizeMeasure::BoundsSize)
		{
			return Size.Size();
		}
		if (InMeasure == EPCGGeometryCollectionSizeMeasure::BoundsVolume)
		{
			return Size.X * Size.Y * Size.Z;
		}
		return 2.0 * (Size.X * Size.Y + Size.Y * Size.Z + Size.Z * Size.X);
	}

	case EPCGGeometryCollectionSizeMeasure::Volume:
		return ComputeBoneEnclosedVolume(InCollection, GeometryIndex, InBoneToCollection);

	case EPCGGeometryCollectionSizeMeasure::SurfaceArea:
	{
		const PCGUtilsGeometryCollectionHelpers::FBoneSurfaceInfo Surface =
			PCGUtilsGeometryCollectionHelpers::GetBoneSurfaceInfo(InCollection, InBoneIndex, InBoneToCollection);
		switch (InSurfaceFaces)
		{
		case EPCGGeometryCollectionSizeSurfaceFaces::Exterior: return Surface.ExteriorArea;
		case EPCGGeometryCollectionSizeSurfaceFaces::Interior: return Surface.InteriorArea;
		default: return Surface.TotalArea();
		}
	}

	default:
		return 0.0;
	}
}

bool UPCGGeometryCollectionSelectBySizeFactoryData::Evaluate(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FPCGContext*, FDataflowTransformSelection& OutSelection) const
{
	const FGeometryCollection& Collection = InEvaluationContext.Collection;
	OutSelection.InitializeFromCollection(Collection, false);

	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Collection, Pieces);

	TArray<FTransform> GlobalTransforms;
	PCGUtilsGeometryCollectionHelpers::ComputeGlobalTransforms(Collection, GlobalTransforms);

	struct FMeasuredPiece
	{
		int32 Bone = INDEX_NONE;
		double Value = 0.0;
	};
	TArray<FMeasuredPiece> Measured;
	Measured.Reserve(Pieces.Num());
	for (const int32 Bone : Pieces)
	{
		const FTransform& BoneToCollection =
			GlobalTransforms.IsValidIndex(Bone) ? GlobalTransforms[Bone] : FTransform::Identity;
		Measured.Add({Bone, PCGUtilsGeometryCollectionSize::MeasureBone(
			Collection, Bone, BoneToCollection, Measure, SurfaceFaces)});
	}

	TArray<int32> Matches;
	switch (Mode)
	{
	case EPCGGeometryCollectionSizeMode::Largest:
	case EPCGGeometryCollectionSizeMode::Smallest:
	{
		// Bone order breaks ties, so equal pieces give the same answer every run.
		const bool bLargest = Mode == EPCGGeometryCollectionSizeMode::Largest;
		Measured.Sort([bLargest](const FMeasuredPiece& A, const FMeasuredPiece& B)
		{
			if (A.Value != B.Value)
			{
				return bLargest ? A.Value > B.Value : A.Value < B.Value;
			}
			return A.Bone < B.Bone;
		});
		const int32 NumKept = FMath::Clamp(Count, 0, Measured.Num());
		for (int32 Index = 0; Index < NumKept; ++Index)
		{
			Matches.Add(Measured[Index].Bone);
		}
		break;
	}

	case EPCGGeometryCollectionSizeMode::AtLeast:
		for (const FMeasuredPiece& Piece : Measured)
		{
			if (Piece.Value >= Threshold) { Matches.Add(Piece.Bone); }
		}
		break;

	case EPCGGeometryCollectionSizeMode::AtMost:
		for (const FMeasuredPiece& Piece : Measured)
		{
			if (Piece.Value <= Threshold) { Matches.Add(Piece.Bone); }
		}
		break;

	default:
		break;
	}

	Matches.Sort();
	OutSelection.SetFromArray(Matches);
	return true;
}

void UPCGGeometryCollectionSelectBySizeFactoryData::ApplyInversion(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FDataflowTransformSelection& InOutSelection) const
{
	// Only pieces are measured, so the complement is the unselected pieces rather than every other bone.
	const TSet<int32> Selected(InOutSelection.AsArrayValidated(InEvaluationContext.Collection));
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(InEvaluationContext.Collection, Pieces);
	Pieces.RemoveAll([&Selected](int32 Bone) { return Selected.Contains(Bone); });
	InOutSelection.InitializeFromCollection(InEvaluationContext.Collection, false);
	InOutSelection.SetFromArray(Pieces);
}

void UPCGGeometryCollectionSelectBySizeFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 LocalMeasure = static_cast<uint8>(Measure);
		uint8 LocalSurfaceFaces = static_cast<uint8>(SurfaceFaces);
		uint8 LocalMode = static_cast<uint8>(Mode);
		int32 LocalCount = Count;
		double LocalThreshold = Threshold;
		Ar << LocalMeasure << LocalSurfaceFaces << LocalMode << LocalCount << LocalThreshold;
	}
}

#if WITH_EDITOR
FText UPCGGeometryCollectionSelectBySizeSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "GC | Select | By Size");
}

FText UPCGGeometryCollectionSelectBySizeSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects GC pieces by a measured size: bounding box size, volume or area, enclosed volume, or surface area "
		"(exterior, interior or both). Largest and Smallest keep a fixed number of pieces, so the node needs no "
		"retuning between meshes; At Least and At Most compare each piece against a constant.");
}

FString UPCGGeometryCollectionSelectBySizeSettings::GetAdditionalTitleInformation() const
{
	FString MeasureText = MeasureLabel(Measure);
	if (Measure == EPCGGeometryCollectionSizeMeasure::SurfaceArea
		&& SurfaceFaces != EPCGGeometryCollectionSizeSurfaceFaces::All)
	{
		MeasureText = SurfaceFaces == EPCGGeometryCollectionSizeSurfaceFaces::Exterior
			? TEXT("Exterior Area") : TEXT("Interior Area");
	}

	switch (Mode)
	{
	case EPCGGeometryCollectionSizeMode::Largest:
		return FString::Printf(TEXT("%d Largest %s"), Count, *MeasureText);
	case EPCGGeometryCollectionSizeMode::Smallest:
		return FString::Printf(TEXT("%d Smallest %s"), Count, *MeasureText);
	case EPCGGeometryCollectionSizeMode::AtLeast:
		return FString::Printf(TEXT("%s >= %s"), *MeasureText, *FString::SanitizeFloat(Threshold, 0));
	case EPCGGeometryCollectionSizeMode::AtMost:
		return FString::Printf(TEXT("%s <= %s"), *MeasureText, *FString::SanitizeFloat(Threshold, 0));
	default:
		return FString();
	}
}
#endif

FName UPCGGeometryCollectionSelectBySizeSettings::GetMainOutputPin() const
{
	return PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGGeometryCollectionSelectBySizeSettings::GetFactoryTypeId() const
{
	return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
}

UPCGUtilsGeometryCollectionFactoryData* UPCGGeometryCollectionSelectBySizeSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	auto* Factory = InFactory ? Cast<UPCGGeometryCollectionSelectBySizeFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGGeometryCollectionSelectBySizeFactoryData>(InContext);
	if (!Factory) { return nullptr; }
	Factory->Priority = Priority;
	Factory->Measure = Measure;
	Factory->SurfaceFaces = SurfaceFaces;
	Factory->Mode = Mode;
	Factory->Count = Count;
	Factory->Threshold = Threshold;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
