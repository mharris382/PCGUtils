// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Tests/PCGUtilsFractureTestHelpers.h"

#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Elements/Edit/PCGGeometryCollectionApplyPointsByBone.h"
#include "Elements/PCGMergeElement.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGCommon.h"

/**
 * GC_DataId: the points of several GCs, filtered and merged into one point data, must still address the bones of
 * the GC each point was made from. Bone indices overlap between collections (every fractured box here has bones
 * 0..9), so without the Data Id a consumer cannot tell them apart.
 */
namespace PCGUtilsFractureDataIdTestsLocal
{
	using namespace PCGUtilsFractureTests;

	/** Two collections with the same bone numbering: one box of 100, one of 80, each cut into a 2x2x2 grid. */
	struct FDataIdTwoCollections
	{
		const UPCGGeometryCollectionData* A = nullptr;
		const UPCGGeometryCollectionData* B = nullptr;
	};

	FDataIdTwoCollections MakeDataIdTwoCollections()
	{
		FDataIdTwoCollections Result;
		Result.A = Fracture(ToCollection(Box(100.0)), SiteGrid(2, 100.0));
		Result.B = Fracture(ToCollection(Box(80.0)), SiteGrid(2, 80.0));
		return Result;
	}

	const FBox DataIdPositiveX(FVector(0.0, -1000.0, -1000.0), FVector(1000.0, 1000.0, 1000.0));
	const FBox DataIdNegativeX(FVector(-1000.0, -1000.0, -1000.0), FVector(0.0, 1000.0, 1000.0));

	/** The engine's Merge Points node, which is what the user's graph uses between the filters and the consumer. */
	const UPCGBasePointData* DataIdMerge(TArray<const UPCGBasePointData*> Inputs)
	{
		UPCGMergeSettings* Settings = NewObject<UPCGMergeSettings>();
		TArray<TPair<FName, const UPCGData*>> Pins;
		for (const UPCGBasePointData* Input : Inputs)
		{
			Pins.Emplace(PCGPinConstants::DefaultInputLabel, Input);
		}
		return FirstOutput<UPCGBasePointData>(Run(Settings, Pins));
	}

	const UPCGUtilsGeometryCollectionSelectionFactoryData* DataIdSelection(
		const UPCGBasePointData* Points, FName DataIdAttribute = PCGUtilsGeometryCollectionIdentity::DataIdAttribute)
	{
		UPCGGeometryCollectionSelectionFromPointsSettings* Settings =
			NewObject<UPCGGeometryCollectionSelectionFromPointsSettings>();
		Settings->DataIdAttribute = DataIdAttribute;
		return FirstOutput<UPCGUtilsGeometryCollectionSelectionFactoryData>(
			Run(Settings, {{PCGGeometryCollectionSelectionFromPointsConstants::PointsInputPin, Points}}));
	}

	/** The output whose lineage matches InSource, so a test does not depend on output order. */
	const UPCGGeometryCollectionData* DataIdOutputOf(
		const TArray<FPCGTaggedData>& Outputs, const UPCGGeometryCollectionData* InSource)
	{
		for (const FPCGTaggedData& Tagged : Outputs)
		{
			const UPCGGeometryCollectionData* Data = Cast<const UPCGGeometryCollectionData>(Tagged.Data);
			if (Data && Data->GetCollectionId() == InSource->GetCollectionId())
			{
				return Data;
			}
		}
		return nullptr;
	}

	TArray<FPCGTaggedData> DataIdPrune(TArray<const UPCGGeometryCollectionData*> Collections,
		const UPCGUtilsGeometryCollectionSelectionFactoryData* Selection)
	{
		UPCGPruneGeometryCollectionSettings* Settings = NewObject<UPCGPruneGeometryCollectionSettings>();
		TArray<TPair<FName, const UPCGData*>> Pins;
		for (const UPCGGeometryCollectionData* Collection : Collections)
		{
			Pins.Emplace(PCGPruneGeometryCollectionConstants::CollectionInputPin, Collection);
		}
		Pins.Emplace(PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin, Selection);
		return Run(Settings, Pins);
	}

