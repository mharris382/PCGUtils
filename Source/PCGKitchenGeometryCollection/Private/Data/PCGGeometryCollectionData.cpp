// Copyright Max Harris

#include "Data/PCGGeometryCollectionData.h"
#include "Elements/Conversion/PCGGeometryCollectionToDynMesh.h"
#include "Materials/MaterialInterface.h"

#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "Hash/xxhash.h"
#include "Serialization/ArchiveCrc32.h"
#include <type_traits>

PCG_DEFINE_TYPE_INFO(FPCGGeometryCollectionDataTypeInfo, UPCGGeometryCollectionData)
PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(FPCGGeometryCollectionDataTypeInfo)

bool FPCGGeometryCollectionDataTypeInfo::SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType,
	TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const
{
	const FPCGDataTypeIdentifier DynMeshType(EPCGDataType::DynamicMesh);
	if (!OutputType.IsComposition() && OutputType.IsSameType(DynMeshType))
	{
		if (OptionalOutConversionSettings) { *OptionalOutConversionSettings = UPCGGeometryCollectionToDynMeshSettings::StaticClass(); }
		if (OptionalOutCompatibilityMessage)
		{
			*OptionalOutCompatibilityMessage = NSLOCTEXT("PCGGeometryCollectionData", "ConvertToDynMesh", "Convert with GC | To DynMesh");
		}
		return true;
	}
	return Super::SupportsConversionTo(ThisType, OutputType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage);
}

namespace PCGGeometryCollectionDataIdentityHash
{
	// Hashes are over values, never over struct memory: FTransform3f may carry padding, and uninitialised padding
	// would make the "deterministic" id differ between two identical runs.

	void HashCount(FXxHash64Builder& Builder, int32 Count)
	{
		Builder.Update(&Count, sizeof(Count));
	}

	template<typename ElementType>
	void HashPlainArray(FXxHash64Builder& Builder, const TManagedArray<ElementType>& Array)
	{
		static_assert(std::is_same_v<ElementType, int32> || std::is_same_v<ElementType, FVector3f>
			|| std::is_same_v<ElementType, FIntVector>, "Only padding-free element types may be hashed as bytes.");
		const int32 Num = Array.Num();
		HashCount(Builder, Num);
		if (Num > 0)
		{
			Builder.Update(Array.GetConstArray().GetData(), sizeof(ElementType) * static_cast<uint64>(Num));
		}
	}

	void HashTransforms(FXxHash64Builder& Builder, const TManagedArray<FTransform3f>& Transforms)
	{
		HashCount(Builder, Transforms.Num());
		for (int32 Index = 0; Index < Transforms.Num(); ++Index)
		{
			const FTransform3f& Transform = Transforms[Index];
			const FQuat4f Rotation = Transform.GetRotation();
			const FVector3f Translation = Transform.GetTranslation();
			const FVector3f Scale = Transform.GetScale3D();
			const float Values[10] = {Rotation.X, Rotation.Y, Rotation.Z, Rotation.W,
				Translation.X, Translation.Y, Translation.Z, Scale.X, Scale.Y, Scale.Z};
			Builder.Update(Values, sizeof(Values));
		}
	}

	/** Everything that decides what a bone index means. Bone transforms are deliberately left out. */
	void HashIndexSpace(FXxHash64Builder& Builder, const FGeometryCollection& Collection)
	{
		HashCount(Builder, Collection.NumElements(FGeometryCollection::TransformGroup));
		HashCount(Builder, Collection.NumElements(FGeometryCollection::GeometryGroup));
		HashPlainArray(Builder, Collection.Parent);
		HashPlainArray(Builder, Collection.SimulationType);
		HashPlainArray(Builder, Collection.TransformToGeometryIndex);
		HashPlainArray(Builder, Collection.VertexStart);
		HashPlainArray(Builder, Collection.VertexCount);
		HashPlainArray(Builder, Collection.FaceStart);
		HashPlainArray(Builder, Collection.FaceCount);
		HashPlainArray(Builder, Collection.Vertex);
		HashPlainArray(Builder, Collection.Indices);
	}

