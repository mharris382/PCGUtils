// Copyright Max Harris

#include "Elements/PCGVoxelVolumeSampler.h"

#include "Algo/Sort.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGSpatialData.h"
#include "Data/PCGVolumeData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGPointHelpers.h"
#include "Helpers/PCGUtilsDataDomainHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGPoint.h"
#include "UDynamicMesh.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelGrid.h"
#include "Voxel/PCGVoxelPointIO.h"

#define LOCTEXT_NAMESPACE "PCGVoxelVolumeSampler"

namespace PCGVoxelVolumeSamplerPrivate
{
	enum class EVolumeSamplerInputKind : uint8
	{
		Volume,
		Points,
		Mesh,
	};

	/** One usable input: what it is, the grid it is sampled on and its tags (sorted, for Keep Tags Separate). */
	struct FVolumeSamplerInput
	{
		int32 InputIndex = INDEX_NONE;
		EVolumeSamplerInputKind Kind = EVolumeSamplerInputKind::Volume;
		const UPCGData* Data = nullptr;
		FTransform GridToWorld = FTransform::Identity;
		TArray<FString> SortedTags;
	};

	/** What fills one output cell: which member of the group (index into its members), and the values it gives. */
	struct FVolumeSamplerCell
	{
		int32 Member = INDEX_NONE;
		int32 SourcePoint = INDEX_NONE;
		float Density = 1.0f;
		FVector4 Color = FVector4::One();
	};

	/** Per cell, while one point input is sampled: the engine's point sampling sums. */
	struct FVolumeSamplerPointSums
	{
		double Sum = 0.0;
		double Max = 0.0;
		int32 MaxPoint = INDEX_NONE;
		double Density = 0.0;
		FVector4 Color = FVector4::Zero();
	};

	const TCHAR* VolumeSamplerAxisName(int32 Axis)
	{
		return Axis == 0 ? TEXT("X") : (Axis == 1 ? TEXT("Y") : TEXT("Z"));
	}

	/** The engine's PCGPointHelpers::ComputeOverlapRatio (PCGBasePointData.cpp, UE 5.8; private there). */
	double VolumeSamplerOverlapRatio(const FBox& Numerator, const FBox& Denominator)
	{
		const FVector NumeratorExtent = Numerator.GetExtent();
		const FVector DenominatorExtent = Denominator.GetExtent();
		return (DenominatorExtent.X > 0 ? NumeratorExtent.X / DenominatorExtent.X : 1.0)
			* (DenominatorExtent.Y > 0 ? NumeratorExtent.Y / DenominatorExtent.Y : 1.0)
			* (DenominatorExtent.Z > 0 ? NumeratorExtent.Z / DenominatorExtent.Z : 1.0);
	}

	/**
	 * The engine's PCGPointHelpers::VolumeOverlap (PCGBasePointData.cpp, UE 5.8; private there): how much a point's
	 * density box overlaps a query box, 0 when they only touch. It is the test UPCGBasePointData::SamplePoint applies,
	 * which is what the engine's Volume Sampler uses on point data.
	 */
	double VolumeSamplerVolumeOverlap(const FTransform& PointTransform, const FBox& PointDensityBounds, const FBox& QueryBounds, const FMatrix& QueryInverse)
	{
		const FMatrix PointToQuery = PointTransform.ToMatrixWithScale() * QueryInverse;
		const FBox PointInQuery = PointDensityBounds.TransformBy(PointToQuery);
		const FBox FirstOverlap = QueryBounds.Overlap(PointInQuery);
		if (!FirstOverlap.IsValid)
		{
			return 0.0;
		}
		const FBox QueryInPoint = QueryBounds.TransformBy(PointToQuery.Inverse());
		const FBox SecondOverlap = QueryInPoint.Overlap(PointDensityBounds);
		if (!SecondOverlap.IsValid)
		{
			return 0.0;
		}
		return FMath::Min(VolumeSamplerOverlapRatio(FirstOverlap, QueryBounds), VolumeSamplerOverlapRatio(SecondOverlap, QueryInPoint));
	}