	/** X of every remaining piece centre. */
	TArray<double> DataIdPieceCentresX(const UPCGGeometryCollectionData* Collection)
	{
		TArray<double> Xs;
		const UPCGBasePointData* Points = BonesToPoints(Collection);
		if (Points)
		{
			for (const FTransform& Transform : Points->GetConstTransformValueRange())
			{
				Xs.Add(Transform.GetLocation().X);
			}
		}
		return Xs;
	}

	/** Bone index -> piece centre, read from GC | Bones To Points' own output. */
	TMap<int32, FVector> DataIdCentresByBone(const UPCGBasePointData* Points)
	{
		TMap<int32, FVector> Result;
		const FPCGMetadataAttribute<int32>* Bone = Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements)
			->GetConstTypedAttribute<int32>(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute);
		const auto Entries = Points->GetConstMetadataEntryValueRange();
		const auto Transforms = Points->GetConstTransformValueRange();
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			Result.Add(Bone->GetValueFromItemKey(Entries[Index]), Transforms[Index].GetLocation());
		}
		return Result;
	}

	/** Gives every point of a copy the same value of a new Double attribute (its default), standing in for a user edit. */
	UPCGPointArrayData* DataIdWithDamage(const UPCGBasePointData* Points, const FBox& Region, double Damage)
	{
		UPCGPointArrayData* Filtered = FilterPointsInBox(Points, Region);
		Filtered->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements)
			->CreateAttribute<double>(TEXT("Damage"), Damage, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
		return Filtered;
	}

	bool DataIdAll(const TArray<double>& Values, TFunctionRef<bool(double)> Predicate)
	{
		for (const double Value : Values)
		{
			if (!Predicate(Value))
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureDataIdSelectPruneTest,
	"PCGUtils.Fracture.DataId.MergedPointsSelectOwnBones",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsFractureDataIdSelectPruneTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureDataIdTestsLocal;

	const FDataIdTwoCollections GCs = MakeDataIdTwoCollections();
	if (!TestNotNull(TEXT("A fractured"), GCs.A) || !TestNotNull(TEXT("B fractured"), GCs.B))
	{
		return false;
	}
	TestEqual(TEXT("Bone numbering overlaps: same transform count"), GCs.A->NumTransforms(), GCs.B->NumTransforms());
	TestNotEqual(TEXT("Different collections have different Data Ids"), GCs.A->GetDataId(), GCs.B->GetDataId());

	const UPCGBasePointData* PointsA = BonesToPoints(GCs.A);
	const UPCGBasePointData* PointsB = BonesToPoints(GCs.B);
	if (!TestNotNull(TEXT("A points"), PointsA) || !TestNotNull(TEXT("B points"), PointsB))
	{
		return false;
	}

	// Every point carries its GC's Data Id.
	{
		const FPCGMetadataAttribute<int64>* Attribute = PointsA->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements)
			->GetConstTypedAttribute<int64>(PCGUtilsGeometryCollectionIdentity::DataIdAttribute);
		if (TestNotNull(TEXT("Bones To Points writes GC_DataId"), Attribute))
		{
			TestEqual(TEXT("GC_DataId is the collection's Data Id"),
				Attribute->GetValueFromItemKey(PointsA->GetConstMetadataEntryValueRange()[0]), GCs.A->GetDataId());
		}
	}

	// A keeps its +X half, B its -X half, then both are merged into one point data - the user's graph.
	const UPCGBasePointData* Merged = DataIdMerge({
		FilterPointsInBox(PointsA, DataIdPositiveX), FilterPointsInBox(PointsB, DataIdNegativeX)});
	if (!TestNotNull(TEXT("Merged"), Merged))
	{
		return false;
	}
	TestEqual(TEXT("Merged holds 4 + 4 points"), Merged->GetNumPoints(), 8);

	const UPCGUtilsGeometryCollectionSelectionFactoryData* Selection = DataIdSelection(Merged);
	if (!TestNotNull(TEXT("Selection"), Selection))
	{
		return false;
	}

	for (const bool bSwapOrder : {false, true})
	{
		const FString Order = bSwapOrder ? TEXT(" (B first)") : TEXT(" (A first)");
		const TArray<FPCGTaggedData> Outputs = bSwapOrder
			? DataIdPrune({GCs.B, GCs.A}, Selection)
			: DataIdPrune({GCs.A, GCs.B}, Selection);
		const UPCGGeometryCollectionData* PrunedA = DataIdOutputOf(Outputs, GCs.A);
		const UPCGGeometryCollectionData* PrunedB = DataIdOutputOf(Outputs, GCs.B);
		if (!TestNotNull(TEXT("Pruned A") + Order, PrunedA) || !TestNotNull(TEXT("Pruned B") + Order, PrunedB))
		{
			return false;
		}
		TestEqual(TEXT("A lost only its 4 +X pieces") + Order, CountPieces(PrunedA), 4);
		TestEqual(TEXT("B lost only its 4 -X pieces") + Order, CountPieces(PrunedB), 4);
		TestTrue(TEXT("A's remaining pieces are all on -X") + Order,
			DataIdAll(DataIdPieceCentresX(PrunedA), [](double X) { return X < 0.0; }));
		TestTrue(TEXT("B's remaining pieces are all on +X") + Order,
			DataIdAll(DataIdPieceCentresX(PrunedB), [](double X) { return X > 0.0; }));
	}

	// One GC whose points have no Data Id at all (the attribute name points nowhere): exactly as before.
	{
		const UPCGUtilsGeometryCollectionSelectionFactoryData* Legacy =
			DataIdSelection(FilterPointsInBox(PointsA, DataIdPositiveX), TEXT("NoSuchDataId"));
		const UPCGGeometryCollectionData* PrunedA = DataIdOutputOf(DataIdPrune({GCs.A}, Legacy), GCs.A);
		if (TestNotNull(TEXT("Single GC without a Data Id still prunes"), PrunedA))
		{
			TestEqual(TEXT("Single GC without a Data Id: 4 pieces left"), CountPieces(PrunedA), 4);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureDataIdTransformAndApplyTest,
	"PCGUtils.Fracture.DataId.MergedPointsTransformAndApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsFractureDataIdTransformAndApplyTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureDataIdTestsLocal;

	const FDataIdTwoCollections GCs = MakeDataIdTwoCollections();
	if (!TestNotNull(TEXT("A fractured"), GCs.A) || !TestNotNull(TEXT("B fractured"), GCs.B))
	{
		return false;
	}
	const UPCGBasePointData* PointsA = BonesToPoints(GCs.A);
	const UPCGBasePointData* PointsB = BonesToPoints(GCs.B);
	const TMap<int32, FVector> CentresA = DataIdCentresByBone(PointsA);
	const TMap<int32, FVector> CentresB = DataIdCentresByBone(PointsB);

	// --- Transform Bones From Points: A's +X pieces up 50, B's -X pieces up 100 ------------------------------------
	{
		const UPCGBasePointData* Merged = DataIdMerge({
			OffsetPoints(FilterPointsInBox(PointsB, DataIdNegativeX), FVector(0.0, 0.0, 100.0)),
			OffsetPoints(FilterPointsInBox(PointsA, DataIdPositiveX), FVector(0.0, 0.0, 50.0))});

		UPCGGeometryCollectionTransformBonesSettings* Settings = NewObject<UPCGGeometryCollectionTransformBonesSettings>();
		Settings->Mode = EPCGGeometryCollectionTransformBonesMode::FromPoints;
		Settings->bPointsAreWorldSpace = false;
		const TArray<FPCGTaggedData> Outputs = Run(Settings, {
			{PCGGeometryCollectionTransformBonesConstants::CollectionInputPin, GCs.A},
			{PCGGeometryCollectionTransformBonesConstants::CollectionInputPin, GCs.B},
			{PCGGeometryCollectionTransformBonesConstants::PointsInputPin, Merged}});

		const UPCGGeometryCollectionData* MovedA = DataIdOutputOf(Outputs, GCs.A);
		const UPCGGeometryCollectionData* MovedB = DataIdOutputOf(Outputs, GCs.B);
		if (!TestNotNull(TEXT("Transformed A"), MovedA) || !TestNotNull(TEXT("Transformed B"), MovedB))
		{
			return false;
		}
		TestEqual(TEXT("A transform-only revision keeps A's Data Id"), MovedA->GetDataId(), GCs.A->GetDataId());

		auto CheckMoved = [this](const TCHAR* Label, const UPCGGeometryCollectionData* Before,
			const UPCGGeometryCollectionData* After, const TMap<int32, FVector>& Centres, bool bMovePositiveX, double Lift)
		{
			const TArray<FTransform> GlobalsBefore = GlobalTransforms(Before);
			const TArray<FTransform> GlobalsAfter = GlobalTransforms(After);
			for (const TPair<int32, FVector>& Pair : Centres)
			{
				const bool bShouldMove = bMovePositiveX ? Pair.Value.X > 0.0 : Pair.Value.X < 0.0;
				const FVector Delta = GlobalsAfter[Pair.Key].GetTranslation() - GlobalsBefore[Pair.Key].GetTranslation();
				TestTrue(FString::Printf(TEXT("%s bone %d moved %s"), Label, Pair.Key, bShouldMove ? TEXT("by its own points") : TEXT("not at all")),
					Delta.Equals(FVector(0.0, 0.0, bShouldMove ? Lift : 0.0), 1e-3));
			}
		};
		CheckMoved(TEXT("A"), GCs.A, MovedA, CentresA, /*bMovePositiveX=*/true, 50.0);
		CheckMoved(TEXT("B"), GCs.B, MovedB, CentresB, /*bMovePositiveX=*/false, 100.0);
	}

	// --- Apply Points By Bone: A's +X points carry Damage 1, B's -X points Damage 2 --------------------------------
	{
		const UPCGBasePointData* Merged = DataIdMerge({
			DataIdWithDamage(PointsA, DataIdPositiveX, 1.0), DataIdWithDamage(PointsB, DataIdNegativeX, 2.0)});

		UPCGGeometryCollectionApplyPointsByBoneSettings* Settings = NewObject<UPCGGeometryCollectionApplyPointsByBoneSettings>();
		Settings->AttributeFilter = EPCGGeometryCollectionApplyAttributeFilter::Include;
		Settings->AttributeNames = {TEXT("Damage")};
		// Before routing, bones 2..9 were each named by two points (one per GC) and this failed as a duplicate.
		const TArray<FPCGTaggedData> Outputs = Run(Settings, {
			{PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin, GCs.A},
			{PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin, GCs.B},
			{PCGGeometryCollectionApplyPointsByBoneConstants::PointsInputPin, Merged}});

		for (const bool bIsA : {true, false})
		{
			const UPCGGeometryCollectionData* Source = bIsA ? GCs.A : GCs.B;
			const UPCGGeometryCollectionData* Applied = DataIdOutputOf(Outputs, Source);
			if (!TestNotNull(bIsA ? TEXT("Applied A") : TEXT("Applied B"), Applied))
			{
				return false;
			}
			const FPCGMetadataAttribute<double>* Damage = PCGUtilsGeometryCollectionBones::GetBonesDomain(*Applied)
				->GetConstTypedAttribute<double>(TEXT("Damage"));
			if (!TestNotNull(TEXT("Damage written to bones"), Damage))
			{
				return false;
			}
			for (const TPair<int32, FVector>& Pair : bIsA ? CentresA : CentresB)
			{
				const bool bWritten = bIsA ? Pair.Value.X > 0.0 : Pair.Value.X < 0.0;
				if (bWritten)
				{
					TestEqual(FString::Printf(TEXT("%s bone %d takes its own GC's Damage"), bIsA ? TEXT("A") : TEXT("B"), Pair.Key),
						Damage->GetValueFromItemKey(Pair.Key), bIsA ? 1.0 : 2.0);
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureDataIdRevisionTest,
	"PCGUtils.Fracture.DataId.RevisionsAndDeterminism",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsFractureDataIdRevisionTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureDataIdTestsLocal;

	const FDataIdTwoCollections First = MakeDataIdTwoCollections();
	const FDataIdTwoCollections Second = MakeDataIdTwoCollections();
	if (!TestNotNull(TEXT("First run"), First.A) || !TestNotNull(TEXT("Second run"), Second.A))
	{
		return false;
	}

	// Determinism: a regeneration gives the same Data Id although StateId is a fresh Guid every time.
	TestNotEqual(TEXT("StateId is per execution"), First.A->GetStateId(), Second.A->GetStateId());
	TestEqual(TEXT("Data Id is the same across two runs (A)"), First.A->GetDataId(), Second.A->GetDataId());
	TestEqual(TEXT("Data Id is the same across two runs (B)"), First.B->GetDataId(), Second.B->GetDataId());
	TestEqual(TEXT("Unfractured Data Id is the same across two runs"),
		ToCollection(Box(100.0))->GetDataId(), ToCollection(Box(100.0))->GetDataId());
	TestNotEqual(TEXT("Fracture changes the Data Id"), First.A->GetDataId(), ToCollection(Box(100.0))->GetDataId());

	// Two identical meshes on one DynMesh To GC node are still two lineages.
	{
		UPCGDynMeshToGeometryCollectionSettings* Settings = NewObject<UPCGDynMeshToGeometryCollectionSettings>();
		Settings->bMergeInputsIntoOneCollection = false;
		const UPCGDynamicMeshData* Mesh = Box(100.0);
		const TArray<FPCGTaggedData> Outputs = Run(Settings, {
			{PCGDynMeshToGeometryCollectionConstants::MeshInputPin, Mesh},
			{PCGDynMeshToGeometryCollectionConstants::MeshInputPin, Mesh}});
		TArray<int64> Ids;
		for (const FPCGTaggedData& Tagged : Outputs)
		{
			if (const UPCGGeometryCollectionData* Data = Cast<const UPCGGeometryCollectionData>(Tagged.Data))
			{
				Ids.Add(Data->GetDataId());
			}
		}
		if (TestEqual(TEXT("Two outputs"), Ids.Num(), 2))
		{
			TestNotEqual(TEXT("Identical inputs on one node get separate Data Ids"), Ids[0], Ids[1]);
		}
	}

	// A transform-only revision keeps the Data Id, so points made before it still select on it - where the old
	// StateId check rejected them.
	const UPCGBasePointData* PointsA = BonesToPoints(First.A);
	const UPCGGeometryCollectionData* Moved = TransformBones(First.A, OffsetPoints(PointsA, FVector(0.0, 0.0, 10.0)));
	if (!TestNotNull(TEXT("Transform-only revision"), Moved))
	{
		return false;
	}
	TestNotEqual(TEXT("Transform-only revision has a new StateId"), Moved->GetStateId(), First.A->GetStateId());
	TestEqual(TEXT("Transform-only revision keeps the Data Id"), Moved->GetDataId(), First.A->GetDataId());

	const UPCGBasePointData* PositiveA = FilterPointsInBox(PointsA, DataIdPositiveX);
	const UPCGGeometryCollectionData* PrunedMoved = DataIdOutputOf(DataIdPrune({Moved}, DataIdSelection(PositiveA)), First.A);
	if (TestNotNull(TEXT("Older points prune the moved revision"), PrunedMoved))
	{
		TestEqual(TEXT("Older points removed the 4 +X pieces of the moved revision"), CountPieces(PrunedMoved), 4);
		TestNotEqual(TEXT("A structural revision gets a new Data Id"), PrunedMoved->GetDataId(), First.A->GetDataId());

		// Points made before a structural revision match nothing on it: ignored, with one warning.
		AddExpectedMessagePlain(TEXT("ignored 4 point(s) whose 'GC_DataId' (Data Id Attribute) matches none of its 1 GC input(s)"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const UPCGGeometryCollectionData* Again = DataIdOutputOf(DataIdPrune({PrunedMoved}, DataIdSelection(PositiveA)), First.A);
		if (TestNotNull(TEXT("Stale points leave the pruned revision untouched"), Again))
		{
			TestEqual(TEXT("Nothing more was pruned"), CountPieces(Again), 4);
		}
	}

	// Without the Data Id, the legacy StateId check still rejects the moved revision exactly as before.
	AddExpectedError(TEXT("authored against a different collection state"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	DataIdPrune({Moved}, DataIdSelection(PositiveA, TEXT("NoSuchDataId")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureDataIdWarningsTest,
	"PCGUtils.Fracture.DataId.Warnings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsFractureDataIdWarningsTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureDataIdTestsLocal;

	const FDataIdTwoCollections GCs = MakeDataIdTwoCollections();
	const UPCGGeometryCollectionData* C = Fracture(ToCollection(Box(60.0)), SiteGrid(2, 60.0));
	if (!TestNotNull(TEXT("A"), GCs.A) || !TestNotNull(TEXT("B"), GCs.B) || !TestNotNull(TEXT("C"), C))
	{
		return false;
	}
	const UPCGBasePointData* PointsA = BonesToPoints(GCs.A);
	const UPCGBasePointData* PointsB = BonesToPoints(GCs.B);
	const UPCGBasePointData* PointsC = BonesToPoints(C);

	// Points from a GC that is not connected: ignored, one warning for the node although it has two GC inputs.
	{
		AddExpectedMessagePlain(TEXT("ignored 4 point(s) whose 'GC_DataId' (Data Id Attribute) matches none of its 2 GC input(s)"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const UPCGBasePointData* Merged = DataIdMerge({
			FilterPointsInBox(PointsA, DataIdPositiveX), FilterPointsInBox(PointsC, DataIdPositiveX)});
		const TArray<FPCGTaggedData> Outputs = DataIdPrune({GCs.A, GCs.B}, DataIdSelection(Merged));
		const UPCGGeometryCollectionData* PrunedA = DataIdOutputOf(Outputs, GCs.A);
		const UPCGGeometryCollectionData* PrunedB = DataIdOutputOf(Outputs, GCs.B);
		if (TestNotNull(TEXT("A pruned"), PrunedA) && TestNotNull(TEXT("B passed through"), PrunedB))
		{
			TestEqual(TEXT("A lost its 4 +X pieces"), CountPieces(PrunedA), 4);
			TestEqual(TEXT("B, with no points of its own, is unchanged"), CountPieces(PrunedB), 8);
			TestTrue(TEXT("B is passed through as the same object"), PrunedB == GCs.B);
		}
	}

	// No Data Id and two GC inputs: the old behaviour (the state check rejects the other GC's points on each GC) plus
	// one warning that names the setting.
	{
		AddExpectedMessagePlain(TEXT("has 2 GC inputs, but its point data carries no 'NoSuchDataId' (Data Id Attribute)"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedError(TEXT("authored against a different collection state"), EAutomationExpectedErrorFlags::Contains, 2, /*bIsRegex=*/false);
		const UPCGBasePointData* Merged = DataIdMerge({
			FilterPointsInBox(PointsA, DataIdPositiveX), FilterPointsInBox(PointsB, DataIdNegativeX)});
		DataIdPrune({GCs.A, GCs.B}, DataIdSelection(Merged, TEXT("NoSuchDataId")));
	}

	// A Data Id attribute of the wrong type names the attribute, the data and the type found.
	{
		UPCGPointArrayData* WrongType = FilterPointsInBox(PointsA, DataIdPositiveX);
		WrongType->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements)
			->CreateAttribute<double>(TEXT("WrongTypeDataId"), 1.0, false, false);
		AddExpectedError(TEXT("point attribute 'WrongTypeDataId' (Data Id Attribute) on Points input 0 is Double; it must be Integer64"),
			EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		DataIdPrune({GCs.A}, DataIdSelection(WrongType, TEXT("WrongTypeDataId")));
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS
