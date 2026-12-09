// Copyright Max Harris

// GC | Explode and GC | To DynMesh's interior-face / bubble options (2026-12-08).

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Data/PCGUtilsGeometryCollectionPieceMesh.h"
#include "Elements/Edit/PCGGeometryCollectionExplode.h"
#include "Elements/Fracture/PCGPlanarFracture.h"
#include "Generators/GridBoxMeshGenerator.h"
#include "Geometry/PCGUtilsDynMeshShells.h"
#include "MeshQueries.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Tests/PCGUtilsFractureTestHelpers.h"

namespace PCGUtilsFractureExplodeTests
{
	using namespace PCGUtilsFractureTests;
	using namespace UE::Geometry;

	/** Box -> GC -> Fracture | Slice with the given cutting planes per axis (planes through the middle). */
	const UPCGGeometryCollectionData* SlicedBox(int32 X, int32 Y, int32 Z)
	{
		UPCGSliceFractureSettings* Slice = NewObject<UPCGSliceFractureSettings>();
		Slice->SlicesX = X;
		Slice->SlicesY = Y;
		Slice->SlicesZ = Z;
		const UPCGUtilsFractureFactoryData* Operation = FirstOutput<UPCGUtilsFractureFactoryData>(Run(Slice, {}));
		const UPCGGeometryCollectionData* Collection = ToCollection(Box());
		if (!Operation || !Collection) { return nullptr; }
		return FirstOutput<UPCGGeometryCollectionData>(Run(NewObject<UPCGFractureGeometryCollectionSettings>(), {
			{PCGFractureGeometryCollectionConstants::CollectionInputPin, Collection},
			{PCGUtilsFractureFactoryConstants::FracturesInputPin, Operation}}));
	}

	TArray<FPCGTaggedData> RunExplode(const UPCGGeometryCollectionData* Collection, TFunctionRef<void(UPCGGeometryCollectionExplodeSettings&)> Configure)
	{
		UPCGGeometryCollectionExplodeSettings* Settings = NewObject<UPCGGeometryCollectionExplodeSettings>();
		Configure(*Settings);
		return Run(Settings, {{PCGGeometryCollectionExplodeConstants::CollectionInputPin, Collection}});
	}

	const UPCGGeometryCollectionData* Explode(const UPCGGeometryCollectionData* Collection, TFunctionRef<void(UPCGGeometryCollectionExplodeSettings&)> Configure)
	{
		return FirstOutput<UPCGGeometryCollectionData>(RunExplode(Collection, Configure));
	}

	/** Piece bounds centre in collection space. */
	FVector PieceCenter(const UPCGGeometryCollectionData* Data, int32 Bone)
	{
		const TArray<FTransform> Globals = GlobalTransforms(Data);
		return Globals[Bone].TransformPosition(PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(Data->GetCollection(), Bone).GetCenter());
	}

	const UPCGDynamicMeshData* ToSolid(const UPCGGeometryCollectionData* Collection, EPCGGeometryCollectionInteriorFaces Mode, bool bBubbles = false)
	{
		UPCGGeometryCollectionToDynMeshSettings* Settings = NewObject<UPCGGeometryCollectionToDynMeshSettings>();
		Settings->InteriorFaces = Mode;
		Settings->bRemoveBubbles = bBubbles;
		return FirstOutput<UPCGDynamicMeshData>(Run(Settings, {{PCGGeometryCollectionToDynMeshConstants::CollectionInputPin, Collection}}));
	}

	int32 CountInternal(const FDynamicMesh3& InMesh)
	{
		const FDynamicMeshPolygroupAttribute* Layer = FindLayer(InMesh, PCGUtilsGeometryCollectionPieceMesh::InternalFacePolygroupLayerName());
		int32 Count = 0;
		if (Layer)
		{
			for (const int32 TriangleID : InMesh.TriangleIndicesItr()) { Count += Layer->GetValue(TriangleID) == 2 ? 1 : 0; }
		}
		return Count;
	}

