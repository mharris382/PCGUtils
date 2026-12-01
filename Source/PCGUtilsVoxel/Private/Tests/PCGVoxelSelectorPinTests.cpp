// Copyright Max Harris
//
// The optional Selector pin of voxel processes (UPCGVoxelSettingsBase::UsesVoxelSelector): which nodes have it, and
// what a selected cell means in Voxel | Extrude, Compress and Offset Surface, each with and without a selector.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Elements/PCGVoxelCompress.h"
#include "Elements/PCGVoxelExpand.h"
#include "Elements/PCGVoxelExtrude.h"
#include "Elements/PCGVoxelOffsetSurface.h"
#include "PCGVoxelTestHelpers.h"
#include "PCGVoxelTestSelector.h"
#include "Voxel/PCGVoxelGrid.h"

namespace PCGVoxelSelectorPinTests
{
	using namespace PCGVoxelTestHelpers;

	constexpr EAutomationTestFlags SelectorPinTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	UPCGVoxelTestCellSelectorData* SelectorPinCellSelector(TFunction<bool(const FIntVector&)> Predicate)
	{
		UPCGVoxelTestCellSelectorData* Selector = NewObject<UPCGVoxelTestCellSelectorData>();
		Selector->Predicate = MoveTemp(Predicate);
		return Selector;
	}

	/** Runs a voxel node on In, with Selector on its Selector pin when given; the points on its output pin, or null. */
	template <typename TElement>
	const UPCGBasePointData* SelectorPinRun(UPCGSettings* Settings, const UPCGData* In, const UPCGData* Selector)
	{
		TArray<TPair<FName, const UPCGData*>> Inputs = { { PCGPinConstants::DefaultInputLabel, In } };
		if (Selector)
		{
			Inputs.Add({ PCGVoxelSelectorPins::SelectorLabel, Selector });
		}
		for (const FPCGTaggedData& Output : Run<TElement>(Settings, Inputs))
		{
			if (Output.Pin == PCGPinConstants::DefaultOutputLabel)
			{
				return Cast<UPCGBasePointData>(Output.Data);
			}
		}
		return nullptr;
	}

	/** The cells of an output (every cell of every chunk), by grid read; empty when the output is missing or unreadable. */
	TSet<FIntVector> SelectorPinCells(const UPCGBasePointData* Points)
	{
		TSet<FIntVector> Cells;
		FPCGContext Context;
		FPCGVoxelGrid Grid;
		if (Points && FPCGVoxelGrid::Build(&Context, Points, FPCGVoxelGridReadSettings(), FText::GetEmpty(), 0, Grid))
		{
			Cells.Append(Grid.Cells);
		}
		return Cells;
	}

	/** The output's points (chunks) as first cell and span. */
	TArray<TPair<FIntVector, FIntVector>> SelectorPinChunks(const UPCGBasePointData* Points)
	{
		TArray<TPair<FIntVector, FIntVector>> Chunks;
		FPCGContext Context;
		FPCGVoxelGrid Grid;
		if (Points && FPCGVoxelGrid::Build(&Context, Points, FPCGVoxelGridReadSettings(), FText::GetEmpty(), 0, Grid))
		{
			for (int32 Point = 0; Point < Grid.NumPoints(); ++Point)
			{
				Chunks.Emplace(Grid.PointFirst[Point], Grid.PointSpan[Point]);
			}
		}
		return Chunks;
	}

