// Copyright Max Harris
//
// Voxel | Pack Points: each cell claimed once, Max Radius respected, metadata kept, and part-way boxes never overlap.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Elements/PCGVoxelPackPoints.h"
#include "Math/RandomStream.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGVoxelTestHelpers.h"

namespace PCGVoxelPackPointsTests
{
	using namespace PCGVoxelTestHelpers;

	/** Loose points at the given locations (and rotations), each with an 'Id' equal to its index. */
	UPCGPointArrayData* MakeLoose(const TArray<FVector>& Locations, const TArray<FQuat>* Rotations = nullptr)
	{
		TArray<FIntVector> Dummy;
		Dummy.SetNum(Locations.Num());
		for (int32 I = 0; I < Dummy.Num(); ++I)
		{
			Dummy[I] = FIntVector(I * 10, 0, 0);
		}
		UPCGPointArrayData* Points = MakeVoxels(Dummy);
		auto Transforms = Points->GetTransformValueRange();
		for (int32 I = 0; I < Locations.Num(); ++I)
		{
			Transforms[I] = FTransform(Rotations ? (*Rotations)[I] : FQuat::Identity, Locations[I], FVector(0.3));
		}
		return Points;
	}

	TArray<FPCGTaggedData> Pack(UPCGVoxelPackPointsSettings* Settings, const UPCGData* Loose, const UPCGData* Grid)
	{
		return Run<FPCGVoxelPackPointsElement>(Settings, {
			{ PCGPinConstants::DefaultInputLabel, Loose }, { PCGVoxelPackPoints::GridLabel, Grid } });
	}

	const UPCGBasePointData* Output(const TArray<FPCGTaggedData>& Outputs, FName Pin)
	{
		for (const FPCGTaggedData& Tagged : Outputs)
		{
			if (Tagged.Pin == Pin)
			{
				return Cast<UPCGBasePointData>(Tagged.Data);
			}
		}
		return nullptr;
	}

	template <typename T>
	T ValueOf(const UPCGBasePointData* Points, FName Name, int32 Index, T Default)
	{
		const FPCGMetadataDomain* Domain = Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
		const FPCGMetadataAttributeBase* Base = Domain ? Domain->GetConstAttribute(Name) : nullptr;
		if (!Base || Base->GetTypeId() != PCG::Private::MetadataTypes<T>::Id)
		{
			return Default;
		}
		return static_cast<const FPCGMetadataAttribute<T>*>(Base)->GetValueFromItemKey(Points->GetConstMetadataEntryValueRange()[Index]);
	}

	int32 PackedCount(const UPCGBasePointData* Out)
	{
		int32 Count = 0;
		for (int32 Point = 0; Point < Out->GetNumPoints(); ++Point)
		{
			Count += ValueOf<bool>(Out, TEXT("Packed"), Point, false) ? 1 : 0;
		}
		return Count;
	}

	/** Writes a double point attribute, one value per point. */
	void SetDoubles(UPCGPointArrayData* Points, FName Name, const TArray<double>& Values)
	{
		FPCGMetadataDomain* Elements = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<double>* Attribute = Elements->CreateAttribute<double>(Name, 0.0, false);
		const auto Keys = Points->GetConstMetadataEntryValueRange();
		for (int32 Point = 0; Point < Values.Num(); ++Point)
		{
			Attribute->SetValue(Keys[Point], Values[Point]);
		}
	}

	/** The grid cell (identity grid unless GridToWorld is given) a world location rounds to. */
	FIntVector PackCellOf(const FVector& Location, double VoxelSize = 100.0, const FTransform& GridToWorld = FTransform::Identity)
	{
		const FVector Local = GridToWorld.InverseTransformPositionNoScale(Location) / VoxelSize;
		return FIntVector(FMath::RoundToInt(Local.X), FMath::RoundToInt(Local.Y), FMath::RoundToInt(Local.Z));
	}