	/** The world box Box (in Frame's space) covers, as a range of cells of the grid (GridToWorld, VoxelSize) whose centres it holds. */
	void VolumeSamplerCellRange(const FBox& WorldBox, const FTransform& GridToWorld, const FVector& VoxelSize, FIntVector& OutMin, FIntVector& OutMax)
	{
		FBox GridBox(ForceInit);
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FVector P((Corner & 1) ? WorldBox.Max.X : WorldBox.Min.X, (Corner & 2) ? WorldBox.Max.Y : WorldBox.Min.Y, (Corner & 4) ? WorldBox.Max.Z : WorldBox.Min.Z);
			GridBox += GridToWorld.InverseTransformPositionNoScale(P);
		}
		// The engine sampler's rule: cells whose centres lie inside the box, Ceil(Min / Size) to Floor(Max / Size).
		OutMin = FIntVector(FMath::CeilToInt32(GridBox.Min.X / VoxelSize.X), FMath::CeilToInt32(GridBox.Min.Y / VoxelSize.Y), FMath::CeilToInt32(GridBox.Min.Z / VoxelSize.Z));
		OutMax = FIntVector(FMath::FloorToInt32(GridBox.Max.X / VoxelSize.X), FMath::FloorToInt32(GridBox.Max.Y / VoxelSize.Y), FMath::FloorToInt32(GridBox.Max.Z / VoxelSize.Z));
	}

	int64 VolumeSamplerRangeCount(const FIntVector& Min, const FIntVector& Max)
	{
		if (Max.X < Min.X || Max.Y < Min.Y || Max.Z < Min.Z)
		{
			return 0;
		}
		return static_cast<int64>(Max.X - Min.X + 1) * (Max.Y - Min.Y + 1) * (Max.Z - Min.Z + 1);
	}

	bool VolumeSamplerSameGrid(const FTransform& A, const FTransform& B, double LocationTolerance)
	{
		return FVector::Dist(A.GetLocation(), B.GetLocation()) <= LocationTolerance && A.GetRotation().Equals(B.GetRotation(), 1e-4);
	}

	FString VolumeSamplerTypeName(const UPCGData* Data)
	{
		return Data ? Data->GetClass()->GetName() : FString(TEXT("empty"));
	}
}

#if WITH_EDITOR
FText UPCGVoxelVolumeSamplerSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "Voxel | Volume Sampler");
}

FText UPCGVoxelVolumeSamplerSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Samples Volume, point and DynMesh data into voxel sets with Voxel Size and the grid transform in @Data, so every Voxel | node "
		"reads them as they are. Volumes fill cells whose centre they hold, points fill cells their bounds overlap (as the engine's "
		"Volume Sampler samples them), DynMeshes are rasterized as Voxel | Rasterize does. Inputs on one grid are joined into one "
		"voxel set; an input carrying its own grid transform gets that grid. Where inputs share a cell, the earlier input wins.");
}

TArray<FPCGSettingsOverridableParam> UPCGVoxelVolumeSamplerSettings::GatherOverridableParams() const
{
	// The base's Grid read settings are hidden on this node (it reads no voxel set), so drop their override pins too.
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	Params.RemoveAll([](const FPCGSettingsOverridableParam& Param)
	{
		return !Param.PropertiesNames.IsEmpty() && Param.PropertiesNames[0] == GET_MEMBER_NAME_CHECKED(UPCGVoxelSettingsBase, Grid);
	});
	return Params;
}
#endif

TArray<FPCGPinProperties> UPCGVoxelVolumeSamplerSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGPinConstants::DefaultInputLabel, EPCGDataType::Volume | EPCGDataType::Point | EPCGDataType::DynamicMesh, true, true,
		LOCTEXT("InTooltip", "Volume, point or DynMesh data to sample. Inputs on the same grid (and, with Keep Tags Separate, the same tags) "
			"are joined into one voxel set; the earlier input wins a shared cell."))
		.SetRequiredPin();
	Pins.Emplace(PCGVoxelVolumeSamplerPins::BoundingShape, EPCGDataType::Spatial, false, false,
		LOCTEXT("BoundingShapeTooltip", "Optional. Only cells whose box this shape samples (as the engine's Volume Sampler tests its Bounding Shape) are kept."));
	return Pins;
}

