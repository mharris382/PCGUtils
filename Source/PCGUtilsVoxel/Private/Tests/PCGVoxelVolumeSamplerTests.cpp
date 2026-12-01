// Copyright Max Harris
//
// Voxel | Volume Sampler (Volume, point and DynMesh data onto voxel grids), and Voxel | Boolean's missing operand and
// selector outputs.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGVolumeData.h"
#include "Elements/PCGVolumeSampler.h"
#include "Elements/PCGVoxelBoolean.h"
#include "Elements/PCGVoxelRasterize.h"
#include "Elements/PCGVoxelVolumeSampler.h"
#include "Helpers/PCGHelpers.h"
#include "PCGParamData.h"
#include "PCGVoxelTestHelpers.h"
#include "Voxel/PCGVoxelGrid.h"

namespace PCGVoxelVolumeSamplerTests
{
	using namespace PCGVoxelTestHelpers;

	struct FSamplerInput
	{
		const UPCGData* Data = nullptr;
		TArray<FString> Tags;
	};

	/** Runs an element on settings plus (pin, data, tags) inputs. */
	template <typename TElement>
	TArray<FPCGTaggedData> RunTagged(UPCGSettings* Settings, const TArray<TPair<FName, FSamplerInput>>& Inputs)
	{
		struct FExposedSamplerElement : TElement
		{
			using TElement::ExecuteInternal;
		};
		FPCGContext Context;
		Context.InputData.TaggedData.Emplace_GetRef().Data = Settings;
		for (const TPair<FName, FSamplerInput>& Input : Inputs)
		{
			FPCGTaggedData& Tagged = Context.InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Input.Value.Data;
			Tagged.Pin = Input.Key;
			Tagged.Tags.Append(Input.Value.Tags);
		}
		FExposedSamplerElement().ExecuteInternal(&Context);
		return Context.OutputData.TaggedData;
	}

	UPCGVoxelVolumeSamplerSettings* Sampler()
	{
		UPCGVoxelVolumeSamplerSettings* Settings = NewObject<UPCGVoxelVolumeSamplerSettings>();
		Settings->bMeshInLocalSpace = false;
		return Settings;
	}

	TArray<FPCGTaggedData> Sample(UPCGVoxelVolumeSamplerSettings* Settings, const TArray<FSamplerInput>& Inputs)
	{
		TArray<TPair<FName, FSamplerInput>> Pinned;
		for (const FSamplerInput& Input : Inputs)
		{
			Pinned.Add({ PCGPinConstants::DefaultInputLabel, Input });
		}
		return RunTagged<FPCGVoxelVolumeSamplerElement>(Settings, Pinned);
	}

	TArray<FPCGTaggedData> OnPin(const TArray<FPCGTaggedData>& Outputs, FName Pin)
	{
		return Outputs.FilterByPredicate([Pin](const FPCGTaggedData& Output) { return Output.Pin == Pin; });
	}

	const UPCGBasePointData* SampledPoints(const TArray<FPCGTaggedData>& Outputs, int32 Index = 0)
	{
		return Outputs.IsValidIndex(Index) ? Cast<UPCGBasePointData>(Outputs[Index].Data) : nullptr;
	}

	/** The cells of a voxel set read with default settings, and the point filling each; empty when it is not a voxel set. */
	TMap<FIntVector, int32> SampledCells(const UPCGBasePointData* Points)
	{
		TMap<FIntVector, int32> Cells;
		FPCGVoxelGrid Grid;
		FPCGContext Context;
		if (Points && FPCGVoxelGrid::Build(&Context, Points, FPCGVoxelGridReadSettings(), FText::GetEmpty(), 0, Grid))
		{
			for (int32 Index = 0; Index < Grid.NumCells(); ++Index)
			{
				Cells.Add(Grid.Cells[Index], Grid.CellPoint[Index]);
			}
		}
		return Cells;
	}

	TSet<FIntVector> CellSet(const TMap<FIntVector, int32>& Cells)
	{
		TSet<FIntVector> Out;
		for (const TPair<FIntVector, int32>& Pair : Cells)
		{
			Out.Add(Pair.Key);
		}
		return Out;
	}