	uint64 ComputeLineageKey(const FGeometryCollection& Collection, uint64 Seed)
	{
		FXxHash64Builder Builder;
		static constexpr uint64 Domain = 0x4743'4C696E656167ull; // "GCLineag"
		Builder.Update(&Domain, sizeof(Domain));
		Builder.Update(&Seed, sizeof(Seed));
		HashIndexSpace(Builder, Collection);
		// Where the lineage starts is part of which lineage it is: two placed copies of one asset differ only here.
		HashTransforms(Builder, Collection.Transform);
		return Builder.Finalize().Hash;
	}

	int64 ComputeDataId(const FGeometryCollection& Collection, uint64 LineageKey)
	{
		FXxHash64Builder Builder;
		static constexpr uint64 Domain = 0x4743'44617461ull; // "GCData"
		Builder.Update(&Domain, sizeof(Domain));
		Builder.Update(&LineageKey, sizeof(LineageKey));
		HashIndexSpace(Builder, Collection);
		const int64 Id = static_cast<int64>(Builder.Finalize().Hash);
		// 0 is the attribute default and means "no identity".
		return Id == 0 ? 1 : Id;
	}
}

UPCGGeometryCollectionData::UPCGGeometryCollectionData(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// UPCGData leaves Metadata null; attribute sets create theirs the same way. Without it every stock attribute
	// node fails on a GC wire with "invalid metadata".
	Metadata = ObjectInitializer.CreateDefaultSubobject<UPCGMetadata>(this, TEXT("Metadata"));
	for (const FPCGMetadataDomainID& DomainID : UPCGGeometryCollectionData::GetAllSupportedMetadataDomainIDs())
	{
		Metadata->SetupDomain(DomainID, DomainID == UPCGGeometryCollectionData::GetDefaultMetadataDomainID());
	}
}

void UPCGGeometryCollectionData::Initialize(
	const TSharedRef<const FGeometryCollection>& InCollection,
	TArray<TObjectPtr<UMaterialInterface>> InMaterials,
	FName InBoneGuardAttributeName,
	uint64 InLineageSeed)
{
	BoneGuardAttributeName = InBoneGuardAttributeName.IsNone()
		? PCGUtilsGeometryCollectionBones::DefaultGuardAttribute : InBoneGuardAttributeName;
	Collection = InCollection;
	Materials = MoveTemp(InMaterials);
	CollectionId = FGuid::NewGuid();
	Revision = 0;
	StateId = FGuid::NewGuid();
	LineageKey = PCGGeometryCollectionDataIdentityHash::ComputeLineageKey(*InCollection, InLineageSeed);
	DataId = PCGGeometryCollectionDataIdentityHash::ComputeDataId(*InCollection, LineageKey);
	PieceMeshCache = MakeShared<FPCGUtilsGeometryCollectionPieceMeshCache>();
	PCGUtilsGeometryCollectionBones::InitializeEntries(*this);
}

void UPCGGeometryCollectionData::InitializeAsRevisionOf(
	const UPCGGeometryCollectionData* InSource,
	const TSharedRef<const FGeometryCollection>& InCollection)
{
	Collection = InCollection;
	StateId = FGuid::NewGuid();
	PieceMeshCache = MakeShared<FPCGUtilsGeometryCollectionPieceMeshCache>();

	if (InSource)
	{
		Materials = InSource->Materials;
		CollectionId = InSource->CollectionId;
		Revision = InSource->Revision + 1;
		BoneGuardAttributeName = InSource->BoneGuardAttributeName;
		LineageKey = InSource->LineageKey;
		PCGUtilsGeometryCollectionBones::CarryAcrossRevision(*InSource, *this);
	}
	else
	{
		CollectionId = FGuid::NewGuid();
		Revision = 0;
		LineageKey = PCGGeometryCollectionDataIdentityHash::ComputeLineageKey(*InCollection, 0);
		PCGUtilsGeometryCollectionBones::InitializeEntries(*this);
	}
	DataId = PCGGeometryCollectionDataIdentityHash::ComputeDataId(*InCollection, LineageKey);
}

FPCGMetadataDomainID UPCGGeometryCollectionData::GetMetadataDomainIDFromSelector(
	const FPCGAttributePropertySelector& InSelector) const
{
	if (InSelector.GetDomainName() == PCGUtilsGeometryCollectionBones::DomainName)
	{
		return PCGMetadataDomainID::Elements;
	}
	return Super::GetMetadataDomainIDFromSelector(InSelector);
}

