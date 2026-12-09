// Copyright Max Harris

// GC | Transform Bones' Random Ranges mode and the From Points load migration (2026-12-09).

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGUtilsCustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/PCGUtilsFractureTestHelpers.h"
#include "UObject/Package.h"

namespace PCGUtilsTransformBonesRandomTests
{
	using namespace PCGUtilsFractureTests;

	const UPCGGeometryCollectionData* RandomFracturedBox()
	{
		const UPCGGeometryCollectionData* Collection = ToCollection(Box());
		return Collection ? Fracture(Collection, SiteGrid(2)) : nullptr;
	}

	const UPCGGeometryCollectionData* RandomTransformBones(
		const UPCGGeometryCollectionData* Collection,
		TFunctionRef<void(UPCGGeometryCollectionTransformBonesSettings&)> Configure,
		const UPCGUtilsGeometryCollectionSelectionFactoryData* Selection = nullptr)
	{
		UPCGGeometryCollectionTransformBonesSettings* Settings = NewObject<UPCGGeometryCollectionTransformBonesSettings>();
		Configure(*Settings);
		TArray<TPair<FName, const UPCGData*>> Inputs = {{PCGGeometryCollectionTransformBonesConstants::CollectionInputPin, Collection}};
		if (Selection)
		{
			Inputs.Add({PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, Selection});
		}
		return FirstOutput<UPCGGeometryCollectionData>(Run(Settings, Inputs));
	}

	/** Piece bounds centre in collection space. */
	FVector RandomPieceCenter(const UPCGGeometryCollectionData* Data, int32 Bone)
	{
		const TArray<FTransform> Globals = GlobalTransforms(Data);
		return Globals[Bone].TransformPosition(PCGUtilsGeometryCollectionHelpers::GetBoneLocalBounds(Data->GetCollection(), Bone).GetCenter());
	}

	bool RandomTransformsEqual(const FTransform& A, const FTransform& B, double Tolerance = 1e-4)
	{
		return A.GetTranslation().Equals(B.GetTranslation(), Tolerance)
			&& A.GetRotation().Equals(B.GetRotation(), Tolerance)
			&& A.GetScale3D().Equals(B.GetScale3D(), Tolerance);
	}

	void ConfigureSomeOfEverything(UPCGGeometryCollectionTransformBonesSettings& Settings)
	{
		Settings.OffsetMin.Constant = FVector(-20.0);
		Settings.OffsetMax.Constant = FVector(20.0);
		Settings.RotationMin.Constant = FRotator(-15.0, 0.0, -15.0);
		Settings.RotationMax.Constant = FRotator(15.0, 45.0, 15.0);
		Settings.ScaleMin.Constant = FVector(0.8);
		Settings.ScaleMax.Constant = FVector(1.2);
		Settings.bUniformScale = true;
	}

	int32 BoneIndexOfFirstPoint(const UPCGBasePointData* Points)
	{
		const FPCGMetadataDomain* Domain = Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
		const FPCGMetadataAttribute<int32>* Attribute =
			Domain->GetConstTypedAttribute<int32>(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute);
		return Attribute->GetValueFromItemKey(Points->GetConstMetadataEntryValueRange()[0]);
	}

	/** Saves Source and reads it back as a node saved at SavedVersion would load (delta-serialized). */
	UPCGGeometryCollectionTransformBonesSettings* TransformBonesLoadAs(
		const UPCGGeometryCollectionTransformBonesSettings* Source, int32 SavedVersion)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
		FObjectAndNameAsStringProxyArchive WriteProxy(Writer, false);
		const_cast<UPCGGeometryCollectionTransformBonesSettings*>(Source)->Serialize(WriteProxy);

		FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
		Reader.SetCustomVersions(Writer.GetCustomVersions());
		Reader.SetCustomVersion(FPCGUtilsCustomVersion::GUID, SavedVersion, TEXT("PCGUtilsCustomVersion"));
		FObjectAndNameAsStringProxyArchive ReadProxy(Reader, false);
		UPCGGeometryCollectionTransformBonesSettings* Loaded =
			NewObject<UPCGGeometryCollectionTransformBonesSettings>(GetTransientPackage());
		Loaded->Serialize(ReadProxy);
		return Loaded;
	}

	bool HasInputPin(const UPCGSettings* Settings, FName Label)
	{
		return Settings->AllInputPinProperties().ContainsByPredicate([Label](const FPCGPinProperties& Pin) { return Pin.Label == Label; });
	}
}