	template <typename T>
	bool ReadDataValue(const UPCGData* Data, FName Name, T& OutValue)
	{
		const FPCGMetadataDomain* Domain = Data && Data->ConstMetadata() ? Data->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttributeBase* Base = Domain ? Domain->GetConstAttribute(Name) : nullptr;
		if (!Base || Base->GetTypeId() != PCG::Private::MetadataTypes<T>::Id)
		{
			return false;
		}
		OutValue = static_cast<const FPCGMetadataAttribute<T>*>(Base)->GetValueFromItemKey(PCGFirstEntryKey);
		return true;
	}

	template <typename T>
	T SampledValue(const UPCGBasePointData* Points, FName Name, int32 Index, T Default)
	{
		const FPCGMetadataDomain* Domain = Points && Index >= 0 ? Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
		const FPCGMetadataAttributeBase* Base = Domain ? Domain->GetConstAttribute(Name) : nullptr;
		if (!Base || Base->GetTypeId() != PCG::Private::MetadataTypes<T>::Id)
		{
			return Default;
		}
		return static_cast<const FPCGMetadataAttribute<T>*>(Base)->GetValueFromItemKey(Points->GetConstMetadataEntryValueRange()[Index]);
	}

	UPCGVolumeData* MakeVolume(const FBox& Box)
	{
		UPCGVolumeData* Volume = NewObject<UPCGVolumeData>();
		Volume->Initialize(Box);
		return Volume;
	}

