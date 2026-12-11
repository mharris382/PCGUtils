// Copyright Max Harris

// Geometry Collection bone attributes (2026-12-08): the Bones metadata domain, stock attribute nodes on GC data, the
// carry across fracture / prune / separate, the count and order guards, the CRC, Bones To Points copying and
// GC | Apply Points By Bone.

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_TESTS

#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Elements/Edit/PCGGeometryCollectionApplyPointsByBone.h"
#include "Elements/Edit/PCGSeparateGeometryCollectionSelection.h"
#include "Elements/Metadata/PCGMetadataMathsOpElement.h"
#include "Elements/PCGCreateAttribute.h"
#include "Elements/PCGDeleteAttributesElement.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "Serialization/ArchiveCrc32.h"
#include "Tests/PCGUtilsFractureTestHelpers.h"

namespace PCGUtilsFractureBoneAttributeTests
{
	using namespace PCGUtilsFractureTests;
	namespace Bones = PCGUtilsGeometryCollectionBones;

	const FName Hardness = TEXT("Hardness");

	/** A duplicate of InData whose Bones attribute Name holds Value(bone) for every bone. */
	UPCGGeometryCollectionData* WithBoneValues(const UPCGGeometryCollectionData* InData, FName Name, TFunctionRef<double(int32)> Value)
	{
		UPCGGeometryCollectionData* Out = CastChecked<UPCGGeometryCollectionData>(InData->DuplicateData(nullptr, true));
		FPCGMetadataDomain* Domain = Bones::GetMutableBonesDomain(*Out);
		FPCGMetadataAttribute<double>* Attribute = Domain->FindOrCreateAttribute<double>(Name, 0.0, true, true);
		for (int32 Bone = 0; Bone < Out->NumTransforms(); ++Bone)
		{
			Attribute->SetValue(Bone, Value(Bone));
		}
		return Out;
	}

	const FPCGMetadataAttribute<double>* BoneAttribute(const UPCGGeometryCollectionData* Data, FName Name)
	{
		const FPCGMetadataDomain* Domain = Data ? Bones::GetBonesDomain(*Data) : nullptr;
		return Domain ? Domain->GetConstTypedAttribute<double>(Name) : nullptr;
	}

	double BoneValue(const UPCGGeometryCollectionData* Data, FName Name, int32 Bone)
	{
		const FPCGMetadataAttribute<double>* Attribute = BoneAttribute(Data, Name);
		return Attribute ? Attribute->GetValueFromItemKey(Bone) : TNumericLimits<double>::Lowest();
	}

	/** The source bone with the same id, or INDEX_NONE. */
	int32 SourceBoneOf(const UPCGGeometryCollectionData* Source, const UPCGGeometryCollectionData* Target, int32 TargetBone)
	{
		return PCGUtilsGeometryCollectionIdentity::FindBoneById(Source->GetCollection(),
			PCGUtilsGeometryCollectionIdentity::GetBoneId(Target->GetCollection(), TargetBone));
	}

	uint32 Crc(const UPCGData* Data)
	{
		// Full-data CRC, as the graph cache computes it for data that supports it.
		return Data->GetOrComputeCrc(/*bFullDataCrc=*/true).GetValue();
	}

	FName FirstInputPin(const UPCGSettings* Settings)
	{
		const TArray<FPCGPinProperties> Pins = Settings->AllInputPinProperties();
		return Pins.IsEmpty() ? PCGPinConstants::DefaultInputLabel : Pins[0].Label;
	}

	const UPCGGeometryCollectionData* Fractured()
	{
		return Fracture(ToCollection(Box()), SiteGrid(2));
	}

	/** GC | Apply Points By Bone with default settings. */
	const UPCGGeometryCollectionData* ApplyPoints(const UPCGGeometryCollectionData* Collection, const UPCGBasePointData* Points,
		TFunctionRef<void(UPCGGeometryCollectionApplyPointsByBoneSettings&)> Configure = [](UPCGGeometryCollectionApplyPointsByBoneSettings&) {})
	{
		UPCGGeometryCollectionApplyPointsByBoneSettings* Settings = NewObject<UPCGGeometryCollectionApplyPointsByBoneSettings>();
		Configure(*Settings);
		return FirstOutput<UPCGGeometryCollectionData>(Run(Settings, {
			{PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin, Collection},
			{PCGGeometryCollectionApplyPointsByBoneConstants::PointsInputPin, Points}}));
	}

