// Copyright Max Harris

#include "Elements/Edit/PCGGeometryCollectionApplyPointsByBone.h"

#include "Elements/Edit/PCGGeometryCollectionTransformBones.h"
#include "Elements/PCGUtilsDynMeshSpaceHelpers.h"
#include "Helpers/PCGUtilsParallelInputs.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsGeometryCollectionBones.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePoints.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCApplyPointsByBone"

namespace PCGGeometryCollectionApplyPointsByBoneLocal
{
	FText TypeName(int16 TypeId)
	{
		return StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(TypeId);
	}

	/** One point that writes to a bone. */
	struct FBoneWrite
	{
		const UPCGBasePointData* Points = nullptr;
		int32 PointsIndex = INDEX_NONE;
		int32 PointIndex = INDEX_NONE;
		PCGMetadataEntryKey Entry = PCGInvalidEntryKey;
	};
}

#if WITH_EDITOR
FText UPCGGeometryCollectionApplyPointsByBoneSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("Title", "GC | Apply Points By Bone");
}

FText UPCGGeometryCollectionApplyPointsByBoneSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Writes point attributes onto the GC's Bones attributes, one point per bone, matched by GC_BoneIndex: the "
		"way back from GC | Bones To Points. With Apply Transforms (on by default) each bone also moves to where "
		"its point was moved; GC | Transform Bones has the other transform options. When no point moved the "
		"collection itself is unchanged, so selections authored against it still resolve.");
}
#endif

TArray<FPCGPinProperties> UPCGGeometryCollectionApplyPointsByBoneSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	Pins.Emplace_GetRef(PCGGeometryCollectionApplyPointsByBoneConstants::PointsInputPin,
		EPCGDataType::Point, /*bAllowMultipleConnections=*/true, /*bAllowMultipleData=*/true)
		.SetRequiredPin();
	Pins.Emplace(PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(),
		/*bAllowMultipleConnections=*/false, /*bAllowMultipleData=*/false);
	return Pins;
}

TArray<FPCGPinProperties> UPCGGeometryCollectionApplyPointsByBoneSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Add(FPCGPinProperties(PCGGeometryCollectionApplyPointsByBoneConstants::CollectionOutputPin,
		FPCGGeometryCollectionDataTypeInfo::AsId(), true, true));
	return Pins;
}

FPCGElementPtr UPCGGeometryCollectionApplyPointsByBoneSettings::CreateElement() const
{
	return MakeShared<FPCGGeometryCollectionApplyPointsByBoneElement>();
}

bool FPCGGeometryCollectionApplyPointsByBoneElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace PCGGeometryCollectionApplyPointsByBoneLocal;
	check(Context);
	const UPCGGeometryCollectionApplyPointsByBoneSettings* Settings =
		Context->GetInputSettings<UPCGGeometryCollectionApplyPointsByBoneSettings>();
	check(Settings);

	const TArray<FPCGTaggedData> PointInputs =
		Context->InputData.GetInputsByPin(PCGGeometryCollectionApplyPointsByBoneConstants::PointsInputPin);

	// Never written to bones: the identity a point carries describes where it came from, not the bone.
	// The input GC's own bone guard name is added per input below; it is the data's, not a fixed name.
	const TSet<FName> NodeIdentity = {Settings->BoneIndexAttributeName, Settings->SourceIdAttributeName,
		Settings->SourceStateIdAttributeName, Settings->SourceRevisionAttributeName, Settings->DataIdAttributeName};

	// Which GC each point was made from, when the points carry a Data Id: each GC input then takes only its own
	// points, whatever the input order and however the point data was merged.
	static const FText NodeName = LOCTEXT("NodeName", "GC | Apply Points By Bone");
	TArray<const UPCGGeometryCollectionData*> NodeCollections;
	for (const FPCGTaggedData& CollectionInput :
		Context->InputData.GetInputsByPin(PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin))
	{
		NodeCollections.Add(Cast<const UPCGGeometryCollectionData>(CollectionInput.Data));
	}
	FPCGUtilsGeometryCollectionPointRouter Router;
	Router.Initialize(NodeCollections, Settings->DataIdAttributeName);
	bool bNodeWarningsLogged = false;

	// Apply Transforms: GC | Transform Bones' From Points step with its default options and this node's attribute names.
	UPCGGeometryCollectionTransformBonesSettings* TransformSettings = nullptr;
	FTransform PointsLocalToWorld = FTransform::Identity;
	if (Settings->bApplyTransforms)
	{
		TransformSettings = PCGUtilsAsyncObjects::NewObject<UPCGGeometryCollectionTransformBonesSettings>(Context);
		TransformSettings->Mode = EPCGGeometryCollectionTransformBonesMode::FromPoints;
		TransformSettings->bPointsAreWorldSpace = Settings->bPointsAreWorldSpace;
		TransformSettings->BoneIndexAttributeName = Settings->BoneIndexAttributeName;
		TransformSettings->bValidateSourceIdentity = Settings->bValidateSourceIdentity;
		TransformSettings->SourceIdAttributeName = Settings->SourceIdAttributeName;
		TransformSettings->SourceStateIdAttributeName = Settings->SourceStateIdAttributeName;
		TransformSettings->SourceRevisionAttributeName = Settings->SourceRevisionAttributeName;
		TransformSettings->DataIdAttributeName = Settings->DataIdAttributeName;
		PointsLocalToWorld = PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform(Context, /*MeshData=*/nullptr, Settings->bPointsAreWorldSpace);
	}

	int32 DataIndex = INDEX_NONE;
	for (const FPCGTaggedData& Input :
		Context->InputData.GetInputsByPin(PCGGeometryCollectionApplyPointsByBoneConstants::CollectionInputPin))
	{
		++DataIndex;
		const UPCGGeometryCollectionData* InputData = Cast<const UPCGGeometryCollectionData>(Input.Data);
		if (!InputData || !InputData->HasCollection())
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("InvalidInput",
				"GC | Apply Points By Bone skipped GC input {0}: it holds no Geometry Collection."), FText::AsNumber(DataIndex)), Context);
			continue;
		}
		if (!PCGUtilsGeometryCollectionBones::ValidateInput(Context, *InputData, DataIndex))
		{
			continue;
		}

		const int32 NumBones = InputData->NumTransforms();
		TSet<FName> Identity = NodeIdentity;
		Identity.Add(PCGUtilsGeometryCollectionBones::GetGuardAttribute(*InputData));
		const int64 TargetSourceId = PCGUtilsGeometryCollectionIdentity::FoldGuid(InputData->GetCollectionId());
		const int64 TargetStateId = PCGUtilsGeometryCollectionIdentity::FoldGuid(InputData->GetStateId());
		const int64 TargetDataId = InputData->GetDataId();
		int32 NumUnmatched = 0;
		bool bAnyDataWithoutIdentity = false;

		FDataflowTransformSelection Selection;
		bool bHasSelection = false;
		{
			const FPCGUtilsGeometryCollectionSelectionEvaluationContext EvaluationContext(*InputData, InputData->GetCollection());
			if (!PCGUtilsGeometryCollectionSelectionFactories::ResolveSelectionFromPin(
				Context, PCGUtilsGeometryCollectionSelectionFactoryConstants::SelectionInputPin,
				EvaluationContext, /*bRequired=*/false, Selection, bHasSelection))
			{
				continue;
			}
		}

		// --- Which point writes to which bone ---------------------------------------------------------------
		TArray<FBoneWrite> Writes;
		Writes.SetNum(NumBones);
		bool bFailed = false;
		for (int32 PointsIndex = 0; PointsIndex < PointInputs.Num() && !bFailed; ++PointsIndex)
		{
			const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(PointInputs[PointsIndex].Data);
			if (!Points)
			{
				continue;
			}
			const UPCGMetadata* Metadata = Points->ConstMetadata();
			const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
			const FPCGMetadataAttributeBase* BoneBase = Domain ? Domain->GetConstAttribute(Settings->BoneIndexAttributeName) : nullptr;
			if (!BoneBase)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingBoneIndex",
					"GC | Apply Points By Bone: Points input {0} has no attribute '{1}' (Bone Index Attribute Name); it must be an Integer32 bone index, as GC | Bones To Points writes."),
					FText::AsNumber(PointsIndex), FText::FromName(Settings->BoneIndexAttributeName)), Context);
				bFailed = true;
				break;
			}
			if (BoneBase->GetTypeId() != static_cast<int16>(EPCGMetadataTypes::Integer32))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("BoneIndexType",
					"GC | Apply Points By Bone: '{0}' on Points input {1} is {2}; Bone Index Attribute Name must name an Integer32 attribute."),
					FText::FromName(Settings->BoneIndexAttributeName), FText::AsNumber(PointsIndex), TypeName(BoneBase->GetTypeId())), Context);
				bFailed = true;
				break;
			}
			const FPCGMetadataAttribute<int32>* BoneAttribute = static_cast<const FPCGMetadataAttribute<int32>*>(BoneBase);

			FPCGUtilsGeometryCollectionPointRouter::FPointDataIdentity PointIdentity;
			FText IdentityError;
			if (!Router.ResolveIdentity(*Points, PointsIndex, NodeName, PointIdentity, IdentityError))
			{
				PCGLog::LogErrorOnGraph(IdentityError, Context);
				bFailed = true;
				break;
			}
			const bool bRouteByIdentity = PointIdentity.HasIdentity();
			bAnyDataWithoutIdentity |= !bRouteByIdentity;
			// With a Data Id the state check is replaced by routing: a matching Data Id proves the bone indices
			// belong to this index space.
			const bool bValidateState = Settings->bValidateSourceIdentity && !bRouteByIdentity;

			const FPCGMetadataAttribute<int64>* SourceIdAttribute = nullptr;
			const FPCGMetadataAttribute<int64>* StateIdAttribute = nullptr;
			if (bValidateState)
			{
				for (const TPair<FName, const FPCGMetadataAttribute<int64>**>& Required : {
					TPair<FName, const FPCGMetadataAttribute<int64>**>(Settings->SourceIdAttributeName, &SourceIdAttribute),
					TPair<FName, const FPCGMetadataAttribute<int64>**>(Settings->SourceStateIdAttributeName, &StateIdAttribute)})
				{
					const FPCGMetadataAttributeBase* Base = Domain->GetConstAttribute(Required.Key);
					if (!Base)
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingIdentity",
							"GC | Apply Points By Bone: Points input {0} has no attribute '{1}', which Validate Source Identity needs (Integer64, written by GC | Bones To Points). Author the points with GC | Bones To Points or turn the validation off."),
							FText::AsNumber(PointsIndex), FText::FromName(Required.Key)), Context);
						bFailed = true;
						break;
					}
					if (Base->GetTypeId() != static_cast<int16>(EPCGMetadataTypes::Integer64))
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("IdentityType",
							"GC | Apply Points By Bone: '{0}' on Points input {1} is {2}; it must be Integer64."),
							FText::FromName(Required.Key), FText::AsNumber(PointsIndex), TypeName(Base->GetTypeId())), Context);
						bFailed = true;
						break;
					}
					*Required.Value = static_cast<const FPCGMetadataAttribute<int64>*>(Base);
				}
				if (bFailed)
				{
					break;
				}
			}

			const TConstPCGValueRange<int64> Entries = Points->GetConstMetadataEntryValueRange();
			for (int32 PointIndex = 0; PointIndex < Entries.Num(); ++PointIndex)
			{
				const PCGMetadataEntryKey Entry = Entries[PointIndex];
				if (bRouteByIdentity)
				{
					const FPCGUtilsGeometryCollectionPointRouter::ERoute Route = Router.Classify(PointIdentity.GetId(Entry), TargetDataId);
					if (Route == FPCGUtilsGeometryCollectionPointRouter::ERoute::OtherInput)
					{
						continue;
					}
					if (Route == FPCGUtilsGeometryCollectionPointRouter::ERoute::Unmatched)
					{
						++NumUnmatched;
						continue;
					}
				}
				if (bValidateState)
				{
					const int64 FoundState = StateIdAttribute->GetValueFromItemKey(Entry);
					if (FoundState != TargetStateId || SourceIdAttribute->GetValueFromItemKey(Entry) != TargetSourceId)
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("Stale",
							"GC | Apply Points By Bone: point {0} of Points input {1} records state {2} in '{3}', but GC input {4} is state {5}; the points were taken from a different collection or an earlier state, so their bone indices would address the wrong bones."),
							FText::AsNumber(PointIndex), FText::AsNumber(PointsIndex), FText::FromString(LexToString(FoundState)),
							FText::FromName(Settings->SourceStateIdAttributeName), FText::AsNumber(DataIndex),
							FText::FromString(LexToString(TargetStateId))), Context);
						bFailed = true;
						break;
					}
				}

				const int32 Bone = BoneAttribute->GetValueFromItemKey(Entry);
				if (Bone < 0 || Bone >= NumBones)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OutOfRange",
						"GC | Apply Points By Bone: point {0} of Points input {1} has '{2}' = {3}; it must be from 0 to {4} (GC input {5} has {6} bones)."),
						FText::AsNumber(PointIndex), FText::AsNumber(PointsIndex), FText::FromName(Settings->BoneIndexAttributeName),
						FText::AsNumber(Bone), FText::AsNumber(NumBones - 1), FText::AsNumber(DataIndex), FText::AsNumber(NumBones)), Context);
					bFailed = true;
					break;
				}
				if (bHasSelection && (!Selection.IsValidIndex(Bone) || !Selection.IsSelected(Bone)))
				{
					continue;
				}
				if (Writes[Bone].Points)
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("Duplicate",
						"GC | Apply Points By Bone: bone {0} is named by point {1} of Points input {2} and again by point {3} of Points input {4}; each bone takes its values from exactly one point. Filter the duplicates out first."),
						FText::AsNumber(Bone), FText::AsNumber(Writes[Bone].PointIndex), FText::AsNumber(Writes[Bone].PointsIndex),
						FText::AsNumber(PointIndex), FText::AsNumber(PointsIndex)), Context);
					bFailed = true;
					break;
				}
				Writes[Bone] = FBoneWrite{Points, PointsIndex, PointIndex, Entry};
			}
		}
		if (bFailed)
		{
			continue;
		}

		// Node-level warnings once, on the first GC input that got this far.
		if (!bNodeWarningsLogged)
		{
			bNodeWarningsLogged = true;
			if (bAnyDataWithoutIdentity && Router.NumDistinctInputs() > 1)
			{
				Router.WarnAmbiguousWithoutIdentity(Context, NodeName);
			}
			if (NumUnmatched > 0)
			{
				Router.WarnUnmatched(Context, NodeName, NumUnmatched);
			}
		}

		// --- Which attributes ---------------------------------------------------------------------------------
		UPCGGeometryCollectionData* OutputData = CastChecked<UPCGGeometryCollectionData>(InputData->DuplicateData(Context, /*bInitializeMetadata=*/true));
		FPCGMetadataDomain* Bones = PCGUtilsGeometryCollectionBones::GetMutableBonesDomain(*OutputData);
		check(Bones);

		TSet<FName> Considered;
		int32 NumWrittenAttributes = 0;
		for (int32 PointsIndex = 0; PointsIndex < PointInputs.Num() && !bFailed; ++PointsIndex)
		{
			const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(PointInputs[PointsIndex].Data);
			const UPCGMetadata* Metadata = Points ? Points->ConstMetadata() : nullptr;
			const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
			if (!Domain)
			{
				continue;
			}

			if (Settings->AttributeFilter == EPCGGeometryCollectionApplyAttributeFilter::Include)
			{
				for (const FName Name : Settings->AttributeNames)
				{
					if (!Domain->HasAttribute(Name))
					{
						PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("IncludeMissing",
							"GC | Apply Points By Bone: Attribute Names lists '{0}', but Points input {1} has no such attribute."),
							FText::FromName(Name), FText::AsNumber(PointsIndex)), Context);
						bFailed = true;
						break;
					}
				}
				if (bFailed)
				{
					break;
				}
			}

			TArray<FName> Names;
			TArray<EPCGMetadataTypes> Types;
			Domain->GetAttributes(Names, Types);
			for (const FName Name : Names)
			{
				if (Identity.Contains(Name))
				{
					continue;
				}
				bool bWanted = false;
				switch (Settings->AttributeFilter)
				{
				case EPCGGeometryCollectionApplyAttributeFilter::ExistingBoneAttributes: bWanted = Bones->HasAttribute(Name); break;
				case EPCGGeometryCollectionApplyAttributeFilter::All: bWanted = true; break;
				case EPCGGeometryCollectionApplyAttributeFilter::Include: bWanted = Settings->AttributeNames.Contains(Name); break;
				case EPCGGeometryCollectionApplyAttributeFilter::Exclude: bWanted = !Settings->AttributeNames.Contains(Name); break;
				}
				if (!bWanted)
				{
					continue;
				}

				const FPCGMetadataAttributeBase* Source = Domain->GetConstAttribute(Name);
				FPCGMetadataAttributeBase* Target = Bones->GetMutableAttribute(Name);
				if (Target && Target->GetTypeId() != Source->GetTypeId())
				{
					PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("TypeMismatch",
						"GC | Apply Points By Bone: '{0}' is {1} on Points input {2} but {3} on the bones of GC input {4}; convert one so the types match."),
						FText::FromName(Name), TypeName(Source->GetTypeId()), FText::AsNumber(PointsIndex),
						TypeName(Target->GetTypeId()), FText::AsNumber(DataIndex)), Context);
					bFailed = true;
					break;
				}
				if (!Target)
				{
					Target = Bones->CopyAttribute(Source, Name, /*bKeepParent=*/false, /*bCopyEntries=*/false, /*bCopyValues=*/false);
				}
				if (!Target)
				{
					continue;
				}
				if (!Considered.Contains(Name))
				{
					Considered.Add(Name);
					++NumWrittenAttributes;
				}
				for (int32 Bone = 0; Bone < NumBones; ++Bone)
				{
					if (Writes[Bone].Points == Points)
					{
						PCGUtilsGeometryCollectionBones::CopyValue(*Source, Writes[Bone].Entry, *Target, Bone);
					}
				}
			}
		}
		if (bFailed)
		{
			continue;
		}

		if (NumWrittenAttributes == 0)
		{
			PCGLog::LogWarningOnGraph(FText::Format(LOCTEXT("NothingWritten",
				"GC | Apply Points By Bone (GC input {0}): no point attribute passed the Attribute Filter, so no Bones attribute changed."),
				FText::AsNumber(DataIndex)), Context);
		}

		if (TransformSettings)
		{
			// Adds the output itself: the moved collection, or OutputData as it is when no point moved.
			PCGUtilsGeometryCollectionTransformBones::ApplyFromPoints(Context, TransformSettings, Input, OutputData, PointsLocalToWorld,
				PCGGeometryCollectionApplyPointsByBoneConstants::CollectionOutputPin, /*bQuietWhenUnmoved=*/true);
			continue;
		}

		FPCGTaggedData& Output = Context->OutputData.TaggedData.Emplace_GetRef(Input);
		Output.Data = OutputData;
		Output.Pin = PCGGeometryCollectionApplyPointsByBoneConstants::CollectionOutputPin;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