	/** Points at Positions with bounds +-HalfExtent, the given steepness, and an int32 'Tag' attribute = TagValue + index. */
	UPCGPointArrayData* MakeBoxPoints(const TArray<FVector>& Positions, const FVector& HalfExtent, float Steepness, int32 TagValue)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Positions.Num());
		Points->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGMetadataDomain* Elements = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int32>* Tag = Elements->CreateAttribute<int32>(TEXT("Tag"), -1, false);
		TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange();
		TPCGValueRange<FVector> Mins = Points->GetBoundsMinValueRange();
		TPCGValueRange<FVector> Maxs = Points->GetBoundsMaxValueRange();
		TPCGValueRange<float> Steepnesses = Points->GetSteepnessValueRange();
		TPCGValueRange<float> Densities = Points->GetDensityValueRange();
		TPCGValueRange<int64> Keys = Points->GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			Transforms[Index] = FTransform(Positions[Index]);
			Mins[Index] = -HalfExtent;
			Maxs[Index] = HalfExtent;
			Steepnesses[Index] = Steepness;
			Densities[Index] = 1.0f;
			Keys[Index] = Elements->AddEntry();
			Tag->SetValue(Keys[Index], TagValue + Index);
		}
		return Points;
	}

	void SetGridTransform(UPCGData* Data, const FTransform& Transform)
	{
		PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(Data), TEXT("VoxelGridTransform"), Transform);
	}

	UPCGDynamicMeshData* SamplerBoxMesh(const FVector& Center, const FVector& Extents)
	{
		UE::Geometry::FMinimalBoxMeshGenerator Generator;
		Generator.Box = UE::Geometry::FOrientedBox3d(Center, Extents);
		Generator.Generate();
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(UE::Geometry::FDynamicMesh3(&Generator));
		return Data;
	}

	/** World positions of a point set, rounded to the unit, for comparing two samplers' outputs. */
	TSet<FIntVector> RoundedPositions(const UPCGBasePointData* Points)
	{
		TSet<FIntVector> Out;
		if (Points)
		{
			for (const FTransform& Transform : Points->GetConstTransformValueRange())
			{
				const FVector P = Transform.GetLocation();
				Out.Add(FIntVector(FMath::RoundToInt32(P.X), FMath::RoundToInt32(P.Y), FMath::RoundToInt32(P.Z)));
			}
		}
		return Out;
	}

	TArray<FPCGTaggedData> BooleanWith(UPCGVoxelBooleanSettings* Settings, const UPCGData* In, const UPCGData* Operand)
	{
		TArray<TPair<FName, FSamplerInput>> Inputs = { { PCGPinConstants::DefaultInputLabel, FSamplerInput{ In, { TEXT("InTag") } } } };
		if (Operand)
		{
			Inputs.Add({ PCGVoxelBooleanPins::Operand, FSamplerInput{ Operand, {} } });
		}
		return RunTagged<FPCGVoxelBooleanElement>(Settings, Inputs);
	}

	const UPCGVoxelBooleanSelectorData* SelectorTagged(const TArray<FPCGTaggedData>& Outputs, const TCHAR* Tag)
	{
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (Output.Pin == PCGVoxelSelectorPins::SelectorLabel && Output.Tags.Contains(Tag))
			{
				return Cast<UPCGVoxelBooleanSelectorData>(Output.Data);
			}
		}
		return nullptr;
	}

	/** Which of Cells a selector picks, prepared against the grid of Points. */
	TSet<FIntVector> Picked(const UPCGVoxelSelectorData* Selector, const UPCGBasePointData* Points, const TArray<FIntVector>& Cells)
	{
		TSet<FIntVector> Out;
		FPCGVoxelGrid Grid;
		FPCGContext Context;
		if (!Selector || !FPCGVoxelGrid::Build(&Context, Points, FPCGVoxelGridReadSettings(), FText::GetEmpty(), 0, Grid))
		{
			return Out;
		}
		const TSharedPtr<FPCGVoxelSelectorOperation> Operation = Selector->CreateOperation(&Context, Grid);
		for (const FIntVector& Cell : Cells)
		{
			if (Operation && Operation->Test(Cell))
			{
				Out.Add(Cell);
			}
		}
		return Out;
	}

	TArray<FIntVector> RowCells(int32 From, int32 To)
	{
		TArray<FIntVector> Cells;
		for (int32 X = From; X <= To; ++X)
		{
			Cells.Add(FIntVector(X, 0, 0));
		}
		return Cells;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelVolumeSamplerMixedTest,
	"PCGUtils.Voxel.VolumeSampler.MixedInputsOneGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelVolumeSamplerMixedTest::RunTest(const FString&)
{
	using namespace PCGVoxelVolumeSamplerTests;

	// A volume over cells 0..1 on X, a point on cell 5 (and one on cell 1, already the volume's), a mesh over cells 8..9.
	UPCGVolumeData* Volume = MakeVolume(FBox(FVector(-10.0), FVector(110.0, 10.0, 10.0)));
	UPCGPointArrayData* Points = MakeBoxPoints({ FVector(500.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0) }, FVector(50.0), 1.0f, 10);
	UPCGDynamicMeshData* Mesh = SamplerBoxMesh(FVector(850.0, 0.0, 0.0), FVector(80.0, 40.0, 40.0));
	PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(Points), TEXT("FromPoints"), 7);

	const TArray<FPCGTaggedData> Outputs = Sample(Sampler(), { { Volume, { TEXT("V") } }, { Points, { TEXT("P") } }, { Mesh, { TEXT("M") } } });
	TestEqual(TEXT("Mixed inputs on the world grid make one voxel set"), Outputs.Num(), 1);
	const UPCGBasePointData* Out = SampledPoints(Outputs);
	const TMap<FIntVector, int32> Cells = SampledCells(Out);
	const TSet<FIntVector> Expected = { FIntVector(0, 0, 0), FIntVector(1, 0, 0), FIntVector(5, 0, 0), FIntVector(8, 0, 0), FIntVector(9, 0, 0) };
	TestTrue(TEXT("Cells are the volume's, the points' and the mesh's"), CellSet(Cells).Num() == Expected.Num() && CellSet(Cells).Includes(Expected));
	TestEqual(TEXT("One point per cell"), Out ? Out->GetNumPoints() : -1, Expected.Num());

	FVector Size = FVector::ZeroVector;
	TestTrue(TEXT("@Data.VoxelSize is written"), ReadDataValue<FVector>(Out, TEXT("VoxelSize"), Size) && Size.Equals(FVector(100.0)));
	FTransform GridTransform;
	TestTrue(TEXT("@Data.VoxelGridTransform is written (identity)"), ReadDataValue<FTransform>(Out, TEXT("VoxelGridTransform"), GridTransform)
		&& GridTransform.Equals(FTransform::Identity));
	int32 FromPoints = 0;
	TestTrue(TEXT("A joined input's @Data carries over"), ReadDataValue<int32>(Out, TEXT("FromPoints"), FromPoints) && FromPoints == 7);
	TestTrue(TEXT("Tags of every joined input"), Outputs.Num() == 1 && Outputs[0].Tags.Contains(TEXT("V")) && Outputs[0].Tags.Contains(TEXT("P"))
		&& Outputs[0].Tags.Contains(TEXT("M")));

	TestEqual(TEXT("A point's cell takes that point's attributes"), SampledValue<int32>(Out, TEXT("Tag"), Cells.FindRef(FIntVector(5, 0, 0)), -9), 10);
	TestEqual(TEXT("A cell the earlier volume filled is the volume's (attribute default), not the later point's"),
		SampledValue<int32>(Out, TEXT("Tag"), Cells.FindRef(FIntVector(1, 0, 0)), -9), -1);

	if (Out)
	{
		const int32 Index = Cells.FindRef(FIntVector(5, 0, 0));
		TestTrue(TEXT("Cell centres are Index * Voxel Size"), Out->GetConstTransformValueRange()[Index].GetLocation().Equals(FVector(500.0, 0.0, 0.0)));
		TestTrue(TEXT("Bounds are the cell"), Out->GetConstBoundsMaxValueRange()[Index].Equals(FVector(50.0)));
		TestEqual(TEXT("Steepness is Point Steepness"), Out->GetConstSteepnessValueRange()[Index], 1.0f);
		TestEqual(TEXT("Seeds as the engine sampler"), Out->GetConstSeedValueRange()[Index], PCGHelpers::ComputeSeed(5, 0, 0));
	}

	// Unsupported data names its index and type.
	AddExpectedError(TEXT("input 1: the input is PCGParamData"), EAutomationExpectedErrorFlags::Contains, 1, false);
	const TArray<FPCGTaggedData> WithParams = Sample(Sampler(), { { Volume, {} }, { NewObject<UPCGParamData>(), {} } });
	TestEqual(TEXT("The unsupported input is skipped, the rest sampled"), WithParams.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelVolumeSamplerGridsTest,
	"PCGUtils.Voxel.VolumeSampler.GridsAndTags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelVolumeSamplerGridsTest::RunTest(const FString&)
{
	using namespace PCGVoxelVolumeSamplerTests;

	// Grid A is moved by (1000, 0, 0) and turned 90 degrees about Z; grid B is moved by (0, 2000, 0).
	const FTransform GridA(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 0.0, 0.0));
	const FTransform GridB(FVector(0.0, 2000.0, 0.0));
	UPCGVolumeData* VolumeA = MakeVolume(FBox(FVector(990.0, -10.0, -10.0), FVector(1010.0, 110.0, 10.0)));
	SetGridTransform(VolumeA, GridA);
	UPCGPointArrayData* PointsA = MakeBoxPoints({ GridA.TransformPosition(FVector(300.0, 0.0, 0.0)) }, FVector(50.0), 1.0f, 0);
	SetGridTransform(PointsA, GridA);
	UPCGPointArrayData* PointsB = MakeBoxPoints({ GridB.TransformPosition(FVector(0.0, 0.0, 100.0)) }, FVector(50.0), 1.0f, 100);
	SetGridTransform(PointsB, GridB);

	const TArray<FPCGTaggedData> Outputs = Sample(Sampler(), { { VolumeA, {} }, { PointsA, {} }, { PointsB, {} } });
	TestEqual(TEXT("Two grid transforms among the inputs make two voxel sets"), Outputs.Num(), 2);
	FTransform ReadA, ReadB;
	TestTrue(TEXT("The first set is on grid A"), ReadDataValue<FTransform>(SampledPoints(Outputs, 0), TEXT("VoxelGridTransform"), ReadA) && ReadA.Equals(GridA, 1e-3));
	TestTrue(TEXT("The second set is on grid B"), ReadDataValue<FTransform>(SampledPoints(Outputs, 1), TEXT("VoxelGridTransform"), ReadB) && ReadB.Equals(GridB, 1e-3));
	const TSet<FIntVector> CellsA = CellSet(SampledCells(SampledPoints(Outputs, 0)));
	// Grid A is turned 90 degrees: grid +X runs along world +Y, so the volume (world Y -10..110) covers grid cells 0 and 1 on X.
	TestTrue(TEXT("Grid A holds the volume's two cells and point A's cell"), CellsA.Num() == 3 && CellsA.Contains(FIntVector(0, 0, 0))
		&& CellsA.Contains(FIntVector(1, 0, 0)) && CellsA.Contains(FIntVector(3, 0, 0)));
	const TSet<FIntVector> CellsB = CellSet(SampledCells(SampledPoints(Outputs, 1)));
	TestTrue(TEXT("Grid B holds point B's cell"), CellsB.Num() == 1 && CellsB.Contains(FIntVector(0, 0, 1)));

	{
		UPCGVoxelVolumeSamplerSettings* Settings = Sampler();
		Settings->bUseInputGridTransform = false;
		TestEqual(TEXT("Use Input Grid Transform off: one set on the node's grid"), Sample(Settings, { { VolumeA, {} }, { PointsA, {} }, { PointsB, {} } }).Num(), 1);
	}

	// Keep Tags Separate: tags {A}, {A, X}, {X, A}, {} on one grid.
	UPCGPointArrayData* P0 = MakeBoxPoints({ FVector(0.0) }, FVector(50.0), 1.0f, 0);
	UPCGPointArrayData* P1 = MakeBoxPoints({ FVector(100.0, 0.0, 0.0) }, FVector(50.0), 1.0f, 0);
	UPCGPointArrayData* P2 = MakeBoxPoints({ FVector(200.0, 0.0, 0.0) }, FVector(50.0), 1.0f, 0);
	UPCGPointArrayData* P3 = MakeBoxPoints({ FVector(300.0, 0.0, 0.0) }, FVector(50.0), 1.0f, 0);
	const TArray<FSamplerInput> Tagged = { { P0, { TEXT("A") } }, { P1, { TEXT("A"), TEXT("X") } }, { P2, { TEXT("X"), TEXT("A") } }, { P3, {} } };
	{
		const TArray<FPCGTaggedData> Joined = Sample(Sampler(), Tagged);
		TestEqual(TEXT("Keep Tags Separate off: one set"), Joined.Num(), 1);
		TestTrue(TEXT("... with the union of the tags"), Joined.Num() == 1 && Joined[0].Tags.Num() == 2);
		TestEqual(TEXT("... and all four cells"), SampledCells(SampledPoints(Joined)).Num(), 4);
	}
	{
		UPCGVoxelVolumeSamplerSettings* Settings = Sampler();
		Settings->bKeepTagsSeparate = true;
		const TArray<FPCGTaggedData> Separate = Sample(Settings, Tagged);
		TestEqual(TEXT("Keep Tags Separate on: one set per tag set ({A}, {A, X}, {})"), Separate.Num(), 3);
		TestTrue(TEXT("Identical tag sets in any order are joined"), Separate.Num() == 3 && SampledCells(SampledPoints(Separate, 1)).Num() == 2
			&& Separate[1].Tags.Contains(TEXT("X")));
		TestTrue(TEXT("No tags only joins no tags"), Separate.Num() == 3 && Separate[2].Tags.IsEmpty() && SampledCells(SampledPoints(Separate, 2)).Num() == 1);
	}

	// A grid transform with scale fails that input, naming it.
	{
		UPCGPointArrayData* Scaled = MakeBoxPoints({ FVector(0.0) }, FVector(50.0), 1.0f, 0);
		SetGridTransform(Scaled, FTransform(FQuat::Identity, FVector::ZeroVector, FVector(2.0)));
		AddExpectedError(TEXT("input 0: @Data.VoxelGridTransform (Grid Transform Attribute) has scale"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestEqual(TEXT("A scaled grid transform skips its input"), Sample(Sampler(), { { Scaled, {} } }).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelVolumeSamplerParityTest,
	"PCGUtils.Voxel.VolumeSampler.Parity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelVolumeSamplerParityTest::RunTest(const FString&)
{
	using namespace PCGVoxelVolumeSamplerTests;

	// Volume data: the same cells as the engine's Volume Sampler, at the same places.
	{
		UPCGVolumeData* Volume = MakeVolume(FBox(FVector(-120.0, 0.0, 30.0), FVector(260.0, 300.0, 410.0)));
		// No context: the engine then samples on this thread (a bare context has no tasks to run on and samples nothing).
		PCGVolumeSampler::FVolumeSamplerParams Params;
		Params.VoxelSize = FVector(100.0);
		const UPCGBasePointData* Engine = PCGVolumeSampler::SampleVolume(nullptr, UPCGPointArrayData::StaticClass(), Params, Volume);
		const UPCGBasePointData* Ours = SampledPoints(Sample(Sampler(), { { Volume, {} } }));
		const TSet<FIntVector> EnginePositions = RoundedPositions(Engine);
		const TSet<FIntVector> OurPositions = RoundedPositions(Ours);
		TestTrue(TEXT("Volume: the engine sampler made cells"), EnginePositions.Num() > 0);
		TestTrue(TEXT("Volume: same cell centres as the engine's Volume Sampler"), EnginePositions.Num() == OurPositions.Num() && EnginePositions.Includes(OurPositions));
	}

	// Point data: voxel-like points (cell-sized, steepness 1) and a big point covering 2 x 2 x 1 cells.
	{
		UPCGPointArrayData* Points = MakeBoxPoints({ FVector(0.0), FVector(100.0, 0.0, 0.0), FVector(250.0, 50.0, 0.0) }, FVector(50.0), 1.0f, 0);
		Points->GetBoundsMaxValueRange()[2] = FVector(100.0, 100.0, 50.0);
		Points->GetBoundsMinValueRange()[2] = FVector(-100.0, -100.0, -50.0);
		// No context: the engine then samples on this thread (a bare context has no tasks to run on and samples nothing).
		PCGVolumeSampler::FVolumeSamplerParams Params;
		Params.VoxelSize = FVector(100.0);
		const UPCGBasePointData* Engine = PCGVolumeSampler::SampleVolume(nullptr, UPCGPointArrayData::StaticClass(), Params, Points);
		const UPCGBasePointData* Ours = SampledPoints(Sample(Sampler(), { { Points, {} } }));
		const TSet<FIntVector> EnginePositions = RoundedPositions(Engine);
		TestEqual(TEXT("Points: the engine sampler fills 2 + 4 cells"), EnginePositions.Num(), 6);
		TestTrue(TEXT("Points: same cells as the engine's Volume Sampler"), EnginePositions.Num() == RoundedPositions(Ours).Num() && EnginePositions.Includes(RoundedPositions(Ours)));
		const TMap<FIntVector, int32> Cells = SampledCells(Ours);
		TestEqual(TEXT("Points: the big point's cells take its attributes"), SampledValue<int32>(Ours, TEXT("Tag"), Cells.FindRef(FIntVector(3, 1, 0)), -9), 2);
	}

	// A point smaller than a cell fills the cell it is in (the engine fills nothing when no cell centre is inside the data's bounds).
	{
		UPCGPointArrayData* Small = MakeBoxPoints({ FVector(30.0, 0.0, 0.0) }, FVector(5.0), 1.0f, 0);
		const TSet<FIntVector> Cells = CellSet(SampledCells(SampledPoints(Sample(Sampler(), { { Small, {} } }))));
		TestTrue(TEXT("A small point fills its own cell"), Cells.Num() == 1 && Cells.Contains(FIntVector(0, 0, 0)));
	}

	// DynMesh data: exactly what Voxel | Rasterize makes from it with the same settings.
	{
		UPCGDynamicMeshData* Mesh = SamplerBoxMesh(FVector(160.0, 40.0, 75.0), FVector(230.0, 140.0, 95.0));
		UPCGVoxelRasterizeSettings* Rasterizer = NewObject<UPCGVoxelRasterizeSettings>();
		Rasterizer->bMeshInLocalSpace = false;
		const TArray<FPCGTaggedData> Rasterized = Run<FPCGVoxelRasterizeElement>(Rasterizer, { { PCGPinConstants::DefaultInputLabel, Mesh } });
		const TSet<FIntVector> RasterCells = CellSet(SampledCells(SampledPoints(Rasterized)));
		const TSet<FIntVector> SampledMeshCells = CellSet(SampledCells(SampledPoints(Sample(Sampler(), { { Mesh, {} } }))));
		TestTrue(TEXT("DynMesh: Rasterize made cells"), RasterCells.Num() > 0);
		TestTrue(TEXT("DynMesh: the same cells as Voxel | Rasterize"), RasterCells.Num() == SampledMeshCells.Num() && RasterCells.Includes(SampledMeshCells));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelBooleanMissingOperandTest,
	"PCGUtils.Voxel.Boolean.MissingOperand",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelBooleanMissingOperandTest::RunTest(const FString&)
{
	using namespace PCGVoxelVolumeSamplerTests;

	const UPCGData* Row = MakeVoxels(Block(3, 1, 1));
	for (const EPCGVoxelBooleanOperation Operation : { EPCGVoxelBooleanOperation::Union, EPCGVoxelBooleanOperation::Intersect, EPCGVoxelBooleanOperation::Subtract })
	{
		const FString Name = UEnum::GetDisplayValueAsText(Operation).ToString();
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		Settings->Operation = Operation;
		const TArray<FPCGTaggedData> Outputs = BooleanWith(Settings, Row, nullptr);
		TestEqual(*FString::Printf(TEXT("%s, no operand: one output"), *Name), Outputs.Num(), 1);
		TestTrue(*FString::Printf(TEXT("%s, no operand: In passes through as it is"), *Name), Outputs.Num() == 1 && Outputs[0].Data == Row
			&& Outputs[0].Pin == PCGPinConstants::DefaultOutputLabel && Outputs[0].Tags.Contains(TEXT("InTag")));
	}

	// An Operand that is there but empty is a real operand: Intersect empties In, Subtract keeps it.
	{
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		Settings->Operation = EPCGVoxelBooleanOperation::Intersect;
		TestEqual(TEXT("Intersect with an empty Operand set leaves no cells"),
			SampledCells(SampledPoints(BooleanWith(Settings, Row, MakeVoxels({})))).Num(), 0);
	}

	// Selectors with no operand: still output, empty.
	{
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		Settings->bOutputSelectors = true;
		const TArray<FPCGTaggedData> Outputs = BooleanWith(Settings, Row, nullptr);
		TestEqual(TEXT("No operand with selectors: Out plus two selectors"), Outputs.Num(), 3);
		const UPCGVoxelBooleanSelectorData* Overlap = SelectorTagged(Outputs, TEXT("Overlapping"));
		const UPCGVoxelBooleanSelectorData* Effected = SelectorTagged(Outputs, TEXT("Effected"));
		TestTrue(TEXT("No operand: both selectors are there"), Overlap && Effected);
		TestEqual(TEXT("No operand: the Overlapping selector selects nothing"), Picked(Overlap, SampledPoints(Outputs), RowCells(-1, 3)).Num(), 0);
		TestEqual(TEXT("No operand: the Effected selector selects nothing"), Picked(Effected, SampledPoints(Outputs), RowCells(-1, 3)).Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelBooleanSelectorsTest,
	"PCGUtils.Voxel.Boolean.Selectors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelBooleanSelectorsTest::RunTest(const FString&)
{
	using namespace PCGVoxelVolumeSamplerTests;

	const UPCGData* Row = MakeVoxels(Block(5, 1, 1));
	auto Run = [&](EPCGVoxelBooleanOperation Operation, const UPCGData* Operand)
	{
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		Settings->Operation = Operation;
		Settings->bOutputSelectors = true;
		return BooleanWith(Settings, Row, Operand);
	};
	const TArray<FIntVector> Probe = RowCells(-2, 7);

	{
		const TArray<FPCGTaggedData> Outputs = Run(EPCGVoxelBooleanOperation::Subtract, MakeVoxels({ FIntVector(2, 0, 0) }));
		const UPCGBasePointData* Out = SampledPoints(OnPin(Outputs, PCGPinConstants::DefaultOutputLabel));
		TestEqual(TEXT("Subtract: the selector pin carries two selectors"), OnPin(Outputs, PCGVoxelSelectorPins::SelectorLabel).Num(), 2);
		TestTrue(TEXT("Subtract: Overlapping is the cut cell"), Picked(SelectorTagged(Outputs, TEXT("Overlapping")), Out, Probe).Array() == TArray<FIntVector>{ FIntVector(2, 0, 0) });
		const TSet<FIntVector> Walls = Picked(SelectorTagged(Outputs, TEXT("Effected")), Out, Probe);
		TestTrue(TEXT("Subtract: Effected is the cavity walls (cells 1 and 3)"), Walls.Num() == 2 && Walls.Contains(FIntVector(1, 0, 0)) && Walls.Contains(FIntVector(3, 0, 0)));
		TestTrue(TEXT("Selectors carry In's tags"), OnPin(Outputs, PCGVoxelSelectorPins::SelectorLabel).Num() == 2
			&& OnPin(Outputs, PCGVoxelSelectorPins::SelectorLabel)[0].Tags.Contains(TEXT("InTag")));
	}
	{
		const TArray<FPCGTaggedData> Outputs = Run(EPCGVoxelBooleanOperation::Intersect, MakeVoxels({ FIntVector(1, 0, 0), FIntVector(2, 0, 0), FIntVector(3, 0, 0) }));
		const UPCGBasePointData* Out = SampledPoints(OnPin(Outputs, PCGPinConstants::DefaultOutputLabel));
		TestEqual(TEXT("Intersect: Overlapping is the 3 shared cells"), Picked(SelectorTagged(Outputs, TEXT("Overlapping")), Out, Probe).Num(), 3);
		const TSet<FIntVector> Surface = Picked(SelectorTagged(Outputs, TEXT("Effected")), Out, Probe);
		TestTrue(TEXT("Intersect: Effected is the new surface (cells 1 and 3)"), Surface.Num() == 2 && Surface.Contains(FIntVector(1, 0, 0)) && Surface.Contains(FIntVector(3, 0, 0)));
	}
	{
		const TArray<FPCGTaggedData> Outputs = Run(EPCGVoxelBooleanOperation::Union, MakeVoxels({ FIntVector(4, 0, 0), FIntVector(5, 0, 0), FIntVector(6, 0, 0) }));
		const UPCGBasePointData* Out = SampledPoints(OnPin(Outputs, PCGPinConstants::DefaultOutputLabel));
		TestTrue(TEXT("Union: Overlapping is the shared cell 4"), Picked(SelectorTagged(Outputs, TEXT("Overlapping")), Out, Probe).Array() == TArray<FIntVector>{ FIntVector(4, 0, 0) });
		const TSet<FIntVector> Added = Picked(SelectorTagged(Outputs, TEXT("Effected")), Out, Probe);
		TestTrue(TEXT("Union: Effected is the added cells 5 and 6"), Added.Num() == 2 && Added.Contains(FIntVector(5, 0, 0)) && Added.Contains(FIntVector(6, 0, 0)));

		// Prepared against another grid (shifted by a whole cell), the same world cells are picked.
		UPCGPointArrayData* Shifted = MakeVoxels({ FIntVector(0) });
		TPCGValueRange<FTransform> Transforms = Shifted->GetTransformValueRange();
		Transforms[0].AddToTranslation(FVector(100.0, 0.0, 0.0));
		SetGridTransform(Shifted, FTransform(FVector(100.0, 0.0, 0.0)));
		const TSet<FIntVector> OnShifted = Picked(SelectorTagged(Outputs, TEXT("Effected")), Shifted, Probe);
		TestTrue(TEXT("Another grid: the added cells are 4 and 5 on a grid one cell over"), OnShifted.Num() == 2
			&& OnShifted.Contains(FIntVector(4, 0, 0)) && OnShifted.Contains(FIntVector(5, 0, 0)));
	}
	{
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		Settings->bOutputSelectors = true;
		Settings->bOverlappingSelector = false;
		Settings->EffectedSelectorTag = NAME_None;
		const TArray<FPCGTaggedData> Outputs = BooleanWith(Settings, Row, MakeVoxels({ FIntVector(2, 0, 0) }));
		const TArray<FPCGTaggedData> Selectors = OnPin(Outputs, PCGVoxelSelectorPins::SelectorLabel);
		TestTrue(TEXT("Only the enabled region, without a category tag when its tag is None"), Selectors.Num() == 1
			&& !Selectors[0].Tags.Contains(TEXT("Effected")) && !Selectors[0].Tags.Contains(TEXT("Overlapping")));
	}
	{
		UPCGVoxelBooleanSettings* Settings = NewObject<UPCGVoxelBooleanSettings>();
		const TArray<FPCGTaggedData> Outputs = BooleanWith(Settings, Row, MakeVoxels({ FIntVector(2, 0, 0) }));
		TestEqual(TEXT("Output Selectors off (default): no selectors"), OnPin(Outputs, PCGVoxelSelectorPins::SelectorLabel).Num(), 0);
	}
	return true;
}

#endif