TArray<FPCGPinProperties> UPCGVoxelVolumeSamplerSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Point, true, true,
		LOCTEXT("OutTooltip", "One voxel set per grid (and per tag set with Keep Tags Separate): plain cells ordered Z, Y, X, Voxel Size and "
			"the grid transform in @Data, the joined inputs' tags and @Data attributes (the earlier input's value wins)."));
	return Pins;
}

FPCGElementPtr UPCGVoxelVolumeSamplerSettings::CreateElement() const
{
	return MakeShared<FPCGVoxelVolumeSamplerElement>();
}

bool FPCGVoxelVolumeSamplerElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGVoxelVolumeSamplerPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGVoxelVolumeSamplerElement::ExecuteInternal);
	check(Context);

	const UPCGVoxelVolumeSamplerSettings* Settings = Context->GetInputSettings<UPCGVoxelVolumeSamplerSettings>();
	check(Settings);
	const FText Title = LOCTEXT("ErrorTitle", "Voxel | Volume Sampler");
	auto Fail = [&](const FText& Message, int32 InputIndex = INDEX_NONE)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(Title, InputIndex, Message), Context);
	};
	auto Range = [&](const TCHAR* Name, double Value, const FText& Expected)
	{
		Fail(FText::Format(LOCTEXT("BadSetting", "{0} is {1}; it must be {2}."), FText::FromString(Name), FText::AsNumber(Value), Expected));
	};

	// ---- Settings, each checked on its own ----
	const FVector VoxelSize = Settings->VoxelSize;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		if (!(VoxelSize[Axis] > 0.0))
		{
			Fail(FText::Format(LOCTEXT("VoxelSizeAxis", "Voxel Size {0} is {1}; every axis must be greater than 0."),
				FText::FromString(VolumeSamplerAxisName(Axis)), FText::AsNumber(VoxelSize[Axis])));
			return true;
		}
	}
	if (Settings->VoxelSizeAttribute.IsNone())
	{
		Fail(LOCTEXT("NoSizeName", "Voxel Size Attribute is empty; every output needs it (it is the voxel contract's @Data Voxel Size)."));
		return true;
	}
	if (Settings->GridTransformAttribute.IsNone())
	{
		Fail(LOCTEXT("NoTransformName", "Grid Transform Attribute is empty; every output writes its grid transform to it."));
		return true;
	}
	if (Settings->VoxelSizeAttribute == Settings->GridTransformAttribute)
	{
		Fail(FText::Format(LOCTEXT("SameNames", "Voxel Size Attribute and Grid Transform Attribute are both '{0}'; they must differ (one is a Vector, the other a Transform)."),
			FText::FromName(Settings->VoxelSizeAttribute)));
		return true;
	}
	if (!(Settings->GridMatchTolerance >= 0.0 && Settings->GridMatchTolerance <= 0.5))
	{
		Range(TEXT("Grid Match Tolerance"), Settings->GridMatchTolerance, LOCTEXT("RTolerance", "between 0 and 0.5"));
		return true;
	}
	if (!(Settings->PointSteepness >= 0.0f && Settings->PointSteepness <= 1.0f))
	{
		Range(TEXT("Point Steepness"), Settings->PointSteepness, LOCTEXT("RSteepness", "between 0 and 1"));
		return true;
	}
	if (Settings->MaxCells < 1)
	{
		Range(TEXT("Max Cells"), static_cast<double>(Settings->MaxCells), LOCTEXT("R1", "1 or greater"));
		return true;
	}

	const TArray<FPCGTaggedData> Inputs = Context->InputData.GetInputsByPin(PCGPinConstants::DefaultInputLabel);

	// ---- Bounding Shape ----
	const UPCGSpatialData* BoundingShape = nullptr;
	{
		const TArray<FPCGTaggedData> Shapes = Context->InputData.GetInputsByPin(PCGVoxelVolumeSamplerPins::BoundingShape);
		if (!Shapes.IsEmpty())
		{
			BoundingShape = Cast<const UPCGSpatialData>(Shapes[0].Data);
			if (!BoundingShape)
			{
				Fail(FText::Format(LOCTEXT("ShapeNotSpatial", "Bounding Shape is {0}; it must be spatial data."), FText::FromString(VolumeSamplerTypeName(Shapes[0].Data))));
				return true;
			}
		}
	}
	const FBox ShapeBounds = BoundingShape ? BoundingShape->GetBounds() : FBox(ForceInit);
	const FTransform DefaultGrid(Settings->GridTransform.GetRotation(), Settings->GridTransform.GetLocation());

	// ---- Inputs: what each is, and its grid ----
	TArray<FVolumeSamplerInput> Usable;
	bool bAnyMesh = false;
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const UPCGData* Data = Inputs[InputIndex].Data;
		FVolumeSamplerInput Input;
		Input.InputIndex = InputIndex;
		Input.Data = Data;
		if (Cast<const UPCGDynamicMeshData>(Data))
		{
			Input.Kind = EVolumeSamplerInputKind::Mesh;
			bAnyMesh = true;
		}
		else if (Cast<const UPCGBasePointData>(Data))
		{
			Input.Kind = EVolumeSamplerInputKind::Points;
		}
		else if (Cast<const UPCGVolumeData>(Data))
		{
			Input.Kind = EVolumeSamplerInputKind::Volume;
		}
		else
		{
			Fail(FText::Format(LOCTEXT("Unsupported", "the input is {0}; Voxel | Volume Sampler reads Volume data, point data and DynMesh data. It is skipped."),
				FText::FromString(VolumeSamplerTypeName(Data))), InputIndex);
			continue;
		}

		Input.GridToWorld = DefaultGrid;
		if (Settings->bUseInputGridTransform)
		{
			const UPCGMetadata* Metadata = Data->ConstMetadata();
			const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
			if (const FPCGMetadataAttributeBase* Attribute = Domain ? Domain->GetConstAttribute(Settings->GridTransformAttribute) : nullptr)
			{
				if (Attribute->GetTypeId() != PCG::Private::MetadataTypes<FTransform>::Id)
				{
					Fail(FText::Format(LOCTEXT("GridTransformType", "@Data.{0} (Grid Transform Attribute) is of type {1}; it must be a Transform. The input is skipped."),
						FText::FromName(Settings->GridTransformAttribute),
						FText::FromString(StaticEnum<EPCGMetadataTypes>()->GetNameStringByValue(Attribute->GetTypeId()))), InputIndex);
					continue;
				}
				const PCGMetadataEntryKey Key = Domain->GetItemCountForChild() > 0 ? PCGFirstEntryKey : PCGInvalidEntryKey;
				const FTransform Transform = static_cast<const FPCGMetadataAttribute<FTransform>*>(Attribute)->GetValueFromItemKey(Key);
				if (!Transform.GetScale3D().Equals(FVector::OneVector, 1e-4))
				{
					Fail(FText::Format(LOCTEXT("GridTransformScale", "@Data.{0} (Grid Transform Attribute) has scale {1}; it must be 1, because cell size comes from Voxel Size. The input is skipped."),
						FText::FromName(Settings->GridTransformAttribute), FText::FromString(Transform.GetScale3D().ToString())), InputIndex);
					continue;
				}
				Input.GridToWorld = FTransform(Transform.GetRotation(), Transform.GetLocation());
			}
		}
		Input.SortedTags = Inputs[InputIndex].Tags.Array();
		Input.SortedTags.Sort();
		Usable.Add(MoveTemp(Input));
	}

	if (bAnyMesh)
	{
		if ((Settings->MeshModes & static_cast<uint8>(EPCGVoxelRasterizeModes::Fill | EPCGVoxelRasterizeModes::Intersect | EPCGVoxelRasterizeModes::Surround)) == 0)
		{
			Fail(LOCTEXT("NoMeshModes", "Mesh Modes has none of Fill, Intersect and Surround turned on, and a DynMesh input needs at least one."));
			return true;
		}
		if (!(Settings->MeshTouchMargin > -0.5 && Settings->MeshTouchMargin <= 1.0))
		{
			Range(TEXT("Mesh Touch Margin"), Settings->MeshTouchMargin, LOCTEXT("RMargin", "above -0.5 and at most 1"));
			return true;
		}
		if (Settings->MeshSurroundCells < 1)
		{
			Range(TEXT("Mesh Surround Cells"), Settings->MeshSurroundCells, LOCTEXT("R1", "1 or greater"));
			return true;
		}
	}

	// ---- Groups: one per grid transform (and per tag set with Keep Tags Separate), in order of their first input ----
	const double LocationTolerance = Settings->GridMatchTolerance * VoxelSize.GetMin();
	TArray<TArray<int32>> Groups;
	for (int32 Index = 0; Index < Usable.Num(); ++Index)
	{
		TArray<int32>* Found = Groups.FindByPredicate([&](const TArray<int32>& Group)
		{
			const FVolumeSamplerInput& First = Usable[Group[0]];
			return VolumeSamplerSameGrid(First.GridToWorld, Usable[Index].GridToWorld, LocationTolerance)
				&& (!Settings->bKeepTagsSeparate || First.SortedTags == Usable[Index].SortedTags);
		});
		if (Found)
		{
			Found->Add(Index);
		}
		else
		{
			Groups.Add({ Index });
		}
	}

	const FBox VoxelBox(-VoxelSize * 0.5, VoxelSize * 0.5);
	const FVector HalfCell = VoxelSize * 0.5;
	/** An overlap ratio at or below this (a millionth of the cell) is two boxes touching, give or take rounding. */
	constexpr double TouchingOverlap = 1e-6;

	for (const TArray<int32>& Group : Groups)
	{
		const FTransform GridToWorld = Usable[Group[0]].GridToWorld;
		const FQuat GridRotation = GridToWorld.GetRotation();
		auto CellCenter = [&](const FIntVector& Cell) { return GridToWorld.TransformPositionNoScale(FVector(Cell) * VoxelSize); };
		auto InShape = [&](const FIntVector& Cell)
		{
			if (!BoundingShape)
			{
				return true;
			}
			FPCGPoint Unused;
			return BoundingShape->SamplePoint(FTransform(GridRotation, CellCenter(Cell)), VoxelBox, Unused, nullptr);
		};

		TMap<FIntVector, FVolumeSamplerCell> Cells;
		auto Offer = [&](const FIntVector& Cell, const FVolumeSamplerCell& Value)
		{
			if (!Cells.Contains(Cell) && InShape(Cell))
			{
				Cells.Add(Cell, Value);
			}
		};
		auto TooBig = [&](int32 InputIndex, int64 Count, const FText& What)
		{
			Fail(FText::Format(LOCTEXT("TooBig", "{0} spans {1} cells, over Max Cells ({2}). Use larger cells or raise Max Cells."),
				What, Count, Settings->MaxCells), InputIndex);
		};

		for (int32 Member = 0; Member < Group.Num(); ++Member)
		{
			const FVolumeSamplerInput& Input = Usable[Group[Member]];
			switch (Input.Kind)
			{
			case EVolumeSamplerInputKind::Volume:
			{
				const UPCGSpatialData* Volume = CastChecked<const UPCGSpatialData>(Input.Data);
				FBox Bounds = Volume->GetBounds();
				if (Bounds.IsValid && ShapeBounds.IsValid)
				{
					Bounds = PCGHelpers::OverlapBounds(Bounds, ShapeBounds);
				}
				if (!Bounds.IsValid)
				{
					break;
				}
				FIntVector Min, Max;
				VolumeSamplerCellRange(Bounds, GridToWorld, VoxelSize, Min, Max);
				const int64 Count = VolumeSamplerRangeCount(Min, Max);
				if (Count > Settings->MaxCells)
				{
					TooBig(Input.InputIndex, Count, LOCTEXT("VolumeWhat", "the volume's bounds"));
					break;
				}
				for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
					for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
						for (int32 X = Min.X; X <= Max.X; ++X)
						{
							const FIntVector Cell(X, Y, Z);
							if (Cells.Contains(Cell))
							{
								continue;
							}
							FPCGPoint Sample;
							if (Volume->SamplePoint(FTransform(GridRotation, CellCenter(Cell)), VoxelBox, Sample, nullptr))
							{
								FVolumeSamplerCell Value;
								Value.Member = Member;
								Value.Density = Sample.Density;
								Value.Color = Sample.Color;
								Offer(Cell, Value);
							}
						}
				break;
			}
			case EVolumeSamplerInputKind::Points:
			{
				const UPCGBasePointData* Points = CastChecked<const UPCGBasePointData>(Input.Data);
				const TConstPCGValueRange<FTransform> Transforms = Points->GetConstTransformValueRange();
				const TConstPCGValueRange<FVector> BoundsMins = Points->GetConstBoundsMinValueRange();
				const TConstPCGValueRange<FVector> BoundsMaxs = Points->GetConstBoundsMaxValueRange();
				const TConstPCGValueRange<float> Steepnesses = Points->GetConstSteepnessValueRange();
				const TConstPCGValueRange<float> Densities = Points->GetConstDensityValueRange();
				const TConstPCGValueRange<FVector4> Colors = Points->GetConstColorValueRange();
				TMap<FIntVector, FVolumeSamplerPointSums> Sums;
				bool bTooBig = false;
				for (int32 Point = 0; Point < Points->GetNumPoints() && !bTooBig; ++Point)
				{
					const FBox DensityBounds = PCGPointHelpers::GetLocalDensityBounds(Steepnesses[Point], BoundsMins[Point], BoundsMaxs[Point]);
					auto Contribute = [&](const FIntVector& Cell, double Contribution)
					{
						FVolumeSamplerPointSums& Cellsum = Sums.FindOrAdd(Cell);
						Cellsum.Sum += Contribution;
						Cellsum.Density += Densities[Point] * Contribution;
						Cellsum.Color += Colors[Point] * Contribution;
						if (Contribution > Cellsum.Max)
						{
							Cellsum.Max = Contribution;
							Cellsum.MaxPoint = Point;
						}
					};
					const FVector Extent = DensityBounds.GetExtent();
					if (!(Extent.X > 0.0 && Extent.Y > 0.0 && Extent.Z > 0.0))
					{
						// A box with no volume has no overlap to measure (the engine sampler fills nothing for it): it
						// fills the cell its centre is in.
						const FVector GridPosition = GridToWorld.InverseTransformPositionNoScale(Transforms[Point].TransformPosition(DensityBounds.GetCenter())) / VoxelSize;
						Contribute(FIntVector(FMath::RoundToInt32(GridPosition.X), FMath::RoundToInt32(GridPosition.Y), FMath::RoundToInt32(GridPosition.Z)), 1.0);
						continue;
					}
					// Candidate cells: every cell whose box meets the point's density box, found through its world box.
					const FBox WorldBox = DensityBounds.TransformBy(Transforms[Point]);
					FIntVector Min, Max;
					VolumeSamplerCellRange(WorldBox.ExpandBy(HalfCell.GetMax() * 1.7320508), GridToWorld, VoxelSize, Min, Max);
					const int64 Count = VolumeSamplerRangeCount(Min, Max);
					if (Count > Settings->MaxCells)
					{
						TooBig(Input.InputIndex, Count, FText::Format(LOCTEXT("PointWhat", "point {0}'s bounds"), Point));
						bTooBig = true;
						break;
					}
					for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
						for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
							for (int32 X = Min.X; X <= Max.X; ++X)
							{
								const FIntVector Cell(X, Y, Z);
								const FTransform Query(GridRotation, CellCenter(Cell));
								const double Contribution = VolumeSamplerVolumeOverlap(Transforms[Point], DensityBounds, VoxelBox, Query.ToMatrixNoScale().Inverse());
								// Rounding in a turned grid leaves touching boxes overlapping by a hair: that is still touching.
								if (Contribution > TouchingOverlap)
								{
									Contribute(Cell, Contribution);
								}
							}
				}
				if (bTooBig)
				{
					break;
				}
				for (const TPair<FIntVector, FVolumeSamplerPointSums>& Pair : Sums)
				{
					const FVolumeSamplerPointSums& Sum = Pair.Value;
					if (!(Sum.Sum > 0.0) || Sum.MaxPoint == INDEX_NONE)
					{
						continue;
					}
					// The engine's blend: density is the overlap-weighted sum, normalized when the overlaps add up past 1;
					// color is the overlap-weighted mean.
					FVolumeSamplerCell Value;
					Value.Member = Member;
					Value.SourcePoint = Sum.MaxPoint;
					Value.Density = static_cast<float>(Sum.Density * (Sum.Sum > 1.0 ? 1.0 / Sum.Sum : 1.0));
					Value.Color = Sum.Color / Sum.Sum;
					Offer(Pair.Key, Value);
				}
				break;
			}
			case EVolumeSamplerInputKind::Mesh:
			{
				const UPCGDynamicMeshData* MeshData = CastChecked<const UPCGDynamicMeshData>(Input.Data);
				if (!MeshData->GetDynamicMesh())
				{
					Fail(LOCTEXT("NoMesh", "the DynMesh data holds no mesh. It is skipped."), Input.InputIndex);
					break;
				}
				FPCGVoxelRasterizeMeshParams Params;
				Params.Modes = Settings->MeshModes;
				Params.TouchMargin = Settings->MeshTouchMargin;
				Params.SurroundCells = Settings->MeshSurroundCells;
				Params.SurroundNeighbors = Settings->MeshSurroundNeighbors;
				Params.MaxCells = Settings->MaxCells;
				const FTransform MeshToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, MeshData, Settings->bMeshInLocalSpace);
				FPCGVoxelRasterizeMeshResult Result;
				if (!PCGVoxelRasterize::RasterizeMesh(MeshData->GetDynamicMesh()->GetMeshRef(), MeshToWorld, VoxelSize, GridToWorld, Params, Result))
				{
					TooBig(Input.InputIndex, Result.BoxCount, LOCTEXT("MeshWhat", "the box of cells round the mesh"));
					break;
				}
				if (Result.UnbalancedRows > 0 && (Settings->MeshModes & static_cast<uint8>(EPCGVoxelRasterizeModes::Fill | EPCGVoxelRasterizeModes::Surround)))
				{
					PCGLog::LogWarningOnGraph(PCGVoxel::FormatError(Title, Input.InputIndex, FText::Format(
						LOCTEXT("OpenMesh", "{0} rows of cells cross the mesh's faces in more than out (the mesh is not closed), "
							"so Fill and Surround skip the rest of those rows. Close the mesh, or use Intersect only."), Result.UnbalancedRows)), Context);
				}
				FVolumeSamplerCell Value;
				Value.Member = Member;
				for (int32 Index = 0; Index < Result.Bits.Num(); ++Index)
				{
					if (Result.Bits[Index] & Params.Modes)
					{
						Offer(Result.Cell(Index), Value);
					}
				}
				break;
			}
			}
		}

		// ---- Output: the cells ordered Z, Y, X ----
		TArray<FIntVector> Order;
		Cells.GenerateKeyArray(Order);
		Algo::Sort(Order, &FPCGVoxelGrid::CellLess);
		const int32 NumOut = Order.Num();

		UPCGBasePointData* Out = PCGUtilsAsyncObjects::NewObject<UPCGPointArrayData>(Context);
		Out->SetNumPoints(NumOut);
		Out->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax
			| EPCGPointNativeProperties::Seed | EPCGPointNativeProperties::Density | EPCGPointNativeProperties::Color
			| EPCGPointNativeProperties::Steepness | EPCGPointNativeProperties::MetadataEntry);
		{
			TPCGValueRange<FTransform> OutTransforms = Out->GetTransformValueRange();
			TPCGValueRange<FVector> Mins = Out->GetBoundsMinValueRange();
			TPCGValueRange<FVector> Maxs = Out->GetBoundsMaxValueRange();
			TPCGValueRange<int32> Seeds = Out->GetSeedValueRange();
			TPCGValueRange<float> OutDensities = Out->GetDensityValueRange();
			TPCGValueRange<FVector4> OutColors = Out->GetColorValueRange();
			TPCGValueRange<float> OutSteepnesses = Out->GetSteepnessValueRange();
			TPCGValueRange<int64> Entries = Out->GetMetadataEntryValueRange();
			for (int32 P = 0; P < NumOut; ++P)
			{
				const FIntVector& Cell = Order[P];
				const FVolumeSamplerCell& Value = Cells[Cell];
				OutTransforms[P] = FTransform(GridRotation, CellCenter(Cell));
				Mins[P] = -HalfCell;
				Maxs[P] = HalfCell;
				Seeds[P] = PCGHelpers::ComputeSeed(Cell.X, Cell.Y, Cell.Z);
				OutDensities[P] = Value.Density;
				OutColors[P] = Value.Color;
				OutSteepnesses[P] = Settings->PointSteepness;
				Entries[P] = PCGInvalidEntryKey;
			}
		}
		PCGVoxelPointIO::MakeEntriesUnique(Out);

		// Point attributes: each cell filled from a point input takes the attributes of the point that overlaps it most.
		// An attribute name is created by the first point input that has it; a later input whose attribute of that name
		// has another type leaves it at its default on its cells.
		if (FPCGMetadataDomain* OutDomain = Out->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements))
		{
			const TConstPCGValueRange<int64> Entries = Out->GetConstMetadataEntryValueRange();
			for (int32 Member = 0; Member < Group.Num(); ++Member)
			{
				const FVolumeSamplerInput& Input = Usable[Group[Member]];
				if (Input.Kind != EVolumeSamplerInputKind::Points)
				{
					continue;
				}
				const UPCGBasePointData* From = CastChecked<const UPCGBasePointData>(Input.Data);
				const FPCGMetadataDomain* FromDomain = From->ConstMetadata() ? From->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
				if (!FromDomain)
				{
					continue;
				}
				TArray<FName> Names;
				TArray<EPCGMetadataTypes> Types;
				FromDomain->GetAttributes(Names, Types);
				TArray<TPair<const FPCGMetadataAttributeBase*, FPCGMetadataAttributeBase*>> Pairs;
				for (const FName Name : Names)
				{
					const FPCGMetadataAttributeBase* FromAttribute = FromDomain->GetConstAttribute(Name);
					if (!FromAttribute)
					{
						continue;
					}
					FPCGMetadataAttributeBase* ToAttribute = OutDomain->GetMutableAttribute(Name);
					if (!ToAttribute)
					{
						ToAttribute = OutDomain->CopyAttribute(FromAttribute, Name, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false);
					}
					if (ToAttribute && ToAttribute->GetTypeId() == FromAttribute->GetTypeId())
					{
						Pairs.Emplace(FromAttribute, ToAttribute);
					}
				}
				if (Pairs.IsEmpty())
				{
					continue;
				}
				const TConstPCGValueRange<int64> FromEntries = From->GetConstMetadataEntryValueRange();
				for (int32 P = 0; P < NumOut; ++P)
				{
					const FVolumeSamplerCell& Value = Cells[Order[P]];
					if (Value.Member != Member || Value.SourcePoint == INDEX_NONE)
					{
						continue;
					}
					for (const TPair<const FPCGMetadataAttributeBase*, FPCGMetadataAttributeBase*>& Pair : Pairs)
					{
						Pair.Value->SetValue(Entries[P], Pair.Key, FromEntries[Value.SourcePoint]);
					}
				}
			}
		}

		// @Data: every joined input's attributes (the earliest input's value wins a shared name), then the grid.
		if (FPCGMetadataDomain* DataDomain = PCGUtilsDataDomain::GetMutableDataDomain(Out))
		{
			const FName Excluded[] = { Settings->VoxelSizeAttribute, Settings->GridTransformAttribute };
			for (int32 Member = Group.Num() - 1; Member >= 0; --Member)
			{
				PCGUtilsDataDomain::CopyDataAttributes(Usable[Group[Member]].Data, *DataDomain, Excluded);
			}
			PCGUtilsDataDomain::WriteValue(*DataDomain, Settings->VoxelSizeAttribute, VoxelSize);
			PCGUtilsDataDomain::WriteValue(*DataDomain, Settings->GridTransformAttribute, GridToWorld);
		}

		// Tags: every joined input's tags (with Keep Tags Separate they are the same set).
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef();
		Output.Data = Out;
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
		for (const int32 Index : Group)
		{
			Output.Tags.Append(Inputs[Usable[Index].InputIndex].Tags);
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