class FPCGUtilsTransformBonesRandomWarningTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsTransformBonesRandomWarningTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogWarnings() override { return true; }
};

/** New nodes are Random Ranges, with no Points pin; zero ranges hand the input itself on. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesRandomZeroTest,
	"PCGUtils.Fracture.TransformBones.Random.ZeroRangesChangeNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesRandomZeroTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const UPCGGeometryCollectionTransformBonesSettings* Fresh = NewObject<UPCGGeometryCollectionTransformBonesSettings>();
	TestTrue(TEXT("A new node is in Random Ranges mode"), Fresh->Mode == EPCGGeometryCollectionTransformBonesMode::Random);
	TestFalse(TEXT("Random Ranges has no Points pin"), HasInputPin(Fresh, PCGGeometryCollectionTransformBonesConstants::PointsInputPin));
	TestTrue(TEXT("Random Ranges keeps the Selection pin"), HasInputPin(Fresh, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin));
	TestTrue(TEXT("Random Ranges uses the node Seed"), Fresh->UseSeed());

	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }

	const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings&) {});
	TestEqual(TEXT("Zero ranges pass the input through unchanged (same object, same state)"), Result, Source);

	// Ranges that are set but collapse to zero (min == max == 0, scale 1) are the same thing.
	const UPCGGeometryCollectionData* Collapsed = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
	{
		Settings.bUniformScale = true;
		Settings.bAbsoluteOffset = true;
		Settings.Pivot = EPCGGeometryCollectionRandomTransformPivot::BoneOrigin;
	});
	TestEqual(TEXT("Zero ranges change nothing under any pivot or offset space"), Collapsed, Source);
	return true;
}

/** The same collection and Seed give the same result; another Seed another; pruning other bones reshuffles nothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesRandomDeterministicTest,
	"PCGUtils.Fracture.TransformBones.Random.Deterministic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesRandomDeterministicTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }

	auto WithSeed = [](int32 Seed)
	{
		return [Seed](UPCGGeometryCollectionTransformBonesSettings& Settings)
		{
			ConfigureSomeOfEverything(Settings);
			Settings.Seed = Seed;
		};
	};

	const UPCGGeometryCollectionData* First = RandomTransformBones(Source, WithSeed(7));
	const UPCGGeometryCollectionData* Second = RandomTransformBones(Source, WithSeed(7));
	const UPCGGeometryCollectionData* Other = RandomTransformBones(Source, WithSeed(8));
	if (!TestNotNull(TEXT("First run"), First) || !TestNotNull(TEXT("Second run"), Second) || !TestNotNull(TEXT("Other seed"), Other))
	{
		return false;
	}
	TestNotEqual(TEXT("Something moved: a new state"), First->GetStateId(), Source->GetStateId());
	TestEqual(TEXT("Same lineage"), First->GetCollectionId(), Source->GetCollectionId());

	const TArray<FTransform> Before = GlobalTransforms(Source);
	const TArray<FTransform> A = GlobalTransforms(First);
	const TArray<FTransform> B = GlobalTransforms(Second);
	const TArray<FTransform> C = GlobalTransforms(Other);
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Source->GetCollection(), Pieces);
	if (!TestTrue(TEXT("Several pieces"), Pieces.Num() >= 4)) { return false; }

	bool bAnyDiffersBySeed = false;
	for (int32 Bone = 0; Bone < Before.Num(); ++Bone)
	{
		TestTrue(FString::Printf(TEXT("Bone %d: the same seed gives the same transform"), Bone), RandomTransformsEqual(A[Bone], B[Bone], 1e-9));
		bAnyDiffersBySeed |= !RandomTransformsEqual(A[Bone], C[Bone]);
	}
	TestTrue(TEXT("Another seed gives another result"), bAnyDiffersBySeed);

	// Pieces get different transforms from each other (the bone identity is part of the seed).
	const FTransform DeltaFirst = A[Pieces[0]].GetRelativeTransform(Before[Pieces[0]]);
	const FTransform DeltaSecond = A[Pieces[1]].GetRelativeTransform(Before[Pieces[1]]);
	TestFalse(TEXT("Two pieces do not share one random transform"), RandomTransformsEqual(DeltaFirst, DeltaSecond));

	// Remove one piece. The survivors are reindexed, but each keeps exactly the random transform it had.
	const UPCGBasePointData* Points = BonesToPoints(Source);
	int32 VictimPoint = INDEX_NONE;
	for (int32 PointIndex = 0; PointIndex < Points->GetNumPoints() && VictimPoint == INDEX_NONE; ++PointIndex)
	{
		if (BoneIndexOfFirstPoint(FilterPointsByIndex(Points, {PointIndex})) == Pieces.Last())
		{
			VictimPoint = PointIndex;
		}
	}
	if (!TestTrue(TEXT("Found the point of the last piece"), VictimPoint != INDEX_NONE)) { return false; }
	const UPCGBasePointData* Victim = FilterPointsByIndex(Points, {VictimPoint});
	const UPCGGeometryCollectionData* Pruned = Prune(Source, SelectionFromPoints(Victim));
	if (!TestNotNull(TEXT("Pruned a piece"), Pruned)) { return false; }
	const UPCGGeometryCollectionData* PrunedResult = RandomTransformBones(Pruned, WithSeed(7));
	if (!TestNotNull(TEXT("Random on the pruned collection"), PrunedResult)) { return false; }

	const TArray<FTransform> PrunedBefore = GlobalTransforms(Pruned);
	const TArray<FTransform> PrunedAfter = GlobalTransforms(PrunedResult);
	int32 Compared = 0;
	for (int32 Bone = 0; Bone < PrunedBefore.Num(); ++Bone)
	{
		if (!PCGUtilsGeometryCollectionHierarchy::IsPiece(Pruned->GetCollection(), Bone)) { continue; }
		const int32 SourceBone = PCGUtilsGeometryCollectionIdentity::FindBoneById(
			Source->GetCollection(), PCGUtilsGeometryCollectionIdentity::GetBoneId(Pruned->GetCollection(), Bone));
		if (!TestTrue(FString::Printf(TEXT("Pruned bone %d traces back to the source"), Bone), SourceBone != INDEX_NONE)) { continue; }
		TestTrue(FString::Printf(TEXT("Piece %d (was %d) keeps its random transform after another piece is removed"), Bone, SourceBone),
			RandomTransformsEqual(PrunedAfter[Bone], A[SourceBone], 1e-3));
		++Compared;
	}
	TestTrue(TEXT("Compared the surviving pieces"), Compared >= 3);
	return true;
}

/** Each range does what it says and nothing else. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesRandomRangesTest,
	"PCGUtils.Fracture.TransformBones.Random.RangesRespected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesRandomRangesTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Source->GetCollection(), Pieces);
	const TArray<FTransform> Before = GlobalTransforms(Source);

	// Offset only, along the collection axes.
	{
		const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
		{
			Settings.OffsetMin.Constant = FVector(-10.0, 5.0, 0.0);
			Settings.OffsetMax.Constant = FVector(10.0, 15.0, 0.0);
			Settings.bAbsoluteOffset = true;
		});
		if (!TestNotNull(TEXT("Offset run"), Result)) { return false; }
		const TArray<FTransform> After = GlobalTransforms(Result);
		for (const int32 Piece : Pieces)
		{
			const FVector Moved = RandomPieceCenter(Result, Piece) - RandomPieceCenter(Source, Piece);
			TestTrue(FString::Printf(TEXT("Piece %d offset %s is inside X -10..10, Y 5..15, Z 0"), Piece, *Moved.ToString()),
				Moved.X >= -10.0 - 1e-3 && Moved.X <= 10.0 + 1e-3 && Moved.Y >= 5.0 - 1e-3 && Moved.Y <= 15.0 + 1e-3 && FMath::IsNearlyZero(Moved.Z, 1e-3));
			TestTrue(FString::Printf(TEXT("Piece %d kept its rotation and scale"), Piece),
				After[Piece].GetRotation().Equals(Before[Piece].GetRotation(), 1e-5) && After[Piece].GetScale3D().Equals(Before[Piece].GetScale3D(), 1e-5));
		}
	}

	// Rotation only, about the bone centre.
	{
		const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
		{
			Settings.RotationMin.Constant = FRotator(0.0, 10.0, 0.0);
			Settings.RotationMax.Constant = FRotator(0.0, 30.0, 0.0);
		});
		if (!TestNotNull(TEXT("Rotation run"), Result)) { return false; }
		const TArray<FTransform> After = GlobalTransforms(Result);
		for (const int32 Piece : Pieces)
		{
			const FRotator Turned = (After[Piece].GetRotation() * Before[Piece].GetRotation().Inverse()).Rotator();
			TestTrue(FString::Printf(TEXT("Piece %d yaw %.3f is inside 10..30 with no pitch or roll"), Piece, Turned.Yaw),
				Turned.Yaw >= 10.0 - 1e-2 && Turned.Yaw <= 30.0 + 1e-2 && FMath::IsNearlyZero(Turned.Pitch, 1e-2) && FMath::IsNearlyZero(Turned.Roll, 1e-2));
			TestTrue(FString::Printf(TEXT("Piece %d turned in place about its centre"), Piece),
				RandomPieceCenter(Result, Piece).Equals(RandomPieceCenter(Source, Piece), 1e-3));
		}
	}

	// Uniform scale only, about the bone centre.
	{
		const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
		{
			Settings.ScaleMin.Constant = FVector(0.5, 7.0, 7.0);
			Settings.ScaleMax.Constant = FVector(2.0, 9.0, 9.0);
			Settings.bUniformScale = true;
		});
		if (!TestNotNull(TEXT("Scale run"), Result)) { return false; }
		const TArray<FTransform> After = GlobalTransforms(Result);
		for (const int32 Piece : Pieces)
		{
			const FVector Scale = After[Piece].GetScale3D() / Before[Piece].GetScale3D();
			TestTrue(FString::Printf(TEXT("Piece %d scale %s is uniform, from the X range 0.5..2"), Piece, *Scale.ToString()),
				Scale.X >= 0.5 - 1e-4 && Scale.X <= 2.0 + 1e-4 && FMath::IsNearlyEqual(Scale.X, Scale.Y, 1e-5) && FMath::IsNearlyEqual(Scale.X, Scale.Z, 1e-5));
			TestTrue(FString::Printf(TEXT("Piece %d scaled about its centre"), Piece),
				RandomPieceCenter(Result, Piece).Equals(RandomPieceCenter(Source, Piece), 1e-3));
		}
	}

	// Snap Variation: every offset is a whole number of steps.
	{
		const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
		{
			Settings.OffsetMin.Constant = FVector(-30.0);
			Settings.OffsetMax.Constant = FVector(30.0);
			Settings.bAbsoluteOffset = true;
			Settings.SnapPosition = EPCGGeometryCollectionVariationSnapping::SnapVariation;
			Settings.OffsetSnap = FVector(10.0);
		});
		if (!TestNotNull(TEXT("Snapped run"), Result)) { return false; }
		for (const int32 Piece : Pieces)
		{
			const FVector Moved = RandomPieceCenter(Result, Piece) - RandomPieceCenter(Source, Piece);
			const FVector Steps = Moved / 10.0;
			TestTrue(FString::Printf(TEXT("Piece %d offset %s is a whole number of 10 cm steps"), Piece, *Moved.ToString()),
				FMath::IsNearlyEqual(Steps.X, FMath::RoundToDouble(Steps.X), 1e-4) && FMath::IsNearlyEqual(Steps.Y, FMath::RoundToDouble(Steps.Y), 1e-4)
				&& FMath::IsNearlyEqual(Steps.Z, FMath::RoundToDouble(Steps.Z), 1e-4));
		}
	}
	return true;
}

/** A Selection limits the move to exactly its bones. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesRandomSelectionTest,
	"PCGUtils.Fracture.TransformBones.Random.SelectionLimitsBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesRandomSelectionTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }
	const UPCGBasePointData* Points = BonesToPoints(Source);
	const UPCGBasePointData* Chosen = FilterPointsByIndex(Points, {0});
	const int32 SelectedBone = BoneIndexOfFirstPoint(Chosen);
	const UPCGUtilsGeometryCollectionSelectionFactoryData* Selection = SelectionFromPoints(Chosen);
	if (!TestNotNull(TEXT("Built a selection"), Selection)) { return false; }

	const UPCGGeometryCollectionData* Result = RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
	{
		ConfigureSomeOfEverything(Settings);
	}, Selection);
	if (!TestNotNull(TEXT("Transform Bones produced a collection"), Result)) { return false; }

	const TArray<FTransform> Before = GlobalTransforms(Source);
	const TArray<FTransform> After = GlobalTransforms(Result);
	for (int32 Bone = 0; Bone < Before.Num(); ++Bone)
	{
		if (Bone == SelectedBone)
		{
			TestFalse(TEXT("The selected bone moved"), RandomTransformsEqual(After[Bone], Before[Bone]));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("Unselected bone %d did not move"), Bone), RandomTransformsEqual(After[Bone], Before[Bone], 1e-6));
		}
	}
	return true;
}

/** Ranges read from Bones attributes give each bone its own range; a missing attribute names itself. */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesRandomAttributeTest, FPCGUtilsTransformBonesRandomWarningTestBase,
	"PCGUtils.Fracture.TransformBones.Random.PerBoneAttributes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesRandomAttributeTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Source->GetCollection(), Pieces);
	const int32 Turner = Pieces[1];

	// Yaw exactly 90 on one piece (min == max), nothing elsewhere.
	UPCGGeometryCollectionData* Annotated = CastChecked<UPCGGeometryCollectionData>(Source->DuplicateData(nullptr, true));
	FPCGMetadataDomain* Bones = PCGUtilsGeometryCollectionBones::GetMutableBonesDomain(*Annotated);
	FPCGMetadataAttribute<FRotator>* TurnMin = Bones->CreateAttribute<FRotator>(TEXT("TurnMin"), FRotator::ZeroRotator, true, true);
	FPCGMetadataAttribute<FRotator>* TurnMax = Bones->CreateAttribute<FRotator>(TEXT("TurnMax"), FRotator::ZeroRotator, true, true);
	TurnMin->SetValue(Turner, FRotator(0.0, 90.0, 0.0));
	TurnMax->SetValue(Turner, FRotator(0.0, 90.0, 0.0));

	const UPCGGeometryCollectionData* Result = RandomTransformBones(Annotated, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
	{
		Settings.RotationMin.SetAttribute(TEXT("TurnMin"));
		Settings.RotationMax.SetAttribute(TEXT("@Bones.TurnMax"));
	});
	if (!TestNotNull(TEXT("Transform Bones produced a collection"), Result)) { return false; }

	const TArray<FTransform> Before = GlobalTransforms(Source);
	const TArray<FTransform> After = GlobalTransforms(Result);
	for (const int32 Piece : Pieces)
	{
		const FRotator Turned = (After[Piece].GetRotation() * Before[Piece].GetRotation().Inverse()).Rotator();
		if (Piece == Turner)
		{
			TestTrue(FString::Printf(TEXT("The annotated piece turned 90 degrees (yaw %.3f)"), Turned.Yaw), FMath::IsNearlyEqual(Turned.Yaw, 90.0, 1e-2));
		}
		else
		{
			TestTrue(FString::Printf(TEXT("Piece %d with a zero range did not move"), Piece), RandomTransformsEqual(After[Piece], Before[Piece], 1e-6));
		}
	}
	const FPCGMetadataAttribute<FRotator>* Kept = PCGUtilsGeometryCollectionBones::GetBonesDomain(*Result)->GetConstTypedAttribute<FRotator>(TEXT("TurnMax"));
	TestTrue(TEXT("Bones attributes are kept on the output"), Kept && Kept->GetValueFromItemKey(Turner).Equals(FRotator(0.0, 90.0, 0.0)));

	AddExpectedError(TEXT("Offset Max (input 0): attribute 'NoSuchOffset' was not found on the bones"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	TestNull(TEXT("A missing range attribute is an error"), RandomTransformBones(Source, [](UPCGGeometryCollectionTransformBonesSettings& Settings)
	{
		Settings.OffsetMax.SetAttribute(TEXT("NoSuchOffset"));
	}));
	return true;
}

/** A node saved before Random Ranges loads in From Points mode with its Points pin; new nodes stay as saved. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsTransformBonesLegacyLoadTest,
	"PCGUtils.Fracture.TransformBones.LegacyLoadIsFromPoints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsTransformBonesLegacyLoadTest::RunTest(const FString&)
{
	using namespace PCGUtilsTransformBonesRandomTests;

	const int32 Old = FPCGUtilsCustomVersion::TransformBonesRandomRanges - 1;
	const int32 Latest = FPCGUtilsCustomVersion::LatestVersion;

	// An old node never saved a Mode (the property did not exist), and its other settings must survive.
	UPCGGeometryCollectionTransformBonesSettings* OldNode = NewObject<UPCGGeometryCollectionTransformBonesSettings>();
	OldNode->bApplyScale = true;
	const UPCGGeometryCollectionTransformBonesSettings* LoadedOld = TransformBonesLoadAs(OldNode, Old);
	TestTrue(TEXT("An old node loads in From Points mode"), LoadedOld->Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints);
	TestTrue(TEXT("Its Points pin is there, so its wire survives"), HasInputPin(LoadedOld, PCGGeometryCollectionTransformBonesConstants::PointsInputPin));
	TestTrue(TEXT("Its saved settings are kept"), LoadedOld->bApplyScale);

	const UPCGGeometryCollectionTransformBonesSettings* LoadedNew = TransformBonesLoadAs(NewObject<UPCGGeometryCollectionTransformBonesSettings>(), Latest);
	TestTrue(TEXT("A new node saved in Random Ranges stays there"), LoadedNew->Mode == EPCGGeometryCollectionTransformBonesMode::Random);
	TestFalse(TEXT("And has no Points pin"), HasInputPin(LoadedNew, PCGGeometryCollectionTransformBonesConstants::PointsInputPin));

	UPCGGeometryCollectionTransformBonesSettings* NewFromPoints = NewObject<UPCGGeometryCollectionTransformBonesSettings>();
	NewFromPoints->Mode = EPCGGeometryCollectionTransformBonesMode::FromPoints;
	TestTrue(TEXT("A new node saved in From Points stays there"),
		TransformBonesLoadAs(NewFromPoints, Latest)->Mode == EPCGGeometryCollectionTransformBonesMode::FromPoints);

	// And an old node behaves as before: an untouched round trip through its Points pin moves nothing.
	const UPCGGeometryCollectionData* Source = RandomFracturedBox();
	if (!TestNotNull(TEXT("Fractured a box"), Source)) { return false; }
	UPCGGeometryCollectionTransformBonesSettings* Runner = TransformBonesLoadAs(NewObject<UPCGGeometryCollectionTransformBonesSettings>(), Old);
	Runner->bPointsAreWorldSpace = false;
	const FVector Offset(0.0, 0.0, 40.0);
	const UPCGGeometryCollectionData* Result = FirstOutput<UPCGGeometryCollectionData>(PCGUtilsFractureTests::Run(Runner, {
		{PCGGeometryCollectionTransformBonesConstants::CollectionInputPin, Source},
		{PCGGeometryCollectionTransformBonesConstants::PointsInputPin, PCGUtilsFractureTests::OffsetPoints(PCGUtilsFractureTests::BonesToPoints(Source), Offset)}}));
	if (!TestNotNull(TEXT("The loaded old node ran"), Result)) { return false; }
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Source->GetCollection(), Pieces);
	for (const int32 Piece : Pieces)
	{
		TestTrue(FString::Printf(TEXT("Piece %d moved by its point's offset"), Piece),
			RandomPieceCenter(Result, Piece).Equals(RandomPieceCenter(Source, Piece) + Offset, 1e-2));
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
