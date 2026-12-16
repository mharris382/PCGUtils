// Copyright Max Harris

#include "Data/PCGUtilsGeometryCollectionBones.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionHierarchy.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGSettings.h"
#include "Utils/PCGLogErrors.h"
#include "Utils/PCGValueRange.h"

#define LOCTEXT_NAMESPACE "PCGUtilsGeometryCollectionBones"

namespace PCGUtilsGeometryCollectionBones
{
	namespace
	{
		int64 FoldedBoneId(const FGeometryCollection& Collection, int32 Bone)
		{
			return PCGUtilsGeometryCollectionIdentity::FoldGuid(PCGUtilsGeometryCollectionIdentity::GetBoneId(Collection, Bone));
		}

		/** Writes the guard for every entry, replacing any values it held. */
		void WriteGuard(FPCGMetadataDomain& Bones, FName GuardAttribute, const FGeometryCollection* Collection, int32 NumBones)
		{
			if (GuardAttribute.IsNone())
			{
				return;
			}
			if (Bones.HasAttribute(GuardAttribute))
			{
				Bones.DeleteAttribute(GuardAttribute);
			}
			FPCGMetadataAttribute<int64>* Guard = Bones.CreateAttribute<int64>(GuardAttribute, 0, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
			if (!Guard || !Collection)
			{
				return;
			}
			for (int32 Bone = 0; Bone < NumBones; ++Bone)
			{
				Guard->SetValue(Bone, FoldedBoneId(*Collection, Bone));
			}
		}

		void AddEntries(FPCGMetadataDomain& Bones, int32 Count)
		{
			if (Count <= 0)
			{
				return;
			}
			TArray<int64> Parents;
			Parents.Init(PCGInvalidEntryKey, Count);
			Bones.AddEntries(Parents);
		}
	}

	FName GetGuardAttribute(const UPCGGeometryCollectionData& InData)
	{
		return InData.GetBoneGuardAttributeName();
	}

	bool ValidateGuardAttributeName(FName InName, const FText& InNodeLabel, FText& OutError)
	{
		if (InName.IsNone())
		{
			OutError = FText::Format(LOCTEXT("GuardNameNone",
				"{0}: Bone Guard Attribute Name is None; it must name the Integer64 Bones attribute that records which bone each entry belongs to (default {1})."),
				InNodeLabel, FText::FromName(DefaultGuardAttribute));
			return false;
		}
		if (!FPCGMetadataAttributeBase::IsValidName(InName))
		{
			OutError = FText::Format(LOCTEXT("GuardNameInvalid",
				"{0}: Bone Guard Attribute Name '{1}' is not a valid attribute name; use letters, digits, spaces and the characters PCG allows in attribute names."),
				InNodeLabel, FText::FromName(InName));
			return false;
		}
		return true;
	}

	const FPCGMetadataDomain* GetBonesDomain(const UPCGGeometryCollectionData& InData)
	{
		const UPCGMetadata* Metadata = InData.ConstMetadata();
		return Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
	}

	FPCGMetadataDomain* GetMutableBonesDomain(UPCGGeometryCollectionData& InData)
	{
		UPCGMetadata* Metadata = InData.MutableMetadata();
		return Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
	}

	int32 NumEntries(const UPCGGeometryCollectionData& InData)
	{
		const FPCGMetadataDomain* Bones = GetBonesDomain(InData);
		return Bones ? static_cast<int32>(Bones->GetItemCountForChild()) : 0;
	}

	TArray<FName> GetUserAttributeNames(const UPCGGeometryCollectionData& InData)
	{
		TArray<FName> Names;
		if (const FPCGMetadataDomain* Bones = GetBonesDomain(InData))
		{
			TArray<EPCGMetadataTypes> Types;
			Bones->GetAttributes(Names, Types);
			Names.Remove(GetGuardAttribute(InData));
			Names.Sort(FNameLexicalLess());
		}
		return Names;
	}

	void InitializeEntries(UPCGGeometryCollectionData& InOutData)
	{
		FPCGMetadataDomain* Bones = GetMutableBonesDomain(InOutData);
		if (!Bones)
		{
			return;
		}
		const int32 NumBones = InOutData.NumTransforms();
		AddEntries(*Bones, NumBones - static_cast<int32>(Bones->GetItemCountForChild()));
		WriteGuard(*Bones, GetGuardAttribute(InOutData), InOutData.HasCollection() ? &InOutData.GetCollection() : nullptr, NumBones);
	}

	bool CarryAcrossRevision(const UPCGGeometryCollectionData& InSource, UPCGGeometryCollectionData& InOutTarget)
	{
		const UPCGMetadata* SourceMetadata = InSource.ConstMetadata();
		UPCGMetadata* TargetMetadata = InOutTarget.MutableMetadata();
		if (!SourceMetadata || !TargetMetadata)
		{
			InitializeEntries(InOutTarget);
			return false;
		}

		// @Data describes the collection as a whole, which a mutation does not change.
		const FPCGMetadataDomain* SourceData = SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Data);
		FPCGMetadataDomain* TargetData = TargetMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
		if (SourceData && TargetData)
		{
			TargetData->InitializeAsCopy(FPCGMetadataDomainInitializeParams(SourceData));
		}

		const FPCGMetadataDomain* SourceBones = GetBonesDomain(InSource);
		FPCGMetadataDomain* TargetBones = GetMutableBonesDomain(InOutTarget);
		if (!SourceBones || !TargetBones || !InOutTarget.HasCollection())
		{
			InitializeEntries(InOutTarget);
			return false;
		}

		const int32 NumSourceBones = InSource.NumTransforms();
		if (SourceBones->GetItemCountForChild() != NumSourceBones || !InSource.HasCollection())
		{
			InitializeEntries(InOutTarget);
			return false;
		}

		if (GetUserAttributeNames(InSource).IsEmpty())
		{
			// Nothing to carry but the entries themselves; the guard is written fresh below either way.
			InitializeEntries(InOutTarget);
			return true;
		}

		const FGeometryCollection& SourceCollection = InSource.GetCollection();
		const FGeometryCollection& TargetCollection = InOutTarget.GetCollection();

		TMap<FGuid, int32> SourceBoneById;
		SourceBoneById.Reserve(NumSourceBones);
		for (int32 Bone = 0; Bone < NumSourceBones; ++Bone)
		{
			const FGuid Id = PCGUtilsGeometryCollectionIdentity::GetBoneId(SourceCollection, Bone);
			if (Id.IsValid())
			{
				SourceBoneById.Add(Id, Bone);
			}
		}

		// Entry key in the source = source bone index. A bone with no source id inherits from its nearest ancestor
		// that has one: new fracture pieces from the piece they were cut from, new clusters from their parent.
		const int32 NumTargetBones = InOutTarget.NumTransforms();
		TArray<PCGMetadataEntryKey> SourceEntries;
		SourceEntries.SetNumUninitialized(NumTargetBones);
		for (int32 Bone = 0; Bone < NumTargetBones; ++Bone)
		{
			PCGMetadataEntryKey Found = PCGInvalidEntryKey;
			int32 Walk = Bone;
			for (int32 Guard = 0; Walk != INDEX_NONE && Guard <= NumTargetBones; ++Guard)
			{
				if (const int32* SourceBone = SourceBoneById.Find(PCGUtilsGeometryCollectionIdentity::GetBoneId(TargetCollection, Walk)))
				{
					Found = *SourceBone;
					break;
				}
				Walk = PCGUtilsGeometryCollectionHierarchy::GetParent(TargetCollection, Walk);
			}
			SourceEntries[Bone] = Found;
		}

		// A partial copy: entry i of the target takes every attribute value of source entry SourceEntries[i]. The
		// guard is excluded and rewritten for the new state.
		TSet<FName> Excluded;
		Excluded.Add(GetGuardAttribute(InSource));
		Excluded.Add(GetGuardAttribute(InOutTarget));
		FPCGMetadataDomainInitializeParams Params(SourceBones, &Excluded);
		Params.FilterMode = EPCGMetadataFilterMode::ExcludeAttributes;
		Params.OptionalEntriesToCopy = PCGValueRangeHelpers::MakeConstValueRange(SourceEntries);
		TargetBones->InitializeAsCopy(Params);

		// InitializeAsCopy sizes the entries to the request; make sure, in case the domain had no attribute to copy.
		AddEntries(*TargetBones, NumTargetBones - static_cast<int32>(TargetBones->GetItemCountForChild()));
		WriteGuard(*TargetBones, GetGuardAttribute(InOutTarget), &TargetCollection, NumTargetBones);
		return true;
	}

	bool Validate(const UPCGGeometryCollectionData& InData, const FText& InNodeLabel, int32 InDataIndex, FText& OutError)
	{
		if (!InData.HasCollection())
		{
			return true;
		}

		const int32 NumBones = InData.NumTransforms();
		const int32 Entries = NumEntries(InData);
		if (Entries != NumBones)
		{
			OutError = FText::Format(LOCTEXT("CountMismatch",
				"{0} (GC input {1}): the Bones domain has {2} entries but the collection has {3} bones; it must have exactly one entry per bone."),
				InNodeLabel, FText::AsNumber(InDataIndex), FText::AsNumber(Entries), FText::AsNumber(NumBones));
			return false;
		}

		const FName GuardAttribute = GetGuardAttribute(InData);
		const FPCGMetadataDomain* Bones = GetBonesDomain(InData);
		const FPCGMetadataAttributeBase* GuardBase = Bones && !GuardAttribute.IsNone() ? Bones->GetConstAttribute(GuardAttribute) : nullptr;
		if (!GuardBase)
		{
			// Deleted by the user: the order cannot be checked here, and the next publish writes it again.
			return true;
		}

		if (GuardBase->GetTypeId() != static_cast<int16>(EPCGMetadataTypes::Integer64))
		{
			OutError = FText::Format(LOCTEXT("GuardType",
				"{0} (GC input {1}): Bones attribute '{2}' is {3}; it must be Integer64, because it records which bone each entry belongs to."),
				InNodeLabel, FText::AsNumber(InDataIndex), FText::FromName(GuardAttribute),
				StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(GuardBase->GetTypeId()));
			return false;
		}

		const FPCGMetadataAttribute<int64>* Guard = static_cast<const FPCGMetadataAttribute<int64>*>(GuardBase);
		const FGeometryCollection& Collection = InData.GetCollection();
		for (int32 Bone = 0; Bone < NumBones; ++Bone)
		{
			const int64 Expected = FoldedBoneId(Collection, Bone);
			const int64 Found = Guard->GetValueFromItemKey(Bone);
			if (Expected == Found)
			{
				continue;
			}

			int32 OwnerBone = INDEX_NONE;
			for (int32 Other = 0; Other < NumBones; ++Other)
			{
				if (FoldedBoneId(Collection, Other) == Found)
				{
					OwnerBone = Other;
					break;
				}
			}

			OutError = OwnerBone != INDEX_NONE
				? FText::Format(LOCTEXT("GuardReordered",
					"{0} (GC input {1}): Bones entry {2} holds {3} {4}, which belongs to bone {5} (bone {2} is {6}); the Bones entries were reordered (for example by Sort Attributes), so their values no longer belong to the bones they sit on."),
					InNodeLabel, FText::AsNumber(InDataIndex), FText::AsNumber(Bone), FText::FromName(GuardAttribute),
					FText::FromString(LexToString(Found)), FText::AsNumber(OwnerBone), FText::FromString(LexToString(Expected)))
				: FText::Format(LOCTEXT("GuardOverwritten",
					"{0} (GC input {1}): Bones entry {2} holds {3} {4}, but bone {2} is {5} and no bone of this collection has {4}; the guard attribute was overwritten, so the entry order cannot be trusted."),
					InNodeLabel, FText::AsNumber(InDataIndex), FText::AsNumber(Bone), FText::FromName(GuardAttribute),
					FText::FromString(LexToString(Found)), FText::FromString(LexToString(Expected)));
			return false;
		}
		return true;
	}

	bool ValidateInput(FPCGContext* InContext, const UPCGGeometryCollectionData& InData, int32 InDataIndex)
	{
		FText Error;
		if (Validate(InData, NodeLabel(InContext), InDataIndex, Error))
		{
			return true;
		}
		PCGLog::LogErrorOnGraph(Error, InContext);
		return false;
	}

	bool CopyValue(const FPCGMetadataAttributeBase& InSource, int64 InSourceKey, FPCGMetadataAttributeBase& InOutTarget, int64 InTargetKey)
	{
		if (InSource.GetTypeId() != InOutTarget.GetTypeId())
		{
			return false;
		}
		PCGMetadataAttribute::CallbackWithRightType(InSource.GetTypeId(), [&]<typename T>(T)
		{
			static_cast<FPCGMetadataAttribute<T>&>(InOutTarget).SetValue(
				InTargetKey, static_cast<const FPCGMetadataAttribute<T>&>(InSource).GetValueFromItemKey(InSourceKey));
		});
		return true;
	}

	void CopyToPoints(const UPCGGeometryCollectionData& InData, TConstArrayView<int32> InBonePerPoint,
		UPCGBasePointData& InOutPoints, TArray<FName>& OutSkipped)
	{
		const FPCGMetadataDomain* Bones = GetBonesDomain(InData);
		UPCGMetadata* PointMetadata = InOutPoints.MutableMetadata();
		FPCGMetadataDomain* PointDomain = PointMetadata ? PointMetadata->GetMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
		const TArray<FName> Names = GetUserAttributeNames(InData);
		if (!Bones || !PointDomain || Names.IsEmpty())
		{
			return;
		}

		const int32 NumPoints = FMath::Min(InOutPoints.GetNumPoints(), InBonePerPoint.Num());
		TPCGValueRange<int64> Entries = InOutPoints.GetMetadataEntryValueRange();
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			if (Entries[Index] == PCGInvalidEntryKey)
			{
				PointDomain->InitializeOnSet(Entries[Index]);
			}
		}

		for (const FName Name : Names)
		{
			if (PointDomain->HasAttribute(Name))
			{
				OutSkipped.Add(Name);
				continue;
			}
			const FPCGMetadataAttributeBase* Source = Bones->GetConstAttribute(Name);
			FPCGMetadataAttributeBase* Target = Source
				? PointDomain->CopyAttribute(Source, Name, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false)
				: nullptr;
			if (!Target)
			{
				continue;
			}
			for (int32 Index = 0; Index < NumPoints; ++Index)
			{
				CopyValue(*Source, InBonePerPoint[Index], *Target, Entries[Index]);
			}
		}
	}

	void CopyToDataDomain(const UPCGGeometryCollectionData& InData, int32 InBone, UPCGMetadata* InOutTarget, TArray<FName>& OutSkipped)
	{
		FPCGMetadataDomain* Target = InOutTarget ? InOutTarget->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (!Target)
		{
			return;
		}

		TSet<FName> WrittenByNode;
		{
			TArray<FName> Names;
			TArray<EPCGMetadataTypes> Types;
			Target->GetAttributes(Names, Types);
			WrittenByNode.Append(Names);
		}

		auto CopyOne = [&](const FPCGMetadataDomain& Source, FName Name, int64 SourceKey)
		{
			const FPCGMetadataAttributeBase* SourceAttribute = Source.GetConstAttribute(Name);
			if (!SourceAttribute)
			{
				return;
			}
			if (WrittenByNode.Contains(Name))
			{
				OutSkipped.AddUnique(Name);
				return;
			}
			// The data domain holds one entry, standing for the data itself.
			if (Target->GetItemCountForChild() == 0)
			{
				Target->AddEntry();
			}
			if (Target->HasAttribute(Name))
			{
				Target->DeleteAttribute(Name);
			}
			if (FPCGMetadataAttributeBase* TargetAttribute =
				Target->CopyAttribute(SourceAttribute, Name, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false))
			{
				// As the default too: some readers take an @Data value from there, and it is what copies between nodes keep.
				PCGMetadataAttribute::CallbackWithRightType(SourceAttribute->GetTypeId(), [&]<typename T>(T)
				{
					static_cast<FPCGMetadataAttribute<T>*>(TargetAttribute)->SetDefaultValue(
						static_cast<const FPCGMetadataAttribute<T>*>(SourceAttribute)->GetValueFromItemKey(SourceKey));
				});
				CopyValue(*SourceAttribute, SourceKey, *TargetAttribute, PCGFirstEntryKey);
			}
		};

		const UPCGMetadata* SourceMetadata = InData.ConstMetadata();
		if (const FPCGMetadataDomain* SourceData = SourceMetadata ? SourceMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr)
		{
			TArray<FName> Names;
			TArray<EPCGMetadataTypes> Types;
			SourceData->GetAttributes(Names, Types);
			for (const FName Name : Names)
			{
				CopyOne(*SourceData, Name, PCGFirstEntryKey);
			}
		}

		const FPCGMetadataDomain* Bones = GetBonesDomain(InData);
		if (Bones && InBone >= 0 && InBone < InData.NumTransforms())
		{
			for (const FName Name : GetUserAttributeNames(InData))
			{
				CopyOne(*Bones, Name, InBone);
			}
		}
	}

	void WarnSkippedAttributes(FPCGContext* InContext, int32 InDataIndex, TConstArrayView<FName> InSkipped)
	{
		TSet<FName> Warned;
		for (const FName Name : InSkipped)
		{
			bool bAlready = false;
			Warned.Add(Name, &bAlready);
			if (!bAlready)
			{
				PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("AttributeCollision",
					"{0} (GC input {1}): GC attribute '{2}' was not copied because this node writes its own attribute with that name. Rename one of them."),
					NodeLabel(InContext), FText::AsNumber(InDataIndex), FText::FromName(Name)), InContext);
			}
		}
	}

	FText NodeLabel(const FPCGContext* InContext)
	{
		const UPCGSettings* Settings = InContext ? InContext->GetInputSettings<UPCGSettings>() : nullptr;
		if (!Settings)
		{
			return LOCTEXT("UnknownNode", "GC node");
		}
#if WITH_EDITOR
		return Settings->GetDefaultNodeTitle();
#else
		return FText::FromString(Settings->GetClass()->GetName());
#endif
	}
}

#undef LOCTEXT_NAMESPACE