bool UPCGGeometryCollectionData::SetDomainFromDomainID(
	const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const
{
	if (InDomainID == PCGMetadataDomainID::Elements)
	{
		InOutSelector.SetDomainName(PCGUtilsGeometryCollectionBones::DomainName, /*bResetExtraNames=*/false);
		return true;
	}
	return Super::SetDomainFromDomainID(InDomainID, InOutSelector);
}

TSharedRef<FGeometryCollection> UPCGGeometryCollectionData::CreateMutableCopy() const
{
	TSharedRef<FGeometryCollection> Copy = MakeShared<FGeometryCollection>();
	if (Collection.IsValid())
	{
		// CopyTo adds any groups/attributes the destination lacks and copies into the ones it already has, so
		// the freshly-constructed FGeometryCollection's external TManagedArray members are filled in place
		// rather than orphaned. Same call NewCopy<FGeometryCollection>() makes internally.
		Collection->CopyTo(&Copy.Get());
	}
	return Copy;
}

int32 UPCGGeometryCollectionData::NumTransforms() const
{
	return Collection.IsValid() ? Collection->NumElements(FGeometryCollection::TransformGroup) : 0;
}

int32 UPCGGeometryCollectionData::NumGeometry() const
{
	return Collection.IsValid() ? Collection->NumElements(FGeometryCollection::GeometryGroup) : 0;
}

UPCGData* UPCGGeometryCollectionData::DuplicateData(FPCGContext* Context, bool bInitializeMetadata) const
{
	UPCGGeometryCollectionData* NewData = FPCGContext::NewObject_AnyThread<UPCGGeometryCollectionData>(Context);

	// The collection is immutable, so a duplicate is the *same state* and shares the pointer rather than
	// deep-copying. All three identity fields carry over unchanged for exactly that reason.
	NewData->Collection = Collection;
	// Same collection state, so the same derived meshes are valid; sharing means a duplicate never reconverts.
	NewData->PieceMeshCache = PieceMeshCache;
	NewData->Materials = Materials;
	NewData->CollectionId = CollectionId;
	NewData->Revision = Revision;
	NewData->StateId = StateId;
	NewData->LineageKey = LineageKey;
	NewData->DataId = DataId;
	NewData->BoneGuardAttributeName = BoneGuardAttributeName;

	// The metadata is the one part a duplicate may change (that is what attribute nodes duplicate for). Stock nodes
	// that rebuild entries themselves (Sort, Delete) pass false and initialize it from ours.
	if (bInitializeMetadata && Metadata && NewData->Metadata)
	{
		NewData->Metadata->InitializeAsCopy(FPCGMetadataInitializeParams(Metadata));
	}
	return NewData;
}

void UPCGGeometryCollectionData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	// StateId alone identifies the collection contents: a new state always gets a new guid, and an unchanged
	// state always keeps its own. Hashing the managed arrays would be far more expensive and no more precise.
	FGuid LocalStateId = StateId;
	FGuid LocalCollectionId = CollectionId;
	int32 LocalRevision = Revision;
	Ar << LocalStateId;
	Ar << LocalCollectionId;
	Ar << LocalRevision;
	FString GuardName = BoneGuardAttributeName.ToString();
	Ar << GuardName;

	for (const TObjectPtr<UMaterialInterface>& Material : Materials)
	{
		uint32 MaterialHash = Material ? GetTypeHash(Material->GetPathName()) : 0u;
		Ar << MaterialHash;
	}

	// An attribute node's output keeps StateId (same collection) but not the same values, so without this an edited
	// duplicate would share its input's cache key and downstream nodes would return stale results. Same call
	// attribute sets and splines make; it hashes every attribute's values over every entry, which for bones (one
	// entry each, plus the guard) is small next to anything a GC node then does.
	if (Metadata)
	{
		Metadata->AddToCrc(Ar, bFullDataCrc);
	}
}

int64 PCGUtilsGeometryCollectionIdentity::FoldGuid(const FGuid& InGuid)
{
	const uint64 High = (static_cast<uint64>(InGuid.A) << 32) | static_cast<uint64>(InGuid.B);
	const uint64 Low = (static_cast<uint64>(InGuid.C) << 32) | static_cast<uint64>(InGuid.D);
	return static_cast<int64>(High ^ (Low * 0x9E3779B97F4A7C15ull));
}