	/** How many output boxes (cell-sized, as placed) intersect one of the Cells boxes. */
	int32 PackBoxesInCells(const UPCGBasePointData* Out, const TArray<FIntVector>& Cells, double VoxelSize = 100.0,
		const FTransform& GridToWorld = FTransform::Identity)
	{
		const auto Transforms = Out->GetConstTransformValueRange();
		const FVector Half(VoxelSize * 0.499);
		int32 Hits = 0;
		for (int32 Point = 0; Point < Out->GetNumPoints(); ++Point)
		{
			if (!ValueOf<bool>(Out, TEXT("Packed"), Point, false))
			{
				continue;
			}
			for (const FIntVector& Cell : Cells)
			{
				if (PCGVoxelPackPoints::BoxesOverlap(Transforms[Point].GetLocation(), Transforms[Point].GetRotation(), Half,
					GridToWorld.TransformPositionNoScale(FVector(Cell) * VoxelSize), GridToWorld.GetRotation(), Half))
				{
					++Hits;
					break;
				}
			}
		}
		return Hits;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackSolidGridTest,
	"PCGUtils.Voxel.PackPoints.PointsNeverLandInTheGridsCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackSolidGridTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// The designer's bug (2026-12-01): a voxel body on Grid, loose cubes around it. Every packed cube must land in an
	// empty cell against the body, never in one of the body's own cells and never on another packed cube.
	const TArray<FIntVector> Body = Block(3, 3, 1);
	const UPCGPointArrayData* Grid = MakeVoxels(Body);
	const UPCGPointArrayData* Loose = MakeLoose({ FVector(0, 0, 300), FVector(100, 100, 250), FVector(200, 0, 400),
		FVector(-150, 100, 20), FVector(100, 350, 0), FVector(110, 90, 10), FVector(90, 110, -10) });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();

	const UPCGBasePointData* Out = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	UTEST_EQUAL(TEXT("Every point comes out"), Out->GetNumPoints(), 7);
	TestEqual(TEXT("No output box is inside a body cell"), PackBoxesInCells(Out, Body), 0);

	TSet<FIntVector> Taken(Body);
	const auto Transforms = Out->GetConstTransformValueRange();
	int32 PackedCount = 0;
	for (int32 Point = 0; Point < Out->GetNumPoints(); ++Point)
	{
		if (!ValueOf<bool>(Out, TEXT("Packed"), Point, false))
		{
			continue;
		}
		++PackedCount;
		const FIntVector Cell = PackCellOf(Transforms[Point].GetLocation());
		TestFalse(*FString::Printf(TEXT("Point %d's cell %s is not already taken"), Point, *Cell.ToString()), Taken.Contains(Cell));
		Taken.Add(Cell);
	}
	TestEqual(TEXT("All seven find a cell"), PackedCount, 7);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackTargetsRotatedChunkedTest,
	"PCGUtils.Voxel.PackPoints.TargetsOnRotatedAndChunkedGrids",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackTargetsRotatedChunkedTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// Hypotheses for the 2026-12-01 bug that are not it: a rotated grid and a chunked grid, in Targets mode, still give
	// one point per target cell, at that cell's centre.
	const FTransform GridToWorld(FRotator(0, 30, 0), FVector(1000, 0, 0));
	UPCGPointArrayData* Grid = MakeVoxels(Block(3, 2, 1));
	{
		auto Transforms = Grid->GetTransformValueRange();
		for (int32 Point = 0; Point < Grid->GetNumPoints(); ++Point)
		{
			Transforms[Point] = FTransform(GridToWorld.GetRotation(), GridToWorld.TransformPositionNoScale(Transforms[Point].GetLocation()));
		}
		PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(Grid), TEXT("VoxelGridTransform"), GridToWorld);
	}
	TArray<FVector> Locations;
	for (int32 I = 0; I < 8; ++I)
	{
		Locations.Add(GridToWorld.TransformPositionNoScale(FVector(30.0 * I, 20.0 * (I % 3), 200.0)));
	}
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->GridCells = EPCGVoxelPackGridCells::Targets;
	const UPCGBasePointData* Out = Output(Pack(Settings, MakeLoose(Locations), Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (rotated)"), Out);
	TSet<FIntVector> Claimed;
	const TSet<FIntVector> Targets(Block(3, 2, 1));
	for (int32 Point = 0; Point < Out->GetNumPoints(); ++Point)
	{
		if (!ValueOf<bool>(Out, TEXT("Packed"), Point, false))
		{
			continue;
		}
		const FVector Location = Out->GetConstTransformValueRange()[Point].GetLocation();
		const FIntVector Cell = PackCellOf(Location, 100.0, GridToWorld);
		TestTrue(*FString::Printf(TEXT("Rotated: point %d sits on target %s"), Point, *Cell.ToString()), Targets.Contains(Cell));
		TestTrue(*FString::Printf(TEXT("Rotated: point %d is at the cell centre"), Point),
			Location.Equals(GridToWorld.TransformPositionNoScale(FVector(Cell) * 100.0), 0.01));
		TestFalse(*FString::Printf(TEXT("Rotated: cell %s is claimed once"), *Cell.ToString()), Claimed.Contains(Cell));
		Claimed.Add(Cell);
	}
	TestEqual(TEXT("Rotated: all six targets are claimed"), Claimed.Num(), 6);

	// A chunked grid: two 2x2x1 chunks. Four loose cubes over the first chunk fill its four cells.
	const TArray<FIntVector> Spans = { FIntVector(2, 2, 1), FIntVector(2, 2, 1) };
	const UPCGPointArrayData* Chunked = MakeVoxels({ FIntVector(0, 0, 0), FIntVector(2, 0, 0) }, 100.0, &Spans);
	const UPCGBasePointData* ChunkOut = Output(Pack(Settings, MakeLoose({ FVector(0, 0, 150), FVector(100, 0, 150),
		FVector(0, 100, 150), FVector(100, 100, 150), FVector(50, 50, 150) }), Chunked), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (chunked)"), ChunkOut);
	TSet<FIntVector> ChunkClaimed;
	for (int32 Point = 0; Point < ChunkOut->GetNumPoints(); ++Point)
	{
		if (!ValueOf<bool>(ChunkOut, TEXT("Packed"), Point, false))
		{
			continue;
		}
		const FIntVector Cell = PackCellOf(ChunkOut->GetConstTransformValueRange()[Point].GetLocation());
		TestTrue(*FString::Printf(TEXT("Chunked: point %d is inside a chunk"), Point), Cell.X >= 0 && Cell.X <= 3 && Cell.Y >= 0 && Cell.Y <= 1 && Cell.Z == 0);
		TestFalse(*FString::Printf(TEXT("Chunked: cell %s is claimed once"), *Cell.ToString()), ChunkClaimed.Contains(Cell));
		ChunkClaimed.Add(Cell);
		TestEqual(*FString::Printf(TEXT("Chunked: point %d's target is the chunk holding its cell"), Point),
			ValueOf<int32>(ChunkOut, TEXT("VoxelTargetIndex"), Point, -9), Cell.X >= 2 ? 1 : 0);
	}
	TestEqual(TEXT("Chunked: all five are packed"), ChunkClaimed.Num(), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackClaimsTest,
	"PCGUtils.Voxel.PackPoints.EachCellIsClaimedOnceWithinMaxRadius",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackClaimsTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	const UPCGPointArrayData* Grid = MakeVoxels(Block(3, 1, 1));
	const UPCGPointArrayData* Loose = MakeLoose({ FVector(0, 0, 300), FVector(10, 0, 300), FVector(100, 0, 250), FVector(200, 0, 300), FVector(5000, 0, 0) });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->GridCells = EPCGVoxelPackGridCells::Targets;
	Settings->Order = EPCGVoxelPackOrder::InputOrder;
	Settings->bOutputUnfilledCells = true;

	const TArray<FPCGTaggedData> Outputs = Pack(Settings, Loose, Grid);
	const UPCGBasePointData* Out = Output(Outputs, PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	UTEST_EQUAL(TEXT("Every point comes out (unpacked ones are kept)"), Out->GetNumPoints(), 5);

	const int32 ExpectedTarget[5] = { 0, 1, 2, -1, -1 };
	for (int32 I = 0; I < 5; ++I)
	{
		TestEqual(*FString::Printf(TEXT("Point %d keeps its Id"), I), ValueOf<int32>(Out, TEXT("Id"), I, -9), I);
		TestEqual(*FString::Printf(TEXT("Point %d claims grid point %d"), I, ExpectedTarget[I]), ValueOf<int32>(Out, TEXT("VoxelTargetIndex"), I, -9), ExpectedTarget[I]);
		TestEqual(*FString::Printf(TEXT("Point %d Packed"), I), ValueOf<bool>(Out, TEXT("Packed"), I, false), ExpectedTarget[I] >= 0);
	}
	const auto Transforms = Out->GetConstTransformValueRange();
	TestTrue(TEXT("Point 1 sits at cell (1, 0, 0)"), Transforms[1].GetLocation().Equals(FVector(100, 0, 0), 0.01));
	TestTrue(TEXT("and has scale 1"), Transforms[1].GetScale3D().Equals(FVector::OneVector));
	TestTrue(TEXT("and cell-sized bounds"), Out->GetConstBoundsMaxValueRange()[1].Equals(FVector(50.0)));
	TestTrue(TEXT("An unpacked point stays where it was"), Transforms[4].GetLocation().Equals(FVector(5000, 0, 0), 0.01));
	TestTrue(TEXT("and keeps its scale"), Transforms[4].GetScale3D().Equals(FVector(0.3)));
	TestTrue(TEXT("and keeps its bounds"), Out->GetConstBoundsMaxValueRange()[4].Equals(Loose->GetConstBoundsMaxValueRange()[4]));
	TestEqual(TEXT("and has no Order"), ValueOf<int32>(Out, TEXT("PackOrder"), 4, -9), -1);
	TestTrue(TEXT("Tags carry over"), Outputs[0].Tags.Contains(TEXT("KeptTag")));

	const UPCGBasePointData* Unfilled = Output(Outputs, PCGVoxelPackPoints::UnfilledLabel);
	UTEST_NOT_NULL(TEXT("Unfilled Cells exists"), Unfilled);
	TestEqual(TEXT("Nothing is left unfilled"), Unfilled->GetNumPoints(), 0);

	// With a 100 radius nobody is close enough.
	Settings->MaxRadius.Constant = 100.0;
	const TArray<FPCGTaggedData> Near = Pack(Settings, Loose, Grid);
	const UPCGBasePointData* NearOut = Output(Near, PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (radius 100)"), NearOut);
	TestFalse(TEXT("A point 300 above its nearest cell is not packed within 100"), ValueOf<bool>(NearOut, TEXT("Packed"), 0, true));
	TestEqual(TEXT("All three cells are left unfilled"), Output(Near, PCGVoxelPackPoints::UnfilledLabel)->GetNumPoints(), 3);

	Settings->UnpackedPoints = EPCGVoxelUnpackedPoints::Remove;
	TestEqual(TEXT("Remove drops the unpacked points"), Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel)->GetNumPoints(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackOverlapTest,
	"PCGUtils.Voxel.PackPoints.PartlySettledBoxesNeverOverlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackOverlapTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	FRandomStream Random(42);
	TArray<FVector> Locations;
	TArray<FQuat> Rotations;
	for (int32 I = 0; I < 40; ++I)
	{
		Locations.Add(FVector(Random.FRandRange(-50, 550), Random.FRandRange(-50, 550), Random.FRandRange(150, 450)));
		Rotations.Add(FRotator(Random.FRandRange(-180, 180), Random.FRandRange(-180, 180), Random.FRandRange(-180, 180)).Quaternion());
	}
	const UPCGPointArrayData* Grid = MakeVoxels(Block(6, 6, 1));
	const UPCGPointArrayData* Loose = MakeLoose(Locations, &Rotations);

	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->GridCells = EPCGVoxelPackGridCells::Targets;
	Settings->PositionSettle.Source = EPCGVoxelSettleSource::Random;
	Settings->RotationSettle.Source = EPCGVoxelSettleSource::Random;
	const UPCGBasePointData* Out = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	TestEqual(TEXT("Every point comes out"), Out->GetNumPoints(), 40);
	TestTrue(*FString::Printf(TEXT("Most points are packed (%d of 40)"), PackedCount(Out)), PackedCount(Out) >= 20);

	const auto Transforms = Out->GetConstTransformValueRange();
	int32 Overlaps = 0;
	int32 PartWay = 0;
	for (int32 A = 0; A < Out->GetNumPoints(); ++A)
	{
		if (!ValueOf<bool>(Out, TEXT("Packed"), A, false))
		{
			continue;
		}
		const float Settle = ValueOf<float>(Out, TEXT("Settle"), A, 1.0f);
		PartWay += (Settle > 0.0f && Settle < 1.0f) ? 1 : 0;
		for (int32 B = A + 1; B < Out->GetNumPoints(); ++B)
		{
			if (!ValueOf<bool>(Out, TEXT("Packed"), B, false))
			{
				continue;
			}
			Overlaps += PCGVoxelPackPoints::BoxesOverlap(Transforms[A].GetLocation(), Transforms[A].GetRotation(), FVector(49.9),
				Transforms[B].GetLocation(), Transforms[B].GetRotation(), FVector(49.9)) ? 1 : 0;
		}
	}
	TestEqual(TEXT("No two output boxes intersect"), Overlaps, 0);
	TestTrue(*FString::Printf(TEXT("Some boxes are left part way (%d)"), PartWay), PartWay > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackPieceTest,
	"PCGUtils.Voxel.PackPoints.APointWithASpanNeedsAWholeFreeBox",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackPieceTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// A 2x1x1 brick over the left end of a 3-cell row takes cells 0 and 1 and leaves cell 2.
	const UPCGPointArrayData* Grid = MakeVoxels(Block(3, 1, 1));
	const TArray<FIntVector> Spans = { FIntVector(2, 1, 1) };
	UPCGPointArrayData* Brick = MakeVoxels({ FIntVector(0, 0, 3) }, 100.0, &Spans);
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->GridCells = EPCGVoxelPackGridCells::Targets;
	Settings->bOutputUnfilledCells = true;
	const TArray<FPCGTaggedData> Outputs = Pack(Settings, Brick, Grid);
	const UPCGBasePointData* Out = Output(Outputs, PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	TestTrue(TEXT("The brick sits between cells 0 and 1"), Out->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(50, 0, 0), 0.01));
	TestTrue(TEXT("and its bounds cover both"), Out->GetConstBoundsMaxValueRange()[0].Equals(FVector(100, 50, 50)));
	TestEqual(TEXT("One cell is left"), Output(Outputs, PCGVoxelPackPoints::UnfilledLabel)->GetNumPoints(), 1);

	// The closest rotation keeps the box's shape: a cube may turn a quarter, a brick may not swap its long axis.
	const FQuat Turned = FQuat(FVector::UpVector, FMath::DegreesToRadians(80.0));
	TestTrue(TEXT("A cube turned 80 degrees settles at 90"),
		PCGVoxelPackPoints::ClosestBoxRotation(Turned, FVector(50)).AngularDistance(FQuat(FVector::UpVector, UE_DOUBLE_HALF_PI)) < 1e-4);
	TestTrue(TEXT("A brick turned 80 degrees settles back at 0"),
		PCGVoxelPackPoints::ClosestBoxRotation(Turned, FVector(100, 50, 50)).AngularDistance(FQuat::Identity) < 1e-4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackSolidPartialTest,
	"PCGUtils.Voxel.PackPoints.PartlySettledBoxesStayOutOfTheBody",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackSolidPartialTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// Solid with random settles: loose, tilted boxes around a slab never cut into the slab or each other.
	FRandomStream Random(7);
	TArray<FVector> Locations;
	TArray<FQuat> Rotations;
	for (int32 I = 0; I < 40; ++I)
	{
		Locations.Add(FVector(Random.FRandRange(-150, 650), Random.FRandRange(-150, 650), Random.FRandRange(-100, 350)));
		Rotations.Add(FRotator(Random.FRandRange(-180, 180), Random.FRandRange(-180, 180), Random.FRandRange(-180, 180)).Quaternion());
	}
	const TArray<FIntVector> Body = Block(6, 6, 1);
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->PositionSettle.Source = EPCGVoxelSettleSource::Random;
	Settings->RotationSettle.Source = EPCGVoxelSettleSource::Random;
	const UPCGBasePointData* Out = Output(Pack(Settings, MakeLoose(Locations, &Rotations), MakeVoxels(Body)), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	TestEqual(TEXT("Every point comes out"), Out->GetNumPoints(), 40);
	TestTrue(*FString::Printf(TEXT("Most points are packed (%d of 40)"), PackedCount(Out)), PackedCount(Out) >= 20);
	TestEqual(TEXT("No packed box cuts into the slab"), PackBoxesInCells(Out, Body), 0);

	const auto Transforms = Out->GetConstTransformValueRange();
	int32 Overlaps = 0;
	for (int32 A = 0; A < Out->GetNumPoints(); ++A)
	{
		for (int32 B = A + 1; B < Out->GetNumPoints(); ++B)
		{
			if (!ValueOf<bool>(Out, TEXT("Packed"), A, false) || !ValueOf<bool>(Out, TEXT("Packed"), B, false))
			{
				continue;
			}
			Overlaps += PCGVoxelPackPoints::BoxesOverlap(Transforms[A].GetLocation(), Transforms[A].GetRotation(), FVector(49.9),
				Transforms[B].GetLocation(), Transforms[B].GetRotation(), FVector(49.9)) ? 1 : 0;
		}
	}
	TestEqual(TEXT("No two output boxes intersect"), Overlaps, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackAxesTest,
	"PCGUtils.Voxel.PackPoints.AxesKeepPointsInTheirLayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackAxesTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// A row of three cells. With Axes = X | Y nothing is stacked on top: the point above the row finds no open side in
	// its own layer, and the others fill the row's sides at height 0.
	const TArray<FIntVector> Body = Block(3, 1, 1);
	const UPCGPointArrayData* Grid = MakeVoxels(Body);
	const UPCGPointArrayData* Loose = MakeLoose({ FVector(0, 0, 120), FVector(-130, 0, 10), FVector(150, 160, 30) });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->Axes = static_cast<int32>(EPCGVoxelAxes::X | EPCGVoxelAxes::Y);

	const UPCGBasePointData* Out = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	UTEST_EQUAL(TEXT("Every point comes out"), Out->GetNumPoints(), 3);
	const auto Transforms = Out->GetConstTransformValueRange();
	TestFalse(TEXT("X | Y: the point above the row is not stacked on it"), ValueOf<bool>(Out, TEXT("Packed"), 0, true));
	TestTrue(TEXT("X | Y: and stays where it was"), Transforms[0].GetLocation().Equals(FVector(0, 0, 120), 0.01));
	TestTrue(TEXT("X | Y: point 1 fills the row's -X side"), Transforms[1].GetLocation().Equals(FVector(-100, 0, 0), 0.01));
	TestTrue(TEXT("X | Y: point 2 is packed"), ValueOf<bool>(Out, TEXT("Packed"), 2, false));
	TestEqual(TEXT("X | Y: point 2 stays at height 0"), PackCellOf(Transforms[2].GetLocation()).Z, 0);
	TestFalse(TEXT("X | Y: point 2 is not in the row"), Body.Contains(PackCellOf(Transforms[2].GetLocation())));

	// All axes: the point above the row now sits on top of it.
	Settings->Axes = static_cast<int32>(EPCGVoxelAxes::All);
	const UPCGBasePointData* AllOut = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (all axes)"), AllOut);
	TestTrue(TEXT("All axes: the point above the row is stacked on it"), AllOut->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(0, 0, 100), 0.01));

	// Targets honours the axes too: a point beside a target row, locked to X, cannot drop into it.
	UPCGVoxelPackPointsSettings* TargetSettings = NewObject<UPCGVoxelPackPointsSettings>();
	TargetSettings->GridCells = EPCGVoxelPackGridCells::Targets;
	TargetSettings->Axes = static_cast<int32>(EPCGVoxelAxes::X);
	const UPCGBasePointData* TargetOut = Output(Pack(TargetSettings, MakeLoose({ FVector(-300, 0, 0), FVector(100, 0, 200) }), Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (Targets)"), TargetOut);
	TestTrue(TEXT("Targets, X only: a point in the row's line slides in"), TargetOut->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(0, 0, 0), 0.01));
	TestFalse(TEXT("Targets, X only: a point above the row does not drop in"), ValueOf<bool>(TargetOut, TEXT("Packed"), 1, true));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackDistanceTest,
	"PCGUtils.Voxel.PackPoints.DistanceSettleAndPerPointRadius",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackDistanceTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// One body cell. Distance settle, Min Radius 100, Max Radius per point from 'PackMaxRadius'.
	const UPCGPointArrayData* Grid = MakeVoxels({ FIntVector(0) });
	UPCGPointArrayData* Loose = MakeLoose({ FVector(0, 0, 150), FVector(400, 0, 0), FVector(0, -400, 0) });
	{
		FPCGMetadataDomain* Elements = Loose->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<double>* Radius = Elements->CreateAttribute<double>(TEXT("PackMaxRadius"), 0.0, false);
		const double Radii[3] = { 1000.0, 500.0, 100.0 };
		const auto Keys = Loose->GetConstMetadataEntryValueRange();
		for (int32 Point = 0; Point < 3; ++Point)
		{
			Radius->SetValue(Keys[Point], Radii[Point]);
		}
	}
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->PositionSettle.Source = EPCGVoxelSettleSource::Distance;
	Settings->MinRadius.Constant = 100.0;
	Settings->MaxRadius.SetAttribute(TEXT("PackMaxRadius"));
	Settings->bPreventOverlaps = false;

	const UPCGBasePointData* Out = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	UTEST_EQUAL(TEXT("Every point comes out"), Out->GetNumPoints(), 3);
	const auto Transforms = Out->GetConstTransformValueRange();
	// Point 0: its cell (0, 0, 1) is 50 away, inside Min Radius: fully settled.
	TestTrue(TEXT("Within Min Radius: fully in its cell"), Transforms[0].GetLocation().Equals(FVector(0, 0, 100), 0.01));
	TestEqual(TEXT("Within Min Radius: Settle 1"), ValueOf<float>(Out, TEXT("Settle"), 0, -1.0f), 1.0f);
	// Point 1: its cell (1, 0, 0) is 300 away; (300 - 100) / (500 - 100) = 0.5 of the way out, so it settles 0.5.
	TestTrue(*FString::Printf(TEXT("Half way between the radii: half way to its cell (%s)"), *Transforms[1].GetLocation().ToString()),
		Transforms[1].GetLocation().Equals(FVector(250, 0, 0), 0.01));
	TestEqual(TEXT("Half way between the radii: Settle 0.5"), ValueOf<float>(Out, TEXT("Settle"), 1, -1.0f), 0.5f, 1e-4f);
	// Point 2: its nearest cell is 300 away, beyond its own Max Radius of 100.
	TestFalse(TEXT("Its own Max Radius of 100 is too small"), ValueOf<bool>(Out, TEXT("Packed"), 2, true));

	// @Data: one Max Radius for the whole input.
	UPCGPointArrayData* DataLoose = MakeLoose({ FVector(0, 0, 250), FVector(0, 0, -180) });
	PCGUtilsDataDomain::WriteValue(*PCGUtilsDataDomain::GetMutableDataDomain(DataLoose), TEXT("PackMaxRadius"), 120.0);
	UPCGVoxelPackPointsSettings* DataSettings = NewObject<UPCGVoxelPackPointsSettings>();
	DataSettings->MaxRadius.SetAttribute(TEXT("@Data.PackMaxRadius"));
	const UPCGBasePointData* DataOut = Output(Pack(DataSettings, DataLoose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (@Data)"), DataOut);
	TestFalse(TEXT("@Data 120: a cell 150 away is out of range"), ValueOf<bool>(DataOut, TEXT("Packed"), 0, true));
	TestTrue(TEXT("@Data 120: a cell 80 away is in range"), ValueOf<bool>(DataOut, TEXT("Packed"), 1, false));

	// Min Radius above a point's Max Radius names that point and both values.
	Settings->MinRadius.Constant = 600.0;
	AddExpectedError(TEXT("point 1: Min Radius is 600 and Max Radius is 500"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("The input fails"), Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel));

	// The constants are checked once, before any input.
	UPCGVoxelPackPointsSettings* BadSettings = NewObject<UPCGVoxelPackPointsSettings>();
	BadSettings->PositionSettle.Source = EPCGVoxelSettleSource::Distance;
	BadSettings->MaxRadius.Constant = 300.0;
	BadSettings->MinRadius.Constant = 400.0;
	AddExpectedError(TEXT("Min Radius is 400 and Max Radius is 300"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("Constant Min above Max: no output"), Output(Pack(BadSettings, Loose, Grid), PCGPinConstants::DefaultOutputLabel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackOrderTest,
	"PCGUtils.Voxel.PackPoints.OrderDecidesWhoMovesFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackOrderTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// One body cell, two points above it, the far one first in the input.
	const UPCGPointArrayData* Grid = MakeVoxels({ FIntVector(0) });
	const UPCGPointArrayData* Loose = MakeLoose({ FVector(0, 0, 300), FVector(0, 0, 150) });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();

	const UPCGBasePointData* Near = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (default order)"), Near);
	TestTrue(TEXT("Nearest First: the near point takes the cell on the body"), Near->GetConstTransformValueRange()[1].GetLocation().Equals(FVector(0, 0, 100), 0.01));
	TestTrue(TEXT("Nearest First: the far point stacks on it"), Near->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(0, 0, 200), 0.01));
	TestEqual(TEXT("Nearest First: the near point moved first"), ValueOf<int32>(Near, TEXT("PackOrder"), 1, -9), 0);
	TestEqual(TEXT("Nearest First: the far point moved second"), ValueOf<int32>(Near, TEXT("PackOrder"), 0, -9), 1);
	TestEqual(TEXT("A point on the body has no parent"), ValueOf<int32>(Near, TEXT("PackParent"), 1, -9), -1);
	TestEqual(TEXT("A stacked point's parent is the point under it"), ValueOf<int32>(Near, TEXT("PackParent"), 0, -9), 0);
	TestEqual(TEXT("Both are packed against grid 0"), ValueOf<int32>(Near, TEXT("PackGridIndex"), 0, -9), 0);

	Settings->Order = EPCGVoxelPackOrder::InputOrder;
	const UPCGBasePointData* Input = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (Input Order)"), Input);
	TestTrue(TEXT("Input Order: the first point takes the cell on the body"), Input->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(0, 0, 100), 0.01));
	TestTrue(TEXT("Input Order: the second stacks on it"), Input->GetConstTransformValueRange()[1].GetLocation().Equals(FVector(0, 0, 200), 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackSettledAndSnugTest,
	"PCGUtils.Voxel.PackPoints.SettledPointsGoFirstAndSnugCellsWin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackSettledAndSnugTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// Most Settled First: the fully settled point is further away, yet it moves first and gets the cell on the body.
	const UPCGPointArrayData* Cell = MakeVoxels({ FIntVector(0) });
	UPCGPointArrayData* Two = MakeLoose({ FVector(0, 0, 150), FVector(0, 0, 300) });
	SetDoubles(Two, TEXT("Settle"), { 0.5, 1.0 });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->PositionSettle.Source = EPCGVoxelSettleSource::Attribute;
	Settings->bPreventOverlaps = false;
	const UPCGBasePointData* Out = Output(Pack(Settings, Two, Cell), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	TestEqual(TEXT("The fully settled point moves first"), ValueOf<int32>(Out, TEXT("PackOrder"), 1, -9), 0);
	TestTrue(TEXT("and takes the cell on the body"), Out->GetConstTransformValueRange()[1].GetLocation().Equals(FVector(0, 0, 100), 0.01));
	TestEqual(TEXT("The half settled point moves second"), ValueOf<int32>(Out, TEXT("PackOrder"), 0, -9), 1);

	// An L-shaped body: cells (0,0,0), (1,0,0), (0,0,1). The notch cell (1,0,1) touches two faces and one edge (score 2.8); the cell
	// on top, (0,0,2), touches one (score 1). The point is about 120 from the top cell and 238 from the notch.
	const UPCGPointArrayData* Body = MakeVoxels({ FIntVector(0, 0, 0), FIntVector(1, 0, 0), FIntVector(0, 0, 1) });
	const UPCGPointArrayData* One = MakeLoose({ FVector(10, 0, 320) });
	UPCGVoxelPackPointsSettings* Snug = NewObject<UPCGVoxelPackPointsSettings>();
	Snug->CellScoreWeight = 0.0;
	const UPCGBasePointData* Nearest = Output(Pack(Snug, One, Body), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (weight 0)"), Nearest);
	TestTrue(TEXT("Weight 0: the nearest cell, on top"), Nearest->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(0, 0, 200), 0.01));
	Snug->CellScoreWeight = 1.0;
	const UPCGBasePointData* Snugged = Output(Pack(Snug, One, Body), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (weight 1)"), Snugged);
	TestTrue(*FString::Printf(TEXT("Weight 1: the notch, which touches two faces (%s)"), *Snugged->GetConstTransformValueRange()[0].GetLocation().ToString()),
		Snugged->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(100, 0, 100), 0.01));

	Snug->CellScoreWeight = -1.0;
	AddExpectedError(TEXT("Cell Score Weight is -1"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("A negative weight: no output"), Output(Pack(Snug, One, Body), PCGPinConstants::DefaultOutputLabel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackBlockingTest,
	"PCGUtils.Voxel.PackPoints.APointLeftPartWayBlocksLaterPoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackBlockingTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// One body cell at the origin. Point 0 heads for the cell at +X and stops half way, at x = 200. Point 1 is behind it.
	const TArray<FIntVector> Body = { FIntVector(0) };
	const UPCGPointArrayData* Grid = MakeVoxels(Body);
	UPCGPointArrayData* Loose = MakeLoose({ FVector(300, 0, 0), FVector(500, 0, 0) });
	SetDoubles(Loose, TEXT("Settle"), { 0.5, 1.0 });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	Settings->PositionSettle.Source = EPCGVoxelSettleSource::Attribute;
	Settings->Order = EPCGVoxelPackOrder::NearestFirst;
	Settings->bOutputPaths = true;

	// Along X only there is no way past it: the only other free cell is on the far side of the body.
	Settings->Axes = static_cast<int32>(EPCGVoxelAxes::X);
	const UPCGBasePointData* Line = Output(Pack(Settings, Loose, Grid), PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (X only)"), Line);
	TestTrue(TEXT("X only: point 0 stops half way"), Line->GetConstTransformValueRange()[0].GetLocation().Equals(FVector(200, 0, 0), 0.01));
	TestEqual(TEXT("X only: point 0 Settle 0.5"), ValueOf<float>(Line, TEXT("Settle"), 0, -1.0f), 0.5f, 1e-4f);
	TestFalse(TEXT("X only: point 1 has no way past it"), ValueOf<bool>(Line, TEXT("Packed"), 1, true));
	TestTrue(TEXT("X only: and is left where it was"), Line->GetConstTransformValueRange()[1].Equals(Loose->GetConstTransformValueRange()[1]));

	// With every axis it goes around.
	Settings->Axes = static_cast<int32>(EPCGVoxelAxes::All);
	const TArray<FPCGTaggedData> Outputs = Pack(Settings, Loose, Grid);
	const UPCGBasePointData* Out = Output(Outputs, PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists (all axes)"), Out);
	const auto Transforms = Out->GetConstTransformValueRange();
	TestTrue(TEXT("All axes: point 1 is packed"), ValueOf<bool>(Out, TEXT("Packed"), 1, false));
	const FIntVector Cell = PackCellOf(Transforms[1].GetLocation());
	TestTrue(*FString::Printf(TEXT("All axes: point 1 sits in a cell against the body (%s)"), *Cell.ToString()),
		FMath::Abs(Cell.X) + FMath::Abs(Cell.Y) + FMath::Abs(Cell.Z) == 1 && Transforms[1].GetLocation().Equals(FVector(Cell) * 100.0, 0.01));
	TestFalse(TEXT("All axes: it did not take the cell point 0 reserved"), Cell == FIntVector(1, 0, 0));
	TestFalse(TEXT("All axes: the two boxes do not intersect"), PCGVoxelPackPoints::BoxesOverlap(Transforms[0].GetLocation(), Transforms[0].GetRotation(), FVector(49.9),
		Transforms[1].GetLocation(), Transforms[1].GetRotation(), FVector(49.9)));

	// Paths: point 1's route starts where it was, ends where it is, and never passes through the body or point 0.
	const UPCGBasePointData* Paths = Output(Outputs, PCGVoxelPackPoints::PathsLabel);
	UTEST_NOT_NULL(TEXT("Paths exists"), Paths);
	const auto PathTransforms = Paths->GetConstTransformValueRange();
	TArray<int32> Mine;
	for (int32 Point = 0; Point < Paths->GetNumPoints(); ++Point)
	{
		if (ValueOf<int32>(Paths, TEXT("PackPointIndex"), Point, -9) == 1)
		{
			Mine.Add(Point);
		}
	}
	UTEST_TRUE(TEXT("Point 1 has a path of at least three points"), Mine.Num() >= 3);
	TestTrue(TEXT("The path starts where the point was"), PathTransforms[Mine[0]].GetLocation().Equals(FVector(500, 0, 0), 0.01));
	TestTrue(TEXT("The path ends where the point is"), PathTransforms[Mine.Last()].GetLocation().Equals(Transforms[1].GetLocation(), 0.01));
	TestEqual(TEXT("Alpha starts at 0"), ValueOf<float>(Paths, TEXT("PackPathAlpha"), Mine[0], -1.0f), 0.0f);
	TestEqual(TEXT("Alpha ends at 1"), ValueOf<float>(Paths, TEXT("PackPathAlpha"), Mine.Last(), -1.0f), 1.0f);
	for (int32 Step = 1; Step < Mine.Num(); ++Step)
	{
		TestTrue(TEXT("Alpha rises along the path"), ValueOf<float>(Paths, TEXT("PackPathAlpha"), Mine[Step], -1.0f) > ValueOf<float>(Paths, TEXT("PackPathAlpha"), Mine[Step - 1], -1.0f));
		TestEqual(TEXT("A path point keeps its In point's Id"), ValueOf<int32>(Paths, TEXT("Id"), Mine[Step], -9), 1);
		const FIntVector Through = PackCellOf(PathTransforms[Mine[Step]].GetLocation());
		TestFalse(*FString::Printf(TEXT("The path does not pass through the body (%s)"), *Through.ToString()), Through == FIntVector(0));
		TestFalse(*FString::Printf(TEXT("The path does not pass through point 0 (%s)"), *Through.ToString()), Through == FIntVector(2, 0, 0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackSeveralGridsTest,
	"PCGUtils.Voxel.PackPoints.EachPointGoesToItsNearestGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackSeveralGridsTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	// Two bodies 2000 apart on X, each one cell. A point over each, and one out of reach of both.
	const UPCGPointArrayData* GridA = MakeVoxels({ FIntVector(0) });
	const UPCGPointArrayData* GridB = MakeVoxels({ FIntVector(20, 0, 0) });
	const UPCGPointArrayData* Loose = MakeLoose({ FVector(2000, 0, 180), FVector(0, 0, 180), FVector(1000, 0, 5000) });
	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	const TArray<FPCGTaggedData> Outputs = Run<FPCGVoxelPackPointsElement>(Settings, {
		{ PCGPinConstants::DefaultInputLabel, Loose }, { PCGVoxelPackPoints::GridLabel, GridA }, { PCGVoxelPackPoints::GridLabel, GridB } });
	const UPCGBasePointData* Out = Output(Outputs, PCGPinConstants::DefaultOutputLabel);
	UTEST_NOT_NULL(TEXT("Out exists"), Out);
	UTEST_EQUAL(TEXT("Every point comes out"), Out->GetNumPoints(), 3);
	const auto Transforms = Out->GetConstTransformValueRange();
	TestEqual(TEXT("Point 0 packs against the second grid"), ValueOf<int32>(Out, TEXT("PackGridIndex"), 0, -9), 1);
	TestTrue(TEXT("on top of its cell"), Transforms[0].GetLocation().Equals(FVector(2000, 0, 100), 0.01));
	TestEqual(TEXT("Point 1 packs against the first grid"), ValueOf<int32>(Out, TEXT("PackGridIndex"), 1, -9), 0);
	TestTrue(TEXT("on top of its cell"), Transforms[1].GetLocation().Equals(FVector(0, 0, 100), 0.01));
	TestEqual(TEXT("Each grid counts its own order from 0"), ValueOf<int32>(Out, TEXT("PackOrder"), 0, -9), 0);
	TestEqual(TEXT("Each grid counts its own order from 0"), ValueOf<int32>(Out, TEXT("PackOrder"), 1, -9), 0);
	TestFalse(TEXT("The far point is not packed"), ValueOf<bool>(Out, TEXT("Packed"), 2, true));
	TestEqual(TEXT("and has no grid"), ValueOf<int32>(Out, TEXT("PackGridIndex"), 2, -9), -1);
	TestTrue(TEXT("and is left as it came in"), Transforms[2].Equals(Loose->GetConstTransformValueRange()[2]));

	AddExpectedError(TEXT("the Grid pin has 0 inputs"), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestNull(TEXT("No grid: no output"), Output(Run<FPCGVoxelPackPointsElement>(Settings, { { PCGPinConstants::DefaultInputLabel, Loose } }), PCGPinConstants::DefaultOutputLabel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackUnfilledPinTest,
	"PCGUtils.Voxel.PackPoints.UnfilledCellsPinIsOptIn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackUnfilledPinTest::RunTest(const FString&)
{
	using namespace PCGVoxelPackPointsTests;

	UPCGVoxelPackPointsSettings* Settings = NewObject<UPCGVoxelPackPointsSettings>();
	TestEqual(TEXT("Default: one output pin"), Settings->DefaultOutputPinProperties().Num(), 1);
	const TArray<FPCGTaggedData> Outputs = Pack(Settings, MakeLoose({ FVector(0, 0, 150) }), MakeVoxels(Block(2, 1, 1)));
	TestNull(TEXT("Default: no Unfilled Cells data"), Output(Outputs, PCGVoxelPackPoints::UnfilledLabel));

	Settings->bOutputUnfilledCells = true;
	TestEqual(TEXT("Output Unfilled Cells: two output pins"), Settings->DefaultOutputPinProperties().Num(), 2);
	TestTrue(TEXT("Output Unfilled Cells: the second is Unfilled Cells"), Settings->DefaultOutputPinProperties()[1].Label == PCGVoxelPackPoints::UnfilledLabel);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackOverrideLabelTest,
	"PCGUtils.Voxel.PackPoints.OverridePinLabels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackOverrideLabelTest::RunTest(const FString&)
{
	// Max Radius was a plain number; as a point shorthand its override pin keeps the label 'MaxRadius'.
	TSet<FName> Labels;
	for (const FPCGSettingsOverridableParam& Param : NewObject<UPCGVoxelPackPointsSettings>()->OverridableParams())
	{
		Labels.Add(Param.Label);
	}
	for (const TCHAR* Expected : { TEXT("MaxRadius"), TEXT("MaxRadiusAttribute"), TEXT("MinRadius"), TEXT("MinRadiusAttribute") })
	{
		TestTrue(FString::Printf(TEXT("override pin '%s'"), Expected), Labels.Contains(FName(Expected)));
	}
	TestFalse(TEXT("no bare Constant pin"), Labels.Contains(TEXT("Constant")));
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelPackMigrationTest,
	"PCGUtils.Voxel.PackPoints.OlderNodesKeepTargetsAndAConnectedUnfilledPin",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGVoxelPackMigrationTest::RunTest(const FString&)
{
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGSettings* RawSettings = nullptr;
	UPCGNode* Node = Graph->AddNodeOfType(UPCGVoxelPackPointsSettings::StaticClass(), RawSettings);
	UTEST_NOT_NULL(TEXT("Node"), Node);
	UPCGVoxelPackPointsSettings* Settings = CastChecked<UPCGVoxelPackPointsSettings>(RawSettings);
	TestTrue(TEXT("A new node packs against a solid Grid"), Settings->GridCells == EPCGVoxelPackGridCells::Solid);
	TestNull(TEXT("A new node has no Unfilled Cells pin"), Node->GetOutputPin(PCGVoxelPackPoints::UnfilledLabel));

	// A node saved before the change: it had the pin, unconnected.
	Settings->bOutputUnfilledCells = true;
	Node->SetSettingsInterface(Settings, true);
	UTEST_NOT_NULL(TEXT("The old pin is there"), Node->GetOutputPin(PCGVoxelPackPoints::UnfilledLabel));
	Settings->MigrateFromBeforeGridCells();
	TestTrue(TEXT("An older node keeps Targets"), Settings->GridCells == EPCGVoxelPackGridCells::Targets);
	TestTrue(TEXT("and keeps the pin until its pins are read"), Settings->bOutputUnfilledCells);
	Node->ApplyDeprecationBeforeUpdatePins();
	TestFalse(TEXT("Unconnected old pin: turned off"), Settings->bOutputUnfilledCells);

	// The same node with something plugged into Unfilled Cells keeps it.
	UPCGSettings* OtherSettings = nullptr;
	UPCGNode* Other = Graph->AddNodeOfType(UPCGVoxelPackPointsSettings::StaticClass(), OtherSettings);
	UTEST_NOT_NULL(TEXT("Edge"), Graph->AddEdge(Node, PCGVoxelPackPoints::UnfilledLabel, Other, PCGPinConstants::DefaultInputLabel));
	Settings->MigrateFromBeforeGridCells();
	Node->ApplyDeprecationBeforeUpdatePins();
	TestTrue(TEXT("Connected old pin: kept on"), Settings->bOutputUnfilledCells);

	// A second pass (the node is not migrated again) leaves it alone.
	Settings->bOutputUnfilledCells = false;
	Node->ApplyDeprecationBeforeUpdatePins();
	TestFalse(TEXT("Only a migrated node is touched"), Settings->bOutputUnfilledCells);
	return true;
}
#endif

#endif