	void AppendBox(FDynamicMesh3& InOutMesh, const FVector& Center, double Size, bool bFlip = false)
	{
		FGridBoxMeshGenerator Generator;
		Generator.Box = FOrientedBox3d(Center, FVector3d(Size * 0.5));
		Generator.EdgeVertices = FIndex3i(1, 1, 1);
		Generator.Generate();
		FDynamicMesh3 Part(&Generator);
		if (bFlip) { Part.ReverseOrientation(); }
		const int32 Offset = InOutMesh.MaxVertexID();
		for (const int32 VertexID : Part.VertexIndicesItr()) { InOutMesh.AppendVertex(Part.GetVertex(VertexID)); }
		for (const int32 TriangleID : Part.TriangleIndicesItr())
		{
			const FIndex3i Tri = Part.GetTriangle(TriangleID);
			InOutMesh.AppendTriangle(Tri.A + Offset, Tri.B + Offset, Tri.C + Offset);
		}
	}
}

class FPCGUtilsFractureExplodeWarningTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsFractureExplodeWarningTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureExplodeConstantTest,
	"PCGUtils.Fracture.Explode.ConstantAmount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureExplodeConstantTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureExplodeTests;
	const UPCGGeometryCollectionData* Sliced = SlicedBox(1, 0, 0);
	if (!TestNotNull(TEXT("A sliced box"), Sliced)) { return false; }
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Sliced->GetCollection(), Pieces);
	if (!TestEqual(TEXT("One plane halves the box"), Pieces.Num(), 2)) { return false; }

	const UPCGGeometryCollectionData* Exploded = Explode(Sliced, [](UPCGGeometryCollectionExplodeSettings& Settings) { Settings.Amount.Constant = 0.5; });
	if (!TestNotNull(TEXT("Explode output"), Exploded)) { return false; }
	TestNotEqual(TEXT("Rest transforms changed: a new state"), Exploded->GetStateId(), Sliced->GetStateId());

	// By hand: the halves are centred at x = -25 and +25 about a centre at 0, so 0.5 moves each 12.5 further out.
	for (const int32 Piece : Pieces)
	{
		const FVector Before = PieceCenter(Sliced, Piece);
		const FVector After = PieceCenter(Exploded, Piece);
		const double Side = FMath::Sign(Before.X);
		TestTrue(FString::Printf(TEXT("Piece %d starts at x = %+.0f"), Piece, Side * 25.0), FMath::IsNearlyEqual(Before.X, Side * 25.0, 1e-3));
		TestTrue(FString::Printf(TEXT("Piece %d moved to x = %+.1f (was %s, now %s)"), Piece, Side * 37.5, *Before.ToString(), *After.ToString()),
			After.Equals(FVector(Side * 37.5, Before.Y, Before.Z), 1e-3));
	}

	// Per-axis scale: (0, 1, 1) leaves X alone, so nothing moves on this slice.
	const UPCGGeometryCollectionData* Flat = Explode(Sliced, [](UPCGGeometryCollectionExplodeSettings& Settings)
	{
		Settings.Amount.Constant = 0.5;
		Settings.AxisScale = FVector(0.0, 1.0, 1.0);
	});
	TestEqual(TEXT("A zero axis scale on the only spread axis passes the input through"), Flat, Sliced);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureExplodePerBoneTest, FPCGUtilsFractureExplodeWarningTestBase,
	"PCGUtils.Fracture.Explode.PerBoneAmount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureExplodePerBoneTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureExplodeTests;
	const UPCGGeometryCollectionData* Sliced = SlicedBox(1, 1, 0);
	if (!TestNotNull(TEXT("A sliced box"), Sliced)) { return false; }
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Sliced->GetCollection(), Pieces);
	if (!TestEqual(TEXT("Four pieces"), Pieces.Num(), 4)) { return false; }

	// ExplodeAmount 1 on one piece, 0 elsewhere.
	const int32 Mover = Pieces[1];
	UPCGGeometryCollectionData* Annotated = CastChecked<UPCGGeometryCollectionData>(Sliced->DuplicateData(nullptr, true));
	FPCGMetadataAttribute<double>* Amount = PCGUtilsGeometryCollectionBones::GetMutableBonesDomain(*Annotated)
		->CreateAttribute<double>(TEXT("ExplodeAmount"), 0.0, true, true);
	Amount->SetValue(Mover, 1.0);
	// And something to keep: a Bones and an @Data attribute.
	Annotated->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data)->CreateAttribute<int32>(TEXT("Batch"), 42, false, true);

	const UPCGGeometryCollectionData* Exploded = Explode(Annotated, [](UPCGGeometryCollectionExplodeSettings& Settings)
	{
		Settings.Amount.SetAttribute(TEXT("ExplodeAmount"));
	});
	if (!TestNotNull(TEXT("Explode output"), Exploded)) { return false; }
	for (const int32 Piece : Pieces)
	{
		const FVector Before = PieceCenter(Sliced, Piece);
		const FVector After = PieceCenter(Exploded, Piece);
		if (Piece == Mover)
		{
			TestTrue(TEXT("The piece with amount 1 doubled its distance from the centre"), After.Equals(Before * 2.0, 1e-3));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("Piece %d with amount 0 did not move"), Piece), After.Equals(Before, 1e-6));
		}
	}

	// Metadata preserved.
	const FPCGMetadataAttribute<double>* KeptAmount =
		PCGUtilsGeometryCollectionBones::GetBonesDomain(*Exploded)->GetConstTypedAttribute<double>(TEXT("ExplodeAmount"));
	TestTrue(TEXT("Bones values are kept"), KeptAmount && KeptAmount->GetValueFromItemKey(Mover) == 1.0 && KeptAmount->GetValueFromItemKey(Pieces[0]) == 0.0);
	const FPCGMetadataAttribute<int32>* Batch = Exploded->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Data)->GetConstTypedAttribute<int32>(TEXT("Batch"));
	TestTrue(TEXT("@Data values are kept"), Batch && Batch->GetValueFromItemKey(PCGFirstEntryKey) == 42);
	TestEqual(TEXT("Same lineage"), Exploded->GetCollectionId(), Sliced->GetCollectionId());

	// @Data amount: one value for the collection.
	UPCGGeometryCollectionData* DataAmount = CastChecked<UPCGGeometryCollectionData>(Sliced->DuplicateData(nullptr, true));
	DataAmount->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Data)->CreateAttribute<double>(TEXT("ExplodeAmount"), 0.5, true, true);
	const UPCGGeometryCollectionData* FromData = Explode(DataAmount, [](UPCGGeometryCollectionExplodeSettings& Settings)
	{
		Settings.Amount.SetAttribute(TEXT("@Data.ExplodeAmount"));
	});
	TestTrue(TEXT("@Data amount moves every piece by its own offset"), FromData && PieceCenter(FromData, Pieces[0]).Equals(PieceCenter(Sliced, Pieces[0]) * 1.5, 1e-3));

	// A missing attribute names the setting, the attribute and the elements.
	AddExpectedError(TEXT("attribute 'NoSuchAmount' was not found on the bones"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	TestNull(TEXT("A missing amount attribute is an error"), Explode(Sliced, [](UPCGGeometryCollectionExplodeSettings& Settings)
	{
		Settings.Amount.SetAttribute(TEXT("NoSuchAmount"));
	}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureExplodeIdentityTest,
	"PCGUtils.Fracture.Explode.ZeroIsIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureExplodeIdentityTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureExplodeTests;
	const UPCGGeometryCollectionData* Sliced = SlicedBox(1, 1, 1);
	if (!TestNotNull(TEXT("A sliced box"), Sliced)) { return false; }

	FPCGDataCollection Input;
	FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
	Tagged.Pin = PCGGeometryCollectionExplodeConstants::CollectionInputPin;
	Tagged.Data = Sliced;
	Tagged.Tags.Add(TEXT("KeepMe"));
	UPCGGeometryCollectionExplodeSettings* Settings = NewObject<UPCGGeometryCollectionExplodeSettings>();
	Settings->Amount.Constant = 0.0;
	Input.TaggedData.Emplace_GetRef().Data = Settings;
	FPCGElementPtr Element = Settings->GetElement();
	TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
	Context->AsyncState.bIsRunningOnMainThread = true;
	Context->AsyncState.NumAvailableTasks = 1;
	for (int32 Iteration = 0; Iteration < 32 && !Element->Execute(Context.Get()); ++Iteration) {}

	const TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;
	if (TestEqual(TEXT("One output"), Outputs.Num(), 1))
	{
		TestEqual(TEXT("Amount 0 passes the very input through"), Outputs[0].Data.Get(), static_cast<const UPCGData*>(Sliced));
		TestTrue(TEXT("Tags are kept"), Outputs[0].Tags.Contains(TEXT("KeepMe")));
	}

	// All Levels and a chosen level also run.
	const UPCGGeometryCollectionData* All = Explode(Sliced, [](UPCGGeometryCollectionExplodeSettings& S)
	{
		S.Amount.Constant = 0.5;
		S.ExplodeLevel = EPCGGeometryCollectionExplodeLevel::AllLevels;
		S.Center = EPCGGeometryCollectionExplodeCenter::MovingBonesAverage;
	});
	TestNotNull(TEXT("All Levels explodes"), All);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureToDynMeshInteriorTest, FPCGUtilsFractureExplodeWarningTestBase,
	"PCGUtils.Fracture.ToDynMesh.InteriorFaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureToDynMeshInteriorTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureExplodeTests;
	const UPCGGeometryCollectionData* Sliced = SlicedBox(1, 1, 0);
	if (!TestNotNull(TEXT("A sliced box"), Sliced)) { return false; }
	const double Volume = BoxSize * BoxSize * BoxSize;
	const double Area = 6.0 * BoxSize * BoxSize;

	// Defaults unchanged: Keep, no bubble removal, internal faces still there.
	const UPCGGeometryCollectionToDynMeshSettings* Defaults = GetDefault<UPCGGeometryCollectionToDynMeshSettings>();
	TestTrue(TEXT("Interior Faces defaults to Keep"), Defaults->InteriorFaces == EPCGGeometryCollectionInteriorFaces::Keep);
	TestFalse(TEXT("Remove Bubbles defaults to off"), Defaults->bRemoveBubbles);
	const UPCGDynamicMeshData* Kept = ToDynMesh(Sliced);
	TestTrue(TEXT("Default output still has the internal faces"), Kept && CountInternal(Mesh(Kept)) > 0);

	for (const EPCGGeometryCollectionInteriorFaces Mode : {EPCGGeometryCollectionInteriorFaces::ByInternalFlag,
		EPCGGeometryCollectionInteriorFaces::ByUnion, EPCGGeometryCollectionInteriorFaces::Auto})
	{
		const FString Name = UEnum::GetDisplayValueAsText(Mode).ToString();
		const UPCGDynamicMeshData* Solid = ToSolid(Sliced, Mode);
		if (!TestNotNull(*FString::Printf(TEXT("%s: output"), *Name), Solid)) { continue; }
		const FDynamicMesh3& Result = Mesh(Solid);
		const FVector2d VolumeArea = TMeshQueries<FDynamicMesh3>::GetVolumeArea(Result);
		AddInfo(FString::Printf(TEXT("%s: %d triangles, volume %.3f, area %.3f, open edges %d"), *Name, Result.TriangleCount(),
			VolumeArea.X, VolumeArea.Y, PCGUtilsDynMeshShells::CountBoundaryEdges(Result)));
		TestEqual(*FString::Printf(TEXT("%s: closed"), *Name), PCGUtilsDynMeshShells::CountBoundaryEdges(Result), 0);
		TestTrue(*FString::Printf(TEXT("%s: the box's volume"), *Name), FMath::IsNearlyEqual(VolumeArea.X, Volume, Volume * 1e-3));
		TestTrue(*FString::Printf(TEXT("%s: the box's area (no interior faces)"), *Name), FMath::IsNearlyEqual(VolumeArea.Y, Area, Area * 1e-3));
		TestEqual(*FString::Printf(TEXT("%s: no internal triangles"), *Name), CountInternal(Result), 0);
	}

	// A moved piece: the flag method leaves holes and says so; union stays closed with all of the volume.
	const UPCGGeometryCollectionData* Exploded = Explode(Sliced, [](UPCGGeometryCollectionExplodeSettings& Settings) { Settings.Amount.Constant = 0.2; });
	if (TestNotNull(TEXT("Exploded"), Exploded))
	{
		const UPCGDynamicMeshData* Flagged = ToSolid(Exploded, EPCGGeometryCollectionInteriorFaces::ByInternalFlag);
		TestTrue(TEXT("Flag method on moved pieces is open (and warned)"), Flagged && PCGUtilsDynMeshShells::CountBoundaryEdges(Mesh(Flagged)) > 0);
		const UPCGDynamicMeshData* United = ToSolid(Exploded, EPCGGeometryCollectionInteriorFaces::ByUnion);
		if (TestNotNull(TEXT("Union on moved pieces"), United))
		{
			TestEqual(TEXT("Union on moved pieces is closed"), PCGUtilsDynMeshShells::CountBoundaryEdges(Mesh(United)), 0);
			TestTrue(TEXT("Union on moved pieces keeps all the volume"),
				FMath::IsNearlyEqual(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh(United)).X, Volume, Volume * 1e-3));
		}
		const UPCGDynamicMeshData* Auto = ToSolid(Exploded, EPCGGeometryCollectionInteriorFaces::Auto);
		TestTrue(TEXT("Auto falls back to union and stays closed"), Auto && PCGUtilsDynMeshShells::CountBoundaryEdges(Mesh(Auto)) == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureRemoveBubblesTest,
	"PCGUtils.Fracture.ToDynMesh.RemoveBubbles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureRemoveBubblesTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureExplodeTests;
	// An outer box, a solid box inside it, an inward-facing void inside it, and a separate box outside.
	FDynamicMesh3 Shells;
	AppendBox(Shells, FVector::ZeroVector, 100.0);
	AppendBox(Shells, FVector(-20.0, 0.0, 0.0), 20.0);
	AppendBox(Shells, FVector(20.0, 0.0, 0.0), 20.0, /*bFlip=*/true);
	AppendBox(Shells, FVector(300.0, 0.0, 0.0), 50.0);

	const PCGUtilsDynMeshShells::FEnclosedShellsResult Result = PCGUtilsDynMeshShells::RemoveEnclosedShells(Shells);
	TestEqual(TEXT("Four shells"), Result.NumShells, 4);
	TestEqual(TEXT("Four closed shells"), Result.NumClosedShells, 4);
	TestEqual(TEXT("The enclosed solid and the enclosed void are removed"), Result.NumRemoved, 2);
	const FVector2d VolumeArea = TMeshQueries<FDynamicMesh3>::GetVolumeArea(Shells);
	TestTrue(TEXT("The outer box and the exterior island remain"),
		FMath::IsNearlyEqual(VolumeArea.X, 100.0 * 100.0 * 100.0 + 50.0 * 50.0 * 50.0, 1.0));

	// Through the node: a sliced box has no bubbles, so nothing changes.
	const UPCGGeometryCollectionData* Sliced = SlicedBox(1, 0, 0);
	const UPCGDynamicMeshData* WithBubbles = Sliced ? ToSolid(Sliced, EPCGGeometryCollectionInteriorFaces::ByInternalFlag, true) : nullptr;
	TestTrue(TEXT("Remove Bubbles keeps a solid with none"), WithBubbles
		&& FMath::IsNearlyEqual(TMeshQueries<FDynamicMesh3>::GetVolumeArea(Mesh(WithBubbles)).X, BoxSize * BoxSize * BoxSize, 1.0));
	return true;
}

#endif