const FName PCGUtilsGeometryCollectionIdentity::BoneIdAttribute = TEXT("PCGUtils_BoneId");

int32 PCGUtilsGeometryCollectionIdentity::EnsureBoneIds(FGeometryCollection& InOutCollection, int32 InFirstBone)
{
	const int32 NumTransforms = InOutCollection.NumElements(FGeometryCollection::TransformGroup);
	if (NumTransforms == 0)
	{
		return 0;
	}

	if (!InOutCollection.HasAttribute(BoneIdAttribute, FGeometryCollection::TransformGroup))
	{
		// Saved = false: nothing in this module serializes a collection, and an unsaved attribute cannot
		// leak into an asset if one ever is. Matches how FractureEngine adds its own temporary GUID.
		const FManagedArrayCollection::FConstructionParameters Parameters(NAME_None, /*Saved=*/false);
		InOutCollection.AddAttribute<FGuid>(BoneIdAttribute, FGeometryCollection::TransformGroup, Parameters);
		// A freshly added attribute is default-constructed, so every entry is already invalid.
		InFirstBone = 0;
	}

	TManagedArray<FGuid>& BoneIds =
		InOutCollection.ModifyAttribute<FGuid>(BoneIdAttribute, FGeometryCollection::TransformGroup);

	int32 NumMinted = 0;
	for (int32 Bone = FMath::Max(0, InFirstBone); Bone < NumTransforms; ++Bone)
	{
		if (!BoneIds[Bone].IsValid())
		{
			BoneIds[Bone] = FGuid::NewGuid();
			++NumMinted;
		}
	}
	return NumMinted;
}

const FName PCGUtilsGeometryCollectionIdentity::GroutAttribute = TEXT("PCGUtils_IsGrout");

bool PCGUtilsGeometryCollectionIdentity::IsGrout(const FGeometryCollection& InCollection, int32 InBone)
{
	const TManagedArray<bool>* Grout =
		InCollection.FindAttributeTyped<bool>(GroutAttribute, FGeometryCollection::TransformGroup);
	return Grout && Grout->IsValidIndex(InBone) && (*Grout)[InBone];
}

void PCGUtilsGeometryCollectionIdentity::SetGrout(FGeometryCollection& InOutCollection, int32 InBone, bool bInGrout)
{
	if (IsGrout(InOutCollection, InBone) == bInGrout
		|| InBone < 0 || InBone >= InOutCollection.NumElements(FGeometryCollection::TransformGroup))
	{
		return;
	}
	if (!InOutCollection.HasAttribute(GroutAttribute, FGeometryCollection::TransformGroup))
	{
		const FManagedArrayCollection::FConstructionParameters Parameters(NAME_None, /*Saved=*/false);
		InOutCollection.AddAttribute<bool>(GroutAttribute, FGeometryCollection::TransformGroup, Parameters).Fill(false);
	}
	InOutCollection.ModifyAttribute<bool>(GroutAttribute, FGeometryCollection::TransformGroup)[InBone] = bInGrout;
}

FGuid PCGUtilsGeometryCollectionIdentity::GetBoneId(const FGeometryCollection& InCollection, int32 InBone)
{
	const TManagedArray<FGuid>* BoneIds =
		InCollection.FindAttributeTyped<FGuid>(BoneIdAttribute, FGeometryCollection::TransformGroup);
	return (BoneIds && BoneIds->IsValidIndex(InBone)) ? (*BoneIds)[InBone] : FGuid();
}

int32 PCGUtilsGeometryCollectionIdentity::FindBoneById(
	const FGeometryCollection& InCollection, const FGuid& InBoneId)
{
	if (!InBoneId.IsValid())
	{
		return INDEX_NONE;
	}

	const TManagedArray<FGuid>* BoneIds =
		InCollection.FindAttributeTyped<FGuid>(BoneIdAttribute, FGeometryCollection::TransformGroup);
	if (!BoneIds)
	{
		return INDEX_NONE;
	}

	for (int32 Bone = 0; Bone < BoneIds->Num(); ++Bone)
	{
		if ((*BoneIds)[Bone] == InBoneId)
		{
			return Bone;
		}
	}
	return INDEX_NONE;
}