	/** A block of equal cells (no per-point Id), so every cell may merge with every other. */
	UPCGPointArrayData* SelectorPinEqualBlock(int32 X, int32 Y, int32 Z)
	{
		UPCGPointArrayData* Points = MakeVoxels(Block(X, Y, Z));
		Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements)->DeleteAttribute(TEXT("Id"));
		return Points;
	}

	/** The index of the input pin labelled Label, or INDEX_NONE. */
	int32 SelectorPinIndex(const TArray<FPCGPinProperties>& Pins, FName Label)
	{
		return Pins.IndexOfByPredicate([Label](const FPCGPinProperties& Pin) { return Pin.Label == Label; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelSelectorPinPinsTest, "PCGUtils.Voxel.SelectorPin.Pins",
	PCGVoxelSelectorPinTests::SelectorPinTestFlags)

bool FPCGVoxelSelectorPinPinsTest::RunTest(const FString&)
{
	using namespace PCGVoxelSelectorPinTests;

	// Off by default: a voxel node that does not opt in has no Selector pin.
	{
		const UPCGVoxelExpandSettings* Expand = GetDefault<UPCGVoxelExpandSettings>();
		TestFalse(TEXT("Voxel | Expand does not use a selector"), Expand->UsesVoxelSelector());
		TestEqual(TEXT("Voxel | Expand has no Selector pin"), SelectorPinIndex(Expand->AllInputPinProperties(), PCGVoxelSelectorPins::SelectorLabel), INDEX_NONE);
	}

	const TPair<FString, const UPCGVoxelSettingsBase*> Users[] = {
		{ TEXT("Extrude"), GetDefault<UPCGVoxelExtrudeSettings>() },
		{ TEXT("Compress"), GetDefault<UPCGVoxelCompressSettings>() },
		{ TEXT("Offset Surface"), GetDefault<UPCGVoxelOffsetSurfaceSettings>() },
	};
	for (const TPair<FString, const UPCGVoxelSettingsBase*>& User : Users)
	{
		const TArray<FPCGPinProperties> Pins = User.Value->AllInputPinProperties().FilterByPredicate(
			[](const FPCGPinProperties& Pin) { return Pin.Label != PCGPinConstants::DefaultParamsLabel && Pin.Label != PCGPinConstants::DefaultExecutionDependencyLabel; });
		const int32 Index = SelectorPinIndex(Pins, PCGVoxelSelectorPins::SelectorLabel);
		TestTrue(*FString::Printf(TEXT("%s uses a selector"), *User.Key), User.Value->UsesVoxelSelector());
		if (TestEqual(*FString::Printf(TEXT("%s: the Selector pin is the last input pin"), *User.Key), Index, Pins.Num() - 1))
		{
			TestEqual(*FString::Printf(TEXT("%s: the data pin comes first"), *User.Key), Pins[0].Label, PCGPinConstants::DefaultInputLabel);
			TestTrue(*FString::Printf(TEXT("%s: it is a Voxel Selector pin"), *User.Key),
				Pins[Index].AllowedTypes == FPCGDataTypeIdentifier(FPCGVoxelSelectorDataTypeInfo::AsId()));
			TestFalse(*FString::Printf(TEXT("%s: it is optional"), *User.Key), Pins[Index].IsRequiredPin());
			TestTrue(*FString::Printf(TEXT("%s: it takes several selectors"), *User.Key), Pins[Index].AllowsMultipleConnections());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelSelectorPinExtrudeTest, "PCGUtils.Voxel.SelectorPin.Extrude",
	PCGVoxelSelectorPinTests::SelectorPinTestFlags)

bool FPCGVoxelSelectorPinExtrudeTest::RunTest(const FString&)
{
	using namespace PCGVoxelSelectorPinTests;

	auto Extrude = [](const UPCGData* In, double Amount, const UPCGData* Selector)
	{
		UPCGVoxelExtrudeSettings* Settings = NewObject<UPCGVoxelExtrudeSettings>();
		Settings->Direction.Constant = FVector(0.0, 0.0, 1.0);
		Settings->Amount.Constant = Amount;
		return SelectorPinCells(SelectorPinRun<FPCGVoxelExtrudeElement>(Settings, In, Selector));
	};

	// A row of three cells, each grown one cell up.
	const UPCGPointArrayData* Row = MakeVoxels({ FIntVector(0, 0, 0), FIntVector(1, 0, 0), FIntVector(2, 0, 0) });
	TestEqual(TEXT("Nothing connected: every cell extrudes"), Extrude(Row, 1.0, nullptr).Num(), 6);
	{
		const TSet<FIntVector> Cells = Extrude(Row, 1.0, SelectorPinCellSelector([](const FIntVector& Cell) { return Cell.X == 0; }));
		TestEqual(TEXT("Only the selected cell grows"), Cells.Num(), 4);
		TestTrue(TEXT("The selected cell's column"), Cells.Contains(FIntVector(0, 0, 1)));
		TestFalse(TEXT("No growth above an unselected cell"), Cells.Contains(FIntVector(1, 0, 1)));
		TestTrue(TEXT("Unselected cells stay"), Cells.Contains(FIntVector(2, 0, 0)));
	}
	TestEqual(TEXT("A selector selecting nothing: nothing extrudes"),
		Extrude(Row, 1.0, SelectorPinCellSelector([](const FIntVector&) { return false; })).Num(), 3);

	// A negative extrude: a selected cell removes itself and the cell beyond; an unselected one removes nothing.
	const UPCGPointArrayData* Column = MakeVoxels({ FIntVector(0, 0, 0), FIntVector(0, 0, 1) });
	TestEqual(TEXT("Nothing connected: both cells cut"), Extrude(Column, -1.0, nullptr).Num(), 0);
	{
		const TSet<FIntVector> Cells = Extrude(Column, -1.0, SelectorPinCellSelector([](const FIntVector& Cell) { return Cell.Z == 1; }));
		TestEqual(TEXT("Only the top cell cuts (itself and the empty cell above)"), Cells.Num(), 1);
		TestTrue(TEXT("The unselected bottom cell stays"), Cells.Contains(FIntVector(0, 0, 0)));
	}
	TestEqual(TEXT("A selected cell's cut still reaches an unselected cell beyond it"),
		Extrude(Column, -1.0, SelectorPinCellSelector([](const FIntVector& Cell) { return Cell.Z == 0; })).Num(), 0);

	// A selector that cannot be evaluated: an error naming it, nothing out.
	{
		UPCGVoxelTestCellSelectorData* Broken = SelectorPinCellSelector([](const FIntVector&) { return true; });
		Broken->bFailToPrepare = true;
		AddExpectedError(TEXT("Selector input 0 \\(a PCGVoxelTestCellSelectorData\\) could not be evaluated"), EAutomationExpectedErrorFlags::Contains, 1);
		UPCGVoxelExtrudeSettings* Settings = NewObject<UPCGVoxelExtrudeSettings>();
		TestNull(TEXT("A selector that fails: no output"), SelectorPinRun<FPCGVoxelExtrudeElement>(Settings, Row, Broken));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelSelectorPinCompressTest, "PCGUtils.Voxel.SelectorPin.Compress",
	PCGVoxelSelectorPinTests::SelectorPinTestFlags)

bool FPCGVoxelSelectorPinCompressTest::RunTest(const FString&)
{
	using namespace PCGVoxelSelectorPinTests;

	auto Compress = [](const UPCGData* In, EPCGVoxelChunkShape Shape, const UPCGData* Selector)
	{
		UPCGVoxelCompressSettings* Settings = NewObject<UPCGVoxelCompressSettings>();
		Settings->Shape = Shape;
		Settings->Seed = 11;
		Settings->RandomSpan.Constant = FVector(4.0);
		return SelectorPinChunks(SelectorPinRun<FPCGVoxelCompressElement>(Settings, In, Selector));
	};
	auto HalfX = [] { return SelectorPinCellSelector([](const FIntVector& Cell) { return Cell.X < 2; }); };

	// A 4 x 4 x 4 block of equal cells.
	const UPCGPointArrayData* Equal = SelectorPinEqualBlock(4, 4, 4);
	TestEqual(TEXT("Nothing connected: one 4-cube"), Compress(Equal, EPCGVoxelChunkShape::Cubes, nullptr).Num(), 1);
	{
		const TArray<TPair<FIntVector, FIntVector>> Chunks = Compress(Equal, EPCGVoxelChunkShape::Cubes, HalfX());
		TestEqual(TEXT("Half selected: four 2-cubes and 32 single cells"), Chunks.Num(), 36);
		bool bUnselectedSingle = true;
		bool bSelectedStayIn = true;
		for (const TPair<FIntVector, FIntVector>& Chunk : Chunks)
		{
			if (Chunk.Key.X >= 2)
			{
				bUnselectedSingle &= Chunk.Value == FIntVector(1);
			}
			else
			{
				bSelectedStayIn &= Chunk.Key.X + Chunk.Value.X <= 2;
			}
		}
		TestTrue(TEXT("Every unselected cell is a single cell"), bUnselectedSingle);
		TestTrue(TEXT("No chunk of selected cells takes an unselected one"), bSelectedStayIn);
	}
	TestEqual(TEXT("Boxes, half selected: one 2 x 4 x 4 box and 32 single cells"), Compress(Equal, EPCGVoxelChunkShape::Boxes, HalfX()).Num(), 33);

	// An input that is already one chunk: unselected cells come out of it as single cells.
	{
		const TArray<FIntVector> Spans = { FIntVector(4) };
		UPCGPointArrayData* Chunked = MakeVoxels({ FIntVector(0) }, 100.0, &Spans);
		TestEqual(TEXT("Chunked input, nothing connected: still one chunk"), Compress(Chunked, EPCGVoxelChunkShape::Cubes, nullptr).Num(), 1);
		TestEqual(TEXT("Chunked input, half selected: the unselected half comes apart"), Compress(Chunked, EPCGVoxelChunkShape::Cubes, HalfX()).Num(), 36);
	}

	// Random: an unselected cell is never part of a bigger box.
	{
		TestEqual(TEXT("Random, nothing selected: every cell alone"),
			Compress(Equal, EPCGVoxelChunkShape::Random, SelectorPinCellSelector([](const FIntVector&) { return false; })).Num(), 64);
		TestTrue(TEXT("Random, nothing connected: some boxes form"), Compress(Equal, EPCGVoxelChunkShape::Random, nullptr).Num() < 64);
		bool bUnselectedSingle = true;
		int32 Covered = 0;
		for (const TPair<FIntVector, FIntVector>& Chunk : Compress(Equal, EPCGVoxelChunkShape::Random, HalfX()))
		{
			Covered += Chunk.Value.X * Chunk.Value.Y * Chunk.Value.Z;
			if (Chunk.Key.X >= 2 || Chunk.Key.X + Chunk.Value.X > 2)
			{
				bUnselectedSingle &= Chunk.Value == FIntVector(1);
			}
		}
		TestTrue(TEXT("Random, half selected: no box reaches the unselected half"), bUnselectedSingle);
		TestEqual(TEXT("Random, half selected: the boxes still tile the block"), Covered, 64);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGVoxelSelectorPinOffsetSurfaceTest, "PCGUtils.Voxel.SelectorPin.OffsetSurface",
	PCGVoxelSelectorPinTests::SelectorPinTestFlags)

bool FPCGVoxelSelectorPinOffsetSurfaceTest::RunTest(const FString&)
{
	using namespace PCGVoxelSelectorPinTests;

	auto Offset = [](const UPCGData* In, double Amount, const UPCGData* Selector, TFunctionRef<void(UPCGVoxelOffsetSurfaceSettings&)> Edit)
	{
		UPCGVoxelOffsetSurfaceSettings* Settings = NewObject<UPCGVoxelOffsetSurfaceSettings>();
		Settings->Amount.Constant = Amount;
		Edit(*Settings);
		return SelectorPinRun<FPCGVoxelOffsetSurfaceElement>(Settings, In, Selector);
	};
	auto NoEdit = [](UPCGVoxelOffsetSurfaceSettings&) {};
	auto FirstCell = [] { return SelectorPinCellSelector([](const FIntVector& Cell) { return Cell.X == 0; }); };

	// Two lone cells far apart. Growing one cell: each becomes a 3 x 3 x 3 block (a box offset keeps corners).
	const UPCGPointArrayData* Pair = MakeVoxels({ FIntVector(0, 0, 0), FIntVector(5, 0, 0) });
	{
		const UPCGBasePointData* Out = Offset(Pair, 1.0, nullptr, NoEdit);
		TestEqual(TEXT("Grow, nothing connected: both cells grow"), Out ? Out->GetNumPoints() : -1, 54);
	}
	{
		const TSet<FIntVector> Cells = SelectorPinCells(Offset(Pair, 1.0, FirstCell(), NoEdit));
		TestEqual(TEXT("Grow, first cell selected: 27 cells round it, the other alone"), Cells.Num(), 28);
		TestTrue(TEXT("The selected cell grew"), Cells.Contains(FIntVector(1, 1, 1)));
		TestFalse(TEXT("The unselected cell did not"), Cells.Contains(FIntVector(6, 0, 0)));
	}

	// Shrinking a quarter cell: the selected cell's open faces move in, the unselected cell keeps its whole box.
	{
		const UPCGBasePointData* Out = Offset(Pair, -0.25, FirstCell(), NoEdit);
		if (TestNotNull(TEXT("Shrink, first cell selected: an output"), Out) && TestEqual(TEXT("Two points"), Out->GetNumPoints(), 2))
		{
			const TConstPCGValueRange<FTransform> Transforms = Out->GetConstTransformValueRange();
			const TConstPCGValueRange<FVector> Maxs = Out->GetConstBoundsMaxValueRange();
			for (int32 Index = 0; Index < 2; ++Index)
			{
				const bool bSelected = Transforms[Index].GetLocation().X < 250.0;
				TestEqual(*FString::Printf(TEXT("%s cell: its +X face"), bSelected ? TEXT("Selected") : TEXT("Unselected")),
					Maxs[Index].X, bSelected ? 25.0 : 50.0, 1e-6);
			}
		}
	}

	// Removing a layer: a selected cell goes, an unselected one never does.
	{
		const UPCGPointArrayData* Row3 = MakeVoxels(Block(3, 1, 1));
		TestEqual(TEXT("Remove a layer, nothing connected: every cell of a one-cell-thick row goes"),
			SelectorPinCells(Offset(Row3, -1.0, nullptr, NoEdit)).Num(), 0);
		const TSet<FIntVector> Cells = SelectorPinCells(Offset(Row3, -1.0, FirstCell(), NoEdit));
		TestEqual(TEXT("Remove a layer, first cell selected: the other two stay"), Cells.Num(), 2);
		TestFalse(TEXT("The selected cell went"), Cells.Contains(FIntVector(0, 0, 0)));
	}

	// Min Thickness Remove never deletes an unselected cell, even in a run too thin.
	{
		const UPCGBasePointData* Out = Offset(Pair, -0.25, FirstCell(), [](UPCGVoxelOffsetSurfaceSettings& Settings)
		{
			Settings.bLimitThinness = true;
			Settings.MinThickness.Constant = 0.9;
			Settings.ThinResult = EPCGVoxelOffsetThinResult::Remove;
		});
		const TSet<FIntVector> Cells = SelectorPinCells(Out);
		TestEqual(TEXT("Min Thickness Remove: only the selected thin cell goes"), Cells.Num(), 1);
		TestTrue(TEXT("The unselected cell stays"), Cells.Contains(FIntVector(5, 0, 0)));
	}

	// A selector that cannot be evaluated: an error naming it, nothing out.
	{
		UPCGVoxelTestCellSelectorData* Broken = SelectorPinCellSelector([](const FIntVector&) { return true; });
		Broken->bFailToPrepare = true;
		AddExpectedError(TEXT("Selector input 0 \\(a PCGVoxelTestCellSelectorData\\) could not be evaluated"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNull(TEXT("A selector that fails: no output"), Offset(Pair, 1.0, Broken, NoEdit));
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