	/** A copy of the points with a double attribute set per point from its bone index. */
	UPCGPointArrayData* PointsWithValue(const UPCGBasePointData* Points, FName Name, TFunctionRef<double(int32)> FromBone)
	{
		TArray<int32> All;
		for (int32 Index = 0; Index < Points->GetNumPoints(); ++Index) { All.Add(Index); }
		UPCGPointArrayData* Copy = FilterPointsByIndex(Points, All);
		FPCGMetadataDomain* Domain = Copy->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		const FPCGMetadataAttribute<int32>* BoneIndex = Domain->GetConstTypedAttribute<int32>(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute);
		FPCGMetadataAttribute<double>* Attribute = Domain->FindOrCreateAttribute<double>(Name, 0.0, true, true);
		TPCGValueRange<int64> Entries = Copy->GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < Copy->GetNumPoints(); ++Index)
		{
			if (Entries[Index] == PCGInvalidEntryKey) { Domain->InitializeOnSet(Entries[Index]); }
			Attribute->SetValue(Entries[Index], FromBone(BoneIndex->GetValueFromItemKey(Entries[Index])));
		}
		return Copy;
	}
}

class FPCGUtilsFractureBoneAttributeErrorTestBase : public FAutomationTestBase
{
public:
	FPCGUtilsFractureBoneAttributeErrorTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask) {}
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureBoneDomainTest,
	"PCGUtils.Fracture.BoneAttributes.Domain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureBoneDomainTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const UPCGGeometryCollectionData* Collection = Fractured();
	if (!TestNotNull(TEXT("A fractured collection"), Collection)) { return false; }

	TestNotNull(TEXT("GC data has metadata"), Collection->ConstMetadata());
	TestEqual(TEXT("One Bones entry per bone, root and clusters included"), Bones::NumEntries(*Collection), Collection->NumTransforms());
	TestTrue(TEXT("No user attributes on a collection nobody annotated (existing graphs unchanged)"), Bones::GetUserAttributeNames(*Collection).IsEmpty());
	TestNotNull(TEXT("The order guard is written"), Bones::GetBonesDomain(*Collection)->GetConstTypedAttribute<int64>(Bones::DefaultGuardAttribute));

	FPCGAttributePropertySelector Selector;
	Selector.Update(TEXT("@Bones.Hardness"));
	TestTrue(TEXT("@Bones maps to the Elements domain"), Collection->GetMetadataDomainIDFromSelector(Selector) == PCGMetadataDomainID::Elements);
	Selector.Update(TEXT("Hardness"));
	TestTrue(TEXT("A bare name means the default domain, which is Bones"),
		Collection->GetMetadataDomainIDFromSelector(Selector) == PCGMetadataDomainID::Default
		&& Collection->GetDefaultMetadataDomainID() == PCGMetadataDomainID::Elements);
	Selector.Update(TEXT("@Data.Hardness"));
	TestTrue(TEXT("@Data maps to the Data domain"), Collection->GetMetadataDomainIDFromSelector(Selector) == PCGMetadataDomainID::Data);

	FText Error;
	TestTrue(TEXT("A published collection validates"), Bones::Validate(*Collection, FText::FromString(TEXT("Test")), 0, Error));

	// DuplicateData copies the metadata and shares the collection state.
	const UPCGGeometryCollectionData* Annotated = WithBoneValues(Collection, Hardness, [](int32 Bone) { return Bone * 2.0; });
	const UPCGGeometryCollectionData* Duplicate = CastChecked<UPCGGeometryCollectionData>(Annotated->DuplicateData(nullptr, true));
	TestEqual(TEXT("A duplicate keeps the state"), Duplicate->GetStateId(), Collection->GetStateId());
	TestEqual(TEXT("A duplicate copies bone values"), BoneValue(Duplicate, Hardness, 3), 6.0);

	// CRC: the values are part of the data's identity for caching.
	const UPCGGeometryCollectionData* Same = WithBoneValues(Collection, Hardness, [](int32 Bone) { return Bone * 2.0; });
	const UPCGGeometryCollectionData* Changed = WithBoneValues(Collection, Hardness, [](int32 Bone) { return Bone == 3 ? 7.0 : Bone * 2.0; });
	TestEqual(TEXT("Same values give the same CRC"), Crc(Same), Crc(Annotated));
	TestNotEqual(TEXT("Changing one bone value changes the CRC"), Crc(Changed), Crc(Annotated));
	TestNotEqual(TEXT("Adding a bone attribute changes the CRC"), Crc(Annotated), Crc(Collection));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureBoneStockNodesTest,
	"PCGUtils.Fracture.BoneAttributes.StockNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureBoneStockNodesTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const UPCGGeometryCollectionData* Collection = Fractured();
	if (!TestNotNull(TEXT("A fractured collection"), Collection)) { return false; }

	// Create Attribute: a bare name writes the Bones domain.
	UPCGAddAttributeSettings* Create = NewObject<UPCGAddAttributeSettings>();
	Create->OutputTarget.Update(Hardness.ToString());
	Create->AttributeTypes.Type = EPCGMetadataTypes::Double;
	Create->AttributeTypes.DoubleValue = 2.0;
	const UPCGGeometryCollectionData* Created = FirstOutput<UPCGGeometryCollectionData>(Run(Create, {{FirstInputPin(Create), Collection}}));
	if (!TestNotNull(TEXT("Create Attribute outputs GC data"), Created)) { return false; }
	TestEqual(TEXT("Still one entry per bone"), Bones::NumEntries(*Created), Created->NumTransforms());
	TestEqual(TEXT("The collection state is unchanged"), Created->GetStateId(), Collection->GetStateId());
	TestEqual(TEXT("Every bone reads the created value"), BoneValue(Created, Hardness, Created->NumTransforms() - 1), 2.0);

	// Attribute Math: per-bone read and write.
	UPCGMetadataMathsSettings* Maths = NewObject<UPCGMetadataMathsSettings>();
	Maths->Operation = EPCGMetadataMathsOperation::Add;
	Maths->InputSource1.Update(Hardness.ToString());
	Maths->InputSource2.Update(Hardness.ToString());
	Maths->OutputTarget.Update(TEXT("Doubled"));
	const TArray<FPCGPinProperties> MathsPins = Maths->AllInputPinProperties();
	TArray<TPair<FName, const UPCGData*>> MathsInputs;
	for (const FPCGPinProperties& Pin : MathsPins) { MathsInputs.Add({Pin.Label, Created}); }
	const UPCGGeometryCollectionData* Summed = FirstOutput<UPCGGeometryCollectionData>(Run(Maths, MathsInputs));
	if (TestNotNull(TEXT("Attribute Math outputs GC data"), Summed))
	{
		TestEqual(TEXT("Math wrote one value per bone"), BoneValue(Summed, TEXT("Doubled"), 1), 4.0);
		TestEqual(TEXT("Still one entry per bone after Math"), Bones::NumEntries(*Summed), Summed->NumTransforms());
	}

	// Delete Attributes.
	UPCGDeleteAttributesSettings* Delete = NewObject<UPCGDeleteAttributesSettings>();
	Delete->Operation = EPCGAttributeFilterOperation::DeleteSelectedAttributes;
	Delete->SelectedAttributes = Hardness.ToString();
	const UPCGGeometryCollectionData* Deleted = FirstOutput<UPCGGeometryCollectionData>(Run(Delete, {{FirstInputPin(Delete), Created}}));
	if (TestNotNull(TEXT("Delete Attributes outputs GC data"), Deleted))
	{
		TestNull(TEXT("The attribute is gone"), BoneAttribute(Deleted, Hardness));
		TestEqual(TEXT("Still one entry per bone after Delete"), Bones::NumEntries(*Deleted), Deleted->NumTransforms());
		FText Error;
		TestTrue(TEXT("Deleted output still validates"), Bones::Validate(*Deleted, FText::FromString(TEXT("Test")), 0, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureBoneCarryTest,
	"PCGUtils.Fracture.BoneAttributes.CarriedThroughMutations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureBoneCarryTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const UPCGGeometryCollectionData* Solid = ToCollection(Box());
	if (!TestNotNull(TEXT("A collection"), Solid) || !TestEqual(TEXT("Root plus the box bone"), Solid->NumTransforms(), 2)) { return false; }

	// Root 1, the box 7: every piece cut from the box must inherit 7.
	const UPCGGeometryCollectionData* Annotated = WithBoneValues(Solid, Hardness, [](int32 Bone) { return Bone == 0 ? 1.0 : 7.0; });
	const UPCGGeometryCollectionData* Cut = Fracture(Annotated, SiteGrid(2));
	if (!TestNotNull(TEXT("Fracture ran"), Cut)) { return false; }
	TestEqual(TEXT("Fracture output has one entry per bone"), Bones::NumEntries(*Cut), Cut->NumTransforms());
	TArray<int32> Pieces;
	PCGUtilsGeometryCollectionHierarchy::GatherPieces(Cut->GetCollection(), Pieces);
	bool bInherited = !Pieces.IsEmpty();
	for (const int32 Piece : Pieces) { bInherited &= BoneValue(Cut, Hardness, Piece) == 7.0; }
	TestTrue(TEXT("New pieces inherit their ancestor's value"), bInherited);
	TestEqual(TEXT("The root keeps its own value"), BoneValue(Cut, Hardness, 0), 1.0);

	// Distinct per bone, then prune half: survivors keep exactly their own values.
	const UPCGGeometryCollectionData* Distinct = WithBoneValues(Cut, Hardness, [](int32 Bone) { return 100.0 + Bone; });
	const UPCGBasePointData* Points = BonesToPoints(Distinct);
	if (!TestNotNull(TEXT("Bones To Points ran"), Points)) { return false; }

	// Bones To Points copies the Bones attribute onto the points.
	{
		const FPCGMetadataDomain* PointDomain = Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements);
		const FPCGMetadataAttribute<double>* Copied = PointDomain->GetConstTypedAttribute<double>(Hardness);
		const FPCGMetadataAttribute<int32>* BoneIndex = PointDomain->GetConstTypedAttribute<int32>(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute);
		if (TestNotNull(TEXT("Bones To Points copied the Bones attribute"), Copied) && BoneIndex)
		{
			bool bMatch = true;
			const auto Entries = Points->GetConstMetadataEntryValueRange();
			for (int32 Index = 0; Index < Entries.Num(); ++Index)
			{
				bMatch &= Copied->GetValueFromItemKey(Entries[Index]) == 100.0 + BoneIndex->GetValueFromItemKey(Entries[Index]);
			}
			TestTrue(TEXT("Each point carries its own bone's value"), bMatch);
		}
		TestNull(TEXT("The guard is not copied onto points"), PointDomain->GetConstTypedAttribute<int64>(Bones::DefaultGuardAttribute));

		UPCGGeometryCollectionBonesToPointsSettings* Off = NewObject<UPCGGeometryCollectionBonesToPointsSettings>();
		Off->bOutputToWorldSpace = false;
		Off->bCopyBoneAttributes = false;
		const UPCGBasePointData* Plain = FirstOutput<UPCGBasePointData>(Run(Off, {{PCGGeometryCollectionBonesToPointsConstants::CollectionInputPin, Distinct}}));
		TestTrue(TEXT("Copy Bone Attributes off copies nothing"),
			Plain && !Plain->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements)->HasAttribute(Hardness));
	}

	TArray<int32> Half;
	for (int32 Index = 0; Index < Points->GetNumPoints(); Index += 2) { Half.Add(Index); }
	const UPCGGeometryCollectionData* Pruned = Prune(Distinct, SelectionFromPoints(FilterPointsByIndex(Points, Half)));
	if (TestNotNull(TEXT("Prune ran"), Pruned))
	{
		TestTrue(TEXT("Prune removed bones"), Pruned->NumTransforms() < Distinct->NumTransforms());
		TestEqual(TEXT("Prune output has one entry per bone"), Bones::NumEntries(*Pruned), Pruned->NumTransforms());
		bool bKept = true;
		for (int32 Bone = 0; Bone < Pruned->NumTransforms(); ++Bone)
		{
			const int32 Source = SourceBoneOf(Distinct, Pruned, Bone);
			bKept &= Source != INDEX_NONE && BoneValue(Pruned, Hardness, Bone) == 100.0 + Source;
		}
		TestTrue(TEXT("Every surviving bone keeps its own value (matched by bone id)"), bKept);
	}

	UPCGSeparateGeometryCollectionSelectionSettings* Separate = NewObject<UPCGSeparateGeometryCollectionSelectionSettings>();
	const TArray<FPCGTaggedData> Halves = Run(Separate, {
		{PCGSeparateGeometryCollectionSelectionConstants::CollectionInputPin, Distinct},
		{PCGSeparateGeometryCollectionSelectionConstants::SelectionInputPin, SelectionFromPoints(FilterPointsByIndex(Points, Half))}});
	int32 NumHalves = 0;
	bool bSeparateKept = true;
	for (const FPCGTaggedData& Tagged : Halves)
	{
		const UPCGGeometryCollectionData* Part = Cast<UPCGGeometryCollectionData>(Tagged.Data);
		if (!Part) { continue; }
		++NumHalves;
		bSeparateKept &= Bones::NumEntries(*Part) == Part->NumTransforms();
		for (int32 Bone = 0; Bone < Part->NumTransforms(); ++Bone)
		{
			const int32 Source = SourceBoneOf(Distinct, Part, Bone);
			bSeparateKept &= Source != INDEX_NONE && BoneValue(Part, Hardness, Bone) == 100.0 + Source;
		}
	}
	TestEqual(TEXT("Separate emits two halves"), NumHalves, 2);
	TestTrue(TEXT("Both halves keep each bone's own value"), bSeparateKept);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureBoneGuardsTest, FPCGUtilsFractureBoneAttributeErrorTestBase,
	"PCGUtils.Fracture.BoneAttributes.Guards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureBoneGuardsTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const UPCGGeometryCollectionData* Collection = Fractured();
	if (!TestNotNull(TEXT("A fractured collection"), Collection)) { return false; }
	const int32 NumBones = Collection->NumTransforms();

	// Count: one entry too many.
	UPCGGeometryCollectionData* Extra = WithBoneValues(Collection, Hardness, [](int32 Bone) { return Bone; });
	Bones::GetMutableBonesDomain(*Extra)->AddEntry();
	AddExpectedError(FString::Printf(TEXT("the Bones domain has %d entries but the collection has %d bones"), NumBones + 1, NumBones),
		EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	TestNull(TEXT("A miscounted collection is rejected"), BonesToPoints(Extra));

	// Order: Sort Attributes descending on a per-bone value reverses the entries under an unchanged collection.
	UClass* SortClass = FindObject<UClass>(nullptr, TEXT("/Script/PCG.PCGSortAttributesSettings"));
	if (TestNotNull(TEXT("Sort Attributes exists"), SortClass))
	{
		UPCGSettings* Sort = NewObject<UPCGSettings>(GetTransientPackage(), SortClass);
		FArrayProperty* EntriesProperty = CastField<FArrayProperty>(SortClass->FindPropertyByName(TEXT("SortAttributes")));
		FStructProperty* EntryProperty = EntriesProperty ? CastField<FStructProperty>(EntriesProperty->Inner) : nullptr;
		if (TestNotNull(TEXT("Sort Attributes has a SortAttributes array"), EntryProperty))
		{
			FScriptArrayHelper Helper(EntriesProperty, EntriesProperty->ContainerPtrToValuePtr<void>(Sort));
			if (Helper.Num() == 0) { Helper.AddValue(); }
			void* Entry = Helper.GetRawPtr(0);
			FStructProperty* SourceProperty = CastField<FStructProperty>(EntryProperty->Struct->FindPropertyByName(TEXT("InputSource")));
			FProperty* MethodProperty = EntryProperty->Struct->FindPropertyByName(TEXT("SortMethod"));
			if (SourceProperty && MethodProperty)
			{
				SourceProperty->ContainerPtrToValuePtr<FPCGAttributePropertyInputSelector>(Entry)->Update(Hardness.ToString());
				if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(MethodProperty))
				{
					EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Entry), static_cast<int64>(1));
				}
				else if (FByteProperty* ByteProperty = CastField<FByteProperty>(MethodProperty))
				{
					ByteProperty->SetIntPropertyValue(ByteProperty->ContainerPtrToValuePtr<void>(Entry), static_cast<uint64>(1));
				}
				const UPCGGeometryCollectionData* Ascending = WithBoneValues(Collection, Hardness, [](int32 Bone) { return Bone; });
				const UPCGGeometryCollectionData* Sorted = FirstOutput<UPCGGeometryCollectionData>(Run(Sort, {{FirstInputPin(Sort), Ascending}}));
				if (TestNotNull(TEXT("Sort Attributes outputs GC data"), Sorted))
				{
					TestEqual(TEXT("Sort reversed the values"), BoneValue(Sorted, Hardness, 0), static_cast<double>(NumBones - 1));
					AddExpectedError(TEXT("the Bones entries were reordered"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
					TestNull(TEXT("A reordered collection is rejected"), BonesToPoints(Sorted));
				}
			}
		}
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureApplyPointsByBoneTest, FPCGUtilsFractureBoneAttributeErrorTestBase,
	"PCGUtils.Fracture.BoneAttributes.ApplyPointsByBone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureApplyPointsByBoneTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const UPCGGeometryCollectionData* Collection = WithBoneValues(Fractured(), Hardness, [](int32) { return -1.0; });
	const UPCGBasePointData* Points = BonesToPoints(Collection);
	if (!TestNotNull(TEXT("Bone points"), Points)) { return false; }

	// Round trip: edit the copied attribute on the points, write it back.
	const UPCGPointArrayData* Edited = PointsWithValue(Points, Hardness, [](int32 Bone) { return Bone * 2.0; });
	const UPCGGeometryCollectionData* Applied = ApplyPoints(Collection, Edited);
	if (TestNotNull(TEXT("Apply Points By Bone outputs GC data"), Applied))
	{
		TestEqual(TEXT("Attributes only: the collection state is unchanged"), Applied->GetStateId(), Collection->GetStateId());
		TArray<int32> Pieces;
		PCGUtilsGeometryCollectionHierarchy::GatherPieces(Applied->GetCollection(), Pieces);
		bool bWritten = !Pieces.IsEmpty();
		for (const int32 Piece : Pieces) { bWritten &= BoneValue(Applied, Hardness, Piece) == Piece * 2.0; }
		TestTrue(TEXT("Every piece took its point's value"), bWritten);
		TestEqual(TEXT("A bone with no point keeps its value"), BoneValue(Applied, Hardness, 0), -1.0);
		TestNull(TEXT("Identity attributes are not written to bones"),
			Bones::GetBonesDomain(*Applied)->GetConstAttribute(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute));
	}

	// Include writes a new attribute.
	const UPCGPointArrayData* WithNew = PointsWithValue(Points, TEXT("Wear"), [](int32 Bone) { return Bone + 0.5; });
	const UPCGGeometryCollectionData* Included = ApplyPoints(Collection, WithNew, [](UPCGGeometryCollectionApplyPointsByBoneSettings& Settings)
	{
		Settings.AttributeFilter = EPCGGeometryCollectionApplyAttributeFilter::Include;
		Settings.AttributeNames = {TEXT("Wear")};
	});
	TestTrue(TEXT("Include adds a new Bones attribute"), Included && BoneAttribute(Included, TEXT("Wear")) != nullptr);
	TestTrue(TEXT("The default filter skips attributes the bones do not have"),
		ApplyPoints(Collection, WithNew) && BoneAttribute(ApplyPoints(Collection, WithNew), TEXT("Wear")) == nullptr);

	// Errors, each naming the exact failure.
	AddExpectedError(TEXT("has no attribute 'NoSuchIndex' (Bone Index Attribute Name)"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	TestNull(TEXT("Missing bone index attribute"), ApplyPoints(Collection, Edited, [](UPCGGeometryCollectionApplyPointsByBoneSettings& Settings)
	{
		Settings.BoneIndexAttributeName = TEXT("NoSuchIndex");
	}));

	{
		UPCGPointArrayData* OutOfRange = FilterPointsByIndex(Edited, {0});
		FPCGMetadataDomain* Domain = OutOfRange->MutableMetadata()->GetMetadataDomain(PCGMetadataDomainID::Elements);
		FPCGMetadataAttribute<int32>* BoneIndex = static_cast<FPCGMetadataAttribute<int32>*>(Domain->GetMutableAttribute(PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute));
		BoneIndex->SetValue(OutOfRange->GetMetadataEntryValueRange()[0], 999);
		AddExpectedError(TEXT("point 0 of Points input 0 has 'GC_BoneIndex' = 999"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(TEXT("Out-of-range bone index"), ApplyPoints(Collection, OutOfRange));
	}

	{
		UPCGPointArrayData* Duplicated = FilterPointsByIndex(Edited, {0, 0});
		AddExpectedError(TEXT("is named by point 0 of Points input 0 and again by point 1 of Points input 0"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(TEXT("Duplicate bone"), ApplyPoints(Collection, Duplicated));
	}

	// Stale points: taken before a prune.
	TArray<int32> Half;
	for (int32 Index = 0; Index < Points->GetNumPoints(); Index += 2) { Half.Add(Index); }
	const UPCGGeometryCollectionData* Pruned = Prune(Collection, SelectionFromPoints(FilterPointsByIndex(Points, Half)));
	if (Pruned)
	{
		// With GC_DataId (the default), points from before a prune match no GC input: ignored, one warning.
		AddExpectedMessagePlain(TEXT("(Data Id Attribute) matches none of its 1 GC input(s)"),
			ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestNotNull(TEXT("Stale points with a Data Id are ignored, not fatal"), ApplyPoints(Pruned, Edited));

		// Without it, the legacy state check still refuses them.
		AddExpectedError(TEXT("the points were taken from a different collection or an earlier state"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(TEXT("Stale points without a Data Id are refused"), ApplyPoints(Pruned, Edited, [](UPCGGeometryCollectionApplyPointsByBoneSettings& Settings)
		{
			Settings.DataIdAttributeName = TEXT("NoSuchDataId");
		}));
	}
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGUtilsFractureBoneGuardNameTest, FPCGUtilsFractureBoneAttributeErrorTestBase,
	"PCGUtils.Fracture.BoneAttributes.GuardName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FPCGUtilsFractureBoneGuardNameTest::RunTest(const FString&)
{
	using namespace PCGUtilsFractureBoneAttributeTests;
	const FName CustomGuard = TEXT("MyBoneGuard");

	// The name chosen where the lineage starts.
	UPCGDynMeshToGeometryCollectionSettings* FromMesh = NewObject<UPCGDynMeshToGeometryCollectionSettings>();
	FromMesh->BoneGuardAttributeName = CustomGuard;
	const UPCGGeometryCollectionData* Start = FirstOutput<UPCGGeometryCollectionData>(
		Run(FromMesh, {{PCGDynMeshToGeometryCollectionConstants::MeshInputPin, Box()}}));
	if (!TestNotNull(TEXT("GC | From DynMesh with a custom guard name"), Start)) { return false; }
	TestEqual(TEXT("The data carries the chosen name"), Start->GetBoneGuardAttributeName(), CustomGuard);
	TestNotNull(TEXT("The guard is written under the chosen name"), Bones::GetBonesDomain(*Start)->GetConstTypedAttribute<int64>(CustomGuard));
	TestFalse(TEXT("Nothing is written under the default name"), Bones::GetBonesDomain(*Start)->HasAttribute(Bones::DefaultGuardAttribute));
	TestTrue(TEXT("The guard is not a user attribute"), Bones::GetUserAttributeNames(*Start).IsEmpty());

	// It survives fracture, a duplicate with attributes, and prune.
	const UPCGGeometryCollectionData* Fractured = Fracture(Start, SiteGrid(2));
	if (!TestNotNull(TEXT("Fracture ran"), Fractured)) { return false; }
	TestEqual(TEXT("Fracture keeps the name"), Fractured->GetBoneGuardAttributeName(), CustomGuard);
	TestNotNull(TEXT("The fractured guard uses the name"), Bones::GetBonesDomain(*Fractured)->GetConstTypedAttribute<int64>(CustomGuard));
	TestFalse(TEXT("The fractured collection has no default-named guard"), Bones::GetBonesDomain(*Fractured)->HasAttribute(Bones::DefaultGuardAttribute));

	const UPCGGeometryCollectionData* Annotated = WithBoneValues(Fractured, Hardness, [](int32 Bone) { return 100.0 + Bone; });
	TestEqual(TEXT("A duplicate keeps the name"), Annotated->GetBoneGuardAttributeName(), CustomGuard);
	const UPCGBasePointData* Points = BonesToPoints(Annotated);
	if (!TestNotNull(TEXT("A valid custom guard passes the check"), Points)) { return false; }
	TestFalse(TEXT("The custom guard is not copied onto points"),
		Points->ConstMetadata()->GetConstMetadataDomain(PCGMetadataDomainID::Elements)->HasAttribute(CustomGuard));

	TArray<int32> Half;
	for (int32 Index = 0; Index < Points->GetNumPoints(); Index += 2) { Half.Add(Index); }
	const UPCGGeometryCollectionData* Pruned = Prune(Annotated, SelectionFromPoints(FilterPointsByIndex(Points, Half)));
	if (TestNotNull(TEXT("Prune ran"), Pruned))
	{
		TestEqual(TEXT("Prune keeps the name"), Pruned->GetBoneGuardAttributeName(), CustomGuard);
		const FPCGMetadataAttribute<int64>* Guard = Bones::GetBonesDomain(*Pruned)->GetConstTypedAttribute<int64>(CustomGuard);
		bool bGuardMatches = Guard != nullptr;
		for (int32 Bone = 0; Guard && Bone < Pruned->NumTransforms(); ++Bone)
		{
			bGuardMatches &= Guard->GetValueFromItemKey(Bone)
				== PCGUtilsGeometryCollectionIdentity::FoldGuid(PCGUtilsGeometryCollectionIdentity::GetBoneId(Pruned->GetCollection(), Bone));
		}
		TestTrue(TEXT("The pruned guard holds each bone's id under the custom name"), bGuardMatches);
		TestTrue(TEXT("Prune carries the user attribute, not the guard, as a user attribute"),
			Bones::GetUserAttributeNames(*Pruned) == TArray<FName>({Hardness}));
	}

	// The guard still fires under the custom name.
	UPCGGeometryCollectionData* Tampered = CastChecked<UPCGGeometryCollectionData>(Annotated->DuplicateData(nullptr, true));
	FPCGMetadataAttribute<int64>* TamperedGuard = Bones::GetMutableBonesDomain(*Tampered)->GetMutableTypedAttribute<int64>(CustomGuard);
	if (TestNotNull(TEXT("The duplicate has the custom guard"), TamperedGuard))
	{
		TamperedGuard->SetValue(1, TamperedGuard->GetValueFromItemKey(2));
		AddExpectedError(TEXT("Bones entry 1 holds MyBoneGuard"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
		TestNull(TEXT("A moved guard value under the custom name is rejected"), BonesToPoints(Tampered));
	}

	// A user attribute that happens to use the default name is just an attribute here.
	UPCGGeometryCollectionData* DefaultNamed = CastChecked<UPCGGeometryCollectionData>(Annotated->DuplicateData(nullptr, true));
	Bones::GetMutableBonesDomain(*DefaultNamed)->FindOrCreateAttribute<int64>(Bones::DefaultGuardAttribute, 7, false, true);
	TestTrue(TEXT("The default name is a user attribute when the guard is named otherwise"),
		Bones::GetUserAttributeNames(*DefaultNamed).Contains(Bones::DefaultGuardAttribute));
	TestNotNull(TEXT("... and does not trip the guard"), BonesToPoints(DefaultNamed));

	// None is refused with the setting named.
	UPCGDynMeshToGeometryCollectionSettings* NoName = NewObject<UPCGDynMeshToGeometryCollectionSettings>();
	NoName->BoneGuardAttributeName = NAME_None;
	AddExpectedError(TEXT("Bone Guard Attribute Name is None"), EAutomationExpectedErrorFlags::Contains, 1, /*bIsRegex=*/false);
	TestNull(TEXT("A None guard name is an error"), FirstOutput<UPCGGeometryCollectionData>(
		Run(NoName, {{PCGDynMeshToGeometryCollectionConstants::MeshInputPin, Box()}})));

	// The default is unchanged for every existing graph.
	TestEqual(TEXT("Default nodes keep GC_BoneId"), ToCollection(Box())->GetBoneGuardAttributeName(), Bones::DefaultGuardAttribute);
	return true;
}

#endif
