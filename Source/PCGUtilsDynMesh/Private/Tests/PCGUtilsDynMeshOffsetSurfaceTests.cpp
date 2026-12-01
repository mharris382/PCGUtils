// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGDynamicMeshData.h"
#include "Data/PCGDynamicMeshSelectionData.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Deform/PCGDynMeshOffsetSurface.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "OrientedBoxTypes.h"
#include "PCGContext.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"

namespace PCGUtilsDynMeshOffsetSurfaceTests
{
	/** A 100 cm box centred on the origin, EdgeVertices per edge (2: corners only; 3: plus edge and face middles), welded. */
	UE::Geometry::FDynamicMesh3 MakeOffsetBoxMesh(int32 EdgeVertices)
	{
		UE::Geometry::FGridBoxMeshGenerator Generator;
		Generator.Box = UE::Geometry::FOrientedBox3d(FVector3d::Zero(), FVector3d(50.0));
		Generator.EdgeVertices = UE::Geometry::FIndex3i(EdgeVertices, EdgeVertices, EdgeVertices);
		return UE::Geometry::FDynamicMesh3(&Generator.Generate());
	}

	UPCGDynamicMeshData* MakeOffsetData(UE::Geometry::FDynamicMesh3&& Mesh)
	{
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(MoveTemp(Mesh));
		return Data;
	}

	/** The same box with each face's corners split into their own vertices (24 vertices), as a flat-shaded export has. */
	UE::Geometry::FDynamicMesh3 MakeOffsetSplitBoxMesh()
	{
		using namespace UE::Geometry;
		const FDynamicMesh3 Welded = MakeOffsetBoxMesh(2);
		FDynamicMesh3 Split;
		TMap<TPair<FIntVector, int32>, int32> NewIDs;
		for (const int32 TriangleID : Welded.TriangleIndicesItr())
		{
			const FVector3d Normal = Welded.GetTriNormal(TriangleID);
			const FIntVector Face(FMath::RoundToInt(Normal.X), FMath::RoundToInt(Normal.Y), FMath::RoundToInt(Normal.Z));
			const FIndex3i Triangle = Welded.GetTriangle(TriangleID);
			FIndex3i NewTriangle;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const TPair<FIntVector, int32> Key(Face, Triangle[Corner]);
				if (const int32* Found = NewIDs.Find(Key))
				{
					NewTriangle[Corner] = *Found;
				}
				else
				{
					NewTriangle[Corner] = NewIDs.Add(Key, Split.AppendVertex(Welded.GetVertex(Triangle[Corner])));
				}
			}
			Split.AppendTriangle(NewTriangle);
		}
		return Split;
	}

	const UE::Geometry::FDynamicMesh3& OffsetMeshOf(const UPCGDynamicMeshData* Data) { return *Data->GetDynamicMesh()->GetMeshPtr(); }

	FPCGDataCollection RunOffset(UPCGDynMeshOffsetSurfaceSettings* Settings, const UPCGData* Input, FName Tag = NAME_None)
	{
		FPCGDataCollection Collection;
		FPCGTaggedData& Tagged = Collection.TaggedData.Emplace_GetRef();
		Tagged.Data = Input;
		Tagged.Pin = TEXT("In");
		if (!Tag.IsNone()) { Tagged.Tags.Add(Tag.ToString()); }
		Collection.TaggedData.Emplace_GetRef().Data = Settings;
		FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Collection, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			if (Element->Execute(Context.Get())) { return Context->OutputData; }
		}
		return {};
	}

	const UPCGDynamicMeshData* OffsetOutputMesh(const FPCGDataCollection& Output)
	{
		const TArray<FPCGTaggedData> Values = Output.GetInputsByPin(TEXT("Out"));
		if (Values.Num() != 1) { return nullptr; }
		const auto* Selection = Cast<UPCGDynamicMeshSelectionData>(Values[0].Data);
		return Selection ? Selection->GetSourceMeshData() : Cast<UPCGDynamicMeshData>(Values[0].Data);
	}

	/**
	 * Where a vertex of the 100 cm box goes under a box (square-corner) offset of D: each axis on which it sits on a
	 * face moves D x Scale outward, if that face's direction is in Directions.
	 */
	FVector3d OffsetExpectedBoxPosition(const FVector3d& Original, double D, int32 Directions = 0x3F, const FVector3d& Scale = FVector3d::One())
	{
		FVector3d Result = Original;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (!FMath::IsNearlyEqual(FMath::Abs(Original[Axis]), 50.0, 0.001)) { continue; }
			const bool bPositive = Original[Axis] > 0.0;
			if (Directions & (1 << (Axis * 2 + (bPositive ? 0 : 1))))
			{
				Result[Axis] += (bPositive ? 1.0 : -1.0) * D * Scale[Axis];
			}
		}
		return Result;
	}

	/** Checks every vertex against Expected(original position); returns the number that miss. */
	template <typename FExpected>
	int32 OffsetCountMisplaced(FAutomationTestBase& Test, const TCHAR* What, const UE::Geometry::FDynamicMesh3& Before,
		const UE::Geometry::FDynamicMesh3& After, FExpected&& Expected, bool bReport = true)
	{
		int32 Misplaced = 0;
		for (const int32 VertexID : Before.VertexIndicesItr())
		{
			const FVector3d Want = Expected(Before.GetVertex(VertexID));
			const FVector3d Got = After.IsVertex(VertexID) ? After.GetVertex(VertexID) : FVector3d(TNumericLimits<double>::Max());
			if (FVector3d::Dist(Want, Got) > 0.01)
			{
				if (bReport && Misplaced < 4)
				{
					Test.AddError(FString::Printf(TEXT("%s: vertex %d from %s went to %s, expected %s"), What, VertexID,
						*Before.GetVertex(VertexID).ToString(), *Got.ToString(), *Want.ToString()));
				}
				++Misplaced;
			}
		}
		return Misplaced;
	}

	template <typename T>
	void SetOffsetDataValue(UPCGData* Data, FName Name, const T& Value, bool bAddEntry)
	{
		FPCGMetadataDomain* Domain = Data->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data);
		FPCGMetadataAttribute<T>* Attribute = Domain->FindOrCreateAttribute<T>(Name, T{}, false, false, true);
		if (bAddEntry) { Domain->AddEntry(); }
		Attribute->SetValue(PCGFirstEntryKey, Value);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceGrowBoxTest,
	"PCGUtils.DynMesh.OffsetSurface.GrowBoxIsBigger", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceGrowBoxTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetBoxMesh(3));
	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	TestTrue(TEXT("Parallel Faces is the default mode"), Settings->Mode == EPCGUtilsDynMeshOffsetMode::ParallelFaces);
	Settings->Amount.Constant = 10.0;
	const UPCGDynamicMeshData* Result = OffsetOutputMesh(RunOffset(Settings, Source));
	if (!TestNotNull(TEXT("Output mesh"), Result)) { return false; }
	const UE::Geometry::FDynamicMesh3& Before = OffsetMeshOf(Source);
	const UE::Geometry::FDynamicMesh3& After = OffsetMeshOf(Result);
	TestEqual(TEXT("Same vertex count"), After.VertexCount(), Before.VertexCount());
	TestEqual(TEXT("Same triangle count"), After.TriangleCount(), Before.TriangleCount());
	const UE::Geometry::FAxisAlignedBox3d Bounds = After.GetBounds();
	TestEqual(TEXT("Grown box is 120 wide in X"), Bounds.Width(), 120.0, 0.01);
	TestEqual(TEXT("Grown box is 120 deep in Y"), Bounds.Height(), 120.0, 0.01);
	TestEqual(TEXT("Grown box is 120 tall in Z"), Bounds.Depth(), 120.0, 0.01);
	TestEqual(TEXT("Every vertex sits on the grown box (square corners, flat faces)"),
		OffsetCountMisplaced(*this, TEXT("Grow"), Before, After, [](const FVector3d& P) { return OffsetExpectedBoxPosition(P, 10.0); }), 0);
	TestEqual(TEXT("The upstream mesh is untouched"), Before.GetBounds().Width(), 100.0, 0.001);

	// Vertex Normals: a corner moves 10 along the diagonal, not 10 on each axis.
	Settings->Mode = EPCGUtilsDynMeshOffsetMode::VertexNormals;
	const UPCGDynamicMeshData* Rounded = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("Vertex Normals output"), Rounded))
	{
		const double Corner = 50.0 + 10.0 / FMath::Sqrt(3.0);
		TestEqual(TEXT("Vertex Normals: a corner moves Amount along its normal"), OffsetMeshOf(Rounded).GetBounds().Max.X, 60.0, 0.01);
		bool bFoundCorner = false;
		for (const int32 VertexID : OffsetMeshOf(Rounded).VertexIndicesItr())
		{
			const FVector3d P = OffsetMeshOf(Rounded).GetVertex(VertexID);
			bFoundCorner |= FVector3d::Dist(P, FVector3d(Corner)) < 0.01;
		}
		TestTrue(TEXT("Vertex Normals: the +X+Y+Z corner is 10 out along the diagonal"), bFoundCorner);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceDirectionsTest,
	"PCGUtils.DynMesh.OffsetSurface.DirectionsAndScale", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceDirectionsTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetBoxMesh(3));
	const UE::Geometry::FDynamicMesh3& Before = OffsetMeshOf(Source);

	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Constant = 10.0;
	Settings->Directions = static_cast<int32>(EPCGUtilsDynMeshOffsetDirections::PosZ);
	const UPCGDynamicMeshData* TopOnly = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("+Z output"), TopOnly))
	{
		TestEqual(TEXT("+Z only raises the top and moves nothing else"),
			OffsetCountMisplaced(*this, TEXT("+Z"), Before, OffsetMeshOf(TopOnly),
				[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, 10.0, 1 << 4); }), 0);
	}

	// A shrink with +Z only lowers the top: directions name the faces, not the way they move.
	Settings->Amount.Constant = -10.0;
	const UPCGDynamicMeshData* TopDown = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("+Z shrink output"), TopDown))
	{
		TestEqual(TEXT("+Z only with a negative Amount lowers the top"),
			OffsetCountMisplaced(*this, TEXT("+Z shrink"), Before, OffsetMeshOf(TopDown),
				[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, -10.0, 1 << 4); }), 0);
	}

	Settings->Amount.Constant = 10.0;
	Settings->Directions = static_cast<int32>(EPCGUtilsDynMeshOffsetDirections::All);
	Settings->AmountScale.Constant = FVector(1.0, 1.0, 0.0);
	const UPCGDynamicMeshData* Flat = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("Scale (1,1,0) output"), Flat))
	{
		TestEqual(TEXT("Amount Scale (1, 1, 0) leaves Z alone and grows sideways"),
			OffsetCountMisplaced(*this, TEXT("Scale 110"), Before, OffsetMeshOf(Flat),
				[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, 10.0, 0x3F, FVector3d(1, 1, 0)); }), 0);
	}

	Settings->AmountScale.Constant = FVector(1.0, 1.0, -1.0);
	const UPCGDynamicMeshData* Mixed = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("Scale (1,1,-1) output"), Mixed))
	{
		TestEqual(TEXT("A negative scale axis shrinks along it while the others grow"), OffsetMeshOf(Mixed).GetBounds().Depth(), 80.0, 0.01);
		TestEqual(TEXT("...and the sides still grow"), OffsetMeshOf(Mixed).GetBounds().Width(), 120.0, 0.01);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceShrinkTest,
	"PCGUtils.DynMesh.OffsetSurface.NegativeAmountShrinks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceShrinkTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetBoxMesh(3));
	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Constant = -15.0;
	const UPCGDynamicMeshData* Result = OffsetOutputMesh(RunOffset(Settings, Source));
	if (!TestNotNull(TEXT("Output mesh"), Result)) { return false; }
	TestEqual(TEXT("Shrunk box is 70 wide"), OffsetMeshOf(Result).GetBounds().Width(), 70.0, 0.01);
	TestEqual(TEXT("Every vertex sits on the shrunk box"),
		OffsetCountMisplaced(*this, TEXT("Shrink"), OffsetMeshOf(Source), OffsetMeshOf(Result),
			[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, -15.0); }), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceSelectionTest,
	"PCGUtils.DynMesh.OffsetSurface.SelectionMovesOnlySelected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	using namespace UE::Geometry;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetBoxMesh(3));
	const FDynamicMesh3& Before = OffsetMeshOf(Source);

	FGeometrySelection Selection;
	Selection.InitializeTypes(EGeometryElementType::Vertex, EGeometryTopologyType::Triangle);
	for (const int32 VertexID : Before.VertexIndicesItr())
	{
		if (Before.GetVertex(VertexID).Z > 49.0) { Selection.Selection.Add(FGeoSelectionID::MeshVertex(VertexID).Encoded()); }
	}
	auto* SelectionData = NewObject<UPCGDynamicMeshSelectionData>();
	SelectionData->Initialize(Source, MoveTemp(Selection));

	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Constant = 10.0;
	const UPCGDynamicMeshData* Result = OffsetOutputMesh(RunOffset(Settings, SelectionData));
	if (!TestNotNull(TEXT("Output mesh"), Result)) { return false; }
	TestEqual(TEXT("Selected (top) vertices take the full box offset; the rest stay"),
		OffsetCountMisplaced(*this, TEXT("Selection"), Before, OffsetMeshOf(Result), [](const FVector3d& P)
		{
			return P.Z > 49.0 ? OffsetExpectedBoxPosition(P, 10.0) : P;
		}), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceSplitVerticesTest,
	"PCGUtils.DynMesh.OffsetSurface.SplitVerticesDoNotTear", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceSplitVerticesTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetSplitBoxMesh());
	const UE::Geometry::FDynamicMesh3& Before = OffsetMeshOf(Source);
	if (!TestEqual(TEXT("Fixture has 24 split vertices"), Before.VertexCount(), 24)) { return false; }
	for (const int32 TriangleID : Before.TriangleIndicesItr())
	{
		const FVector3d Centroid = Before.GetTriCentroid(TriangleID);
		if (Before.GetTriNormal(TriangleID).Dot(Centroid) <= 0.0)
		{
			AddError(TEXT("Fixture triangle faces inward"));
			return false;
		}
	}

	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Constant = 10.0;
	TestTrue(TEXT("Treat Coincident As One is on by default"), Settings->bTreatCoincidentAsOne);
	const UPCGDynamicMeshData* Joined = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("Joined output"), Joined))
	{
		TestEqual(TEXT("Coincident on: split corners move together to the grown box's corners"),
			OffsetCountMisplaced(*this, TEXT("Joined"), Before, OffsetMeshOf(Joined),
				[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, 10.0); }), 0);
	}

	Settings->bTreatCoincidentAsOne = false;
	const UPCGDynamicMeshData* Torn = OffsetOutputMesh(RunOffset(Settings, Source));
	if (TestNotNull(TEXT("Unjoined output"), Torn))
	{
		const int32 Misplaced = OffsetCountMisplaced(*this, TEXT("Unjoined"), Before, OffsetMeshOf(Torn),
			[](const FVector3d& P) { return OffsetExpectedBoxPosition(P, 10.0); }, /*bReport=*/false);
		TestEqual(TEXT("Coincident off: each split vertex moves along its own face only (the box opens)"), Misplaced, 24);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceDataAmountTest,
	"PCGUtils.DynMesh.OffsetSurface.DataAmount", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceDataAmountTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Input = EPCGUtilsInputValueType::Attribute;
	TestFalse(TEXT("@Data Amount refuses Builders"), Settings->SupportsDeferredBuilderProcessing());

	UPCGDynamicMeshData* WithValue = MakeOffsetData(MakeOffsetBoxMesh(2));
	SetOffsetDataValue<double>(WithValue, TEXT("OffsetAmount"), 5.0, true);
	const UPCGDynamicMeshData* Result = OffsetOutputMesh(RunOffset(Settings, WithValue));
	if (TestNotNull(TEXT("@Data output"), Result))
	{
		TestEqual(TEXT("@Data.OffsetAmount 5 grows the box to 110"), OffsetMeshOf(Result).GetBounds().Width(), 110.0, 0.01);
	}

	UPCGDynamicMeshData* Without = MakeOffsetData(MakeOffsetBoxMesh(2));
	AddExpectedError(TEXT("attribute 'OffsetAmount' was not found in the input's @Data domain"), EAutomationExpectedErrorFlags::Contains, 1, false);
	const FPCGDataCollection Missing = RunOffset(Settings, Without);
	TestEqual(TEXT("A missing @Data attribute fails that input"), Missing.GetInputsByPin(TEXT("Out")).Num(), 0);

	// An exact invariant error: Max Corner Stretch below 1.
	auto* BadStretch = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	BadStretch->MaxCornerStretch = 0.5;
	AddExpectedError(TEXT("Max Corner Stretch is 0.5; it must be 1 or more."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TestEqual(TEXT("Max Corner Stretch below 1 fails the input"),
		RunOffset(BadStretch, MakeOffsetData(MakeOffsetBoxMesh(2))).GetInputsByPin(TEXT("Out")).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGDynMeshOffsetSurfaceMetadataTest,
	"PCGUtils.DynMesh.OffsetSurface.MetadataAndTagsSurvive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGDynMeshOffsetSurfaceMetadataTest::RunTest(const FString&)
{
	using namespace PCGUtilsDynMeshOffsetSurfaceTests;
	UPCGDynamicMeshData* Source = MakeOffsetData(MakeOffsetBoxMesh(2));
	SetOffsetDataValue<int32>(Source, TEXT("KeepMe"), 7, true);

	auto* Settings = NewObject<UPCGDynMeshOffsetSurfaceSettings>();
	Settings->Amount.Constant = 10.0;
	const FPCGDataCollection Output = RunOffset(Settings, Source, TEXT("MyTag"));
	const TArray<FPCGTaggedData> Values = Output.GetInputsByPin(TEXT("Out"));
	if (!TestEqual(TEXT("One output"), Values.Num(), 1)) { return false; }
	TestTrue(TEXT("Tag survives"), Values[0].Tags.Contains(TEXT("MyTag")));
	const UPCGDynamicMeshData* Result = OffsetOutputMesh(Output);
	if (!TestNotNull(TEXT("Output mesh"), Result)) { return false; }
	TestEqual(TEXT("The offset ran"), OffsetMeshOf(Result).GetBounds().Width(), 120.0, 0.01);
	const FPCGMetadataDomain* Domain = Result->ConstMetadata() ? Result->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
	const FPCGMetadataAttribute<int32>* Attribute = Domain ? Domain->GetConstTypedAttribute<int32>(TEXT("KeepMe")) : nullptr;
	if (TestNotNull(TEXT("@Data attribute survives"), Attribute))
	{
		TestEqual(TEXT("@Data value survives"), Attribute->GetValueFromItemKey(PCGFirstEntryKey), 7);
	}
	return true;
}

#endif
