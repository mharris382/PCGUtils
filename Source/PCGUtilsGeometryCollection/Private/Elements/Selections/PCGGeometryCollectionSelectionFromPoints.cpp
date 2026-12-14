// Copyright Max Harris

#include "Elements/Selections/PCGGeometryCollectionSelectionFromPoints.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGGeometryCollectionData.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePoints.h"
#include "GeometryCollection/GeometryCollection.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "PCGUtilsGeometryCollection.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGGCSelectionFromPoints"

bool UPCGGeometryCollectionSelectionFromPointsFactoryData::Evaluate(
	const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
	FPCGContext* InContext,
	FDataflowTransformSelection& OutSelection) const
{
	static const FText NodeName = LOCTEXT("NodeName", "GC | Select | Bones From Points");

	if (BoneIndexAttribute.IsNone())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("EmptyAttribute", "Select Bones From Points requires a Bone Index Attribute name."), InContext);
		return false;
	}

	const int32 NumTransforms = InEvaluationContext.NumTransforms();
	OutSelection.InitializeFromCollection(InEvaluationContext.Collection, false);

	// Which GC data a point belongs to, when the points say. The router knows every GC input of the node this
	// selector is being evaluated for, so a point made from a sibling input is skipped silently and only a point
	// made from none of them counts as unmatched.
	TArray<const UPCGGeometryCollectionData*> NodeCollections;
	FPCGUtilsGeometryCollectionPointRouter::GatherCollectionInputs(InContext, NodeCollections);
	NodeCollections.AddUnique(&InEvaluationContext.CollectionData);
	FPCGUtilsGeometryCollectionPointRouter Router;
	Router.Initialize(NodeCollections, DataIdAttribute);
	const int64 TargetDataId = InEvaluationContext.CollectionData.GetDataId();
	// A selector is evaluated once per GC input; node-level warnings are logged on the first one only.
	const bool bLogNodeWarnings = Router.IsFirstInput(InEvaluationContext.CollectionData);

	// Identity of the collection we are being asked to select against.
	int64 TargetSourceId = 0;
	int64 TargetStateId = 0;
	int32 TargetRevision = INDEX_NONE;
	if (bValidateSourceIdentity)
	{
		TargetSourceId = PCGUtilsGeometryCollectionIdentity::FoldGuid(InEvaluationContext.CollectionData.GetCollectionId());
		TargetStateId = PCGUtilsGeometryCollectionIdentity::FoldGuid(InEvaluationContext.CollectionData.GetStateId());
		TargetRevision = InEvaluationContext.CollectionData.GetRevision();
	}

	// A TSet both removes duplicates and lets us report how many distinct bones actually resolved.
	TSet<int32> SelectedBones;
	int32 NumNegative = 0;
	int32 NumOutOfRange = 0;
	int32 NumStale = 0;
	int32 NumConsidered = 0;
	int32 NumUnmatched = 0;
	bool bAnyStaleData = false;
	bool bAnyDataWithoutIdentity = false;
	bool bAnyDataWithIdentity = false;
	int32 StaleRevision = INDEX_NONE;

	for (int32 PointsIndex = 0; PointsIndex < PointData.Num(); ++PointsIndex)
	{
		const UPCGBasePointData* Data = PointData[PointsIndex];
		const UPCGMetadata* PointMetadata = Data ? Data->ConstMetadata() : nullptr;
		const FPCGMetadataDomain* ElementsDomain = PointMetadata
			? PointMetadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements) : nullptr;
		const FPCGMetadataAttribute<int32>* BoneAttribute =
			ElementsDomain ? ElementsDomain->GetConstTypedAttribute<int32>(BoneIndexAttribute) : nullptr;
		if (!BoneAttribute)
		{
			PCGLog::LogWarningOnGraph(FText::Format(
				LOCTEXT("MissingAttribute",
					"Select Bones From Points skipped point data without the integer attribute '{0}'."),
				FText::FromName(BoneIndexAttribute)), InContext);
			continue;
		}

		FPCGUtilsGeometryCollectionPointRouter::FPointDataIdentity Identity;
		FText IdentityError;
		if (!Router.ResolveIdentity(*Data, PointsIndex, NodeName, Identity, IdentityError))
		{
			PCGLog::LogErrorOnGraph(IdentityError, InContext);
			return false;
		}

		const auto Entries = Data->GetConstMetadataEntryValueRange();

		if (Identity.HasIdentity())
		{
			bAnyDataWithIdentity = true;
			// The Data Id says which GC each point was made from, so no state check is needed: a matching Data Id
			// means the bone indices are valid against this exact index space.
			for (const int64 Entry : Entries)
			{
				switch (Router.Classify(Identity.GetId(Entry), TargetDataId))
				{
				case FPCGUtilsGeometryCollectionPointRouter::ERoute::OtherInput:
					continue;
				case FPCGUtilsGeometryCollectionPointRouter::ERoute::Unmatched:
					++NumUnmatched;
					continue;
				case FPCGUtilsGeometryCollectionPointRouter::ERoute::Target:
					break;
				}

				++NumConsidered;
				const int32 BoneIndex = BoneAttribute->GetValueFromItemKey(Entry);
				if (BoneIndex < 0)
				{
					++NumNegative;
				}
				else if (BoneIndex >= NumTransforms)
				{
					++NumOutOfRange;
				}
				else
				{
					SelectedBones.Add(BoneIndex);
				}
			}
			continue;
		}

		// --- No Data Id: the behaviour before identity routing existed --------------------------------------------
		bAnyDataWithoutIdentity = true;

		const FPCGMetadataAttribute<int64>* SourceIdAttr = bValidateSourceIdentity
			? ElementsDomain->GetConstTypedAttribute<int64>(SourceIdAttribute) : nullptr;
		const FPCGMetadataAttribute<int64>* StateIdAttr = bValidateSourceIdentity
			? ElementsDomain->GetConstTypedAttribute<int64>(SourceStateIdAttribute) : nullptr;
		const FPCGMetadataAttribute<int32>* RevisionAttr = bValidateSourceIdentity
			? ElementsDomain->GetConstTypedAttribute<int32>(SourceRevisionAttribute) : nullptr;

		if (bValidateSourceIdentity && !SourceIdAttr)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("MissingSourceId",
					"Select Bones From Points: Points input {0} has '{1}' but no Integer64 attribute '{2}' (Source Id "
					"Attribute), which Validate Source Identity needs. Use GC Bones To Points to author the points, or "
					"disable Validate Source Identity."),
				FText::AsNumber(PointsIndex), FText::FromName(BoneIndexAttribute), FText::FromName(SourceIdAttribute)), InContext);
			return false;
		}
		if (bValidateSourceIdentity && !StateIdAttr)
		{
			PCGLog::LogErrorOnGraph(FText::Format(
				LOCTEXT("MissingSourceStateId",
					"Select Bones From Points: Points input {0} has '{1}' but no Integer64 attribute '{2}' (Source State "
					"Id Attribute), which Validate Source Identity needs. Use GC Bones To Points to author the points, "
					"or disable Validate Source Identity."),
				FText::AsNumber(PointsIndex), FText::FromName(BoneIndexAttribute), FText::FromName(SourceStateIdAttribute)), InContext);
			return false;
		}

		for (const int64 Entry : Entries)
		{
			++NumConsidered;

			if (bValidateSourceIdentity)
			{
				// StateId is the authoritative check: it is unique per collection state, so it catches both
				// "different collection" and "same collection, different state" in one comparison.
				if (StateIdAttr->GetValueFromItemKey(Entry) != TargetStateId
					|| SourceIdAttr->GetValueFromItemKey(Entry) != TargetSourceId)
				{
					++NumStale;
					if (!bAnyStaleData)
					{
						bAnyStaleData = true;
						StaleRevision = RevisionAttr ? RevisionAttr->GetValueFromItemKey(Entry) : INDEX_NONE;
					}
					continue;
				}
			}

			const int32 BoneIndex = BoneAttribute->GetValueFromItemKey(Entry);
			if (BoneIndex < 0)
			{
				++NumNegative;
			}
			else if (BoneIndex >= NumTransforms)
			{
				++NumOutOfRange;
			}
			else
			{
				SelectedBones.Add(BoneIndex);
			}
		}
	}

	if (bLogNodeWarnings && bAnyDataWithoutIdentity && Router.NumDistinctInputs() > 1)
	{
		Router.WarnAmbiguousWithoutIdentity(InContext, NodeName);
	}
	if (bLogNodeWarnings && NumUnmatched > 0)
	{
		Router.WarnUnmatched(InContext, NodeName, NumUnmatched);
	}

	if (bAnyStaleData)
	{
		// A hard error, not a warning: silently selecting the wrong fracture pieces is far worse than failing.
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("StaleSource",
				"Select Bones From Points rejected {0} of {1} points authored against a different collection "
				"state (points say revision {2}, target is revision {3}). Re-run GC Bones To Points against "
				"the collection you are selecting on."),
			FText::AsNumber(NumStale), FText::AsNumber(NumConsidered),
			FText::AsNumber(StaleRevision), FText::AsNumber(TargetRevision)), InContext);
		return false;
	}

	if (NumNegative > 0 || NumOutOfRange > 0)
	{
		PCGLog::LogWarningOnGraph(FText::Format(
			LOCTEXT("InvalidIndices",
				"Select Bones From Points ignored {0} negative and {1} out-of-range bone index/indices "
				"(collection has {2} bones)."),
			FText::AsNumber(NumNegative), FText::AsNumber(NumOutOfRange),
			FText::AsNumber(NumTransforms)), InContext);
	}

	if (SelectedBones.IsEmpty())
	{
		// Every point belonged to another GC input: this GC simply has no selected bones, which routing makes normal.
		const bool bAllRoutedElsewhere = bAnyDataWithIdentity && !bAnyDataWithoutIdentity && NumConsidered == 0;
		if (bAllRoutedElsewhere)
		{
			return true;
		}
		PCGLog::LogWarningOnGraph(
			LOCTEXT("EmptySelection", "Select Bones From Points resolved to zero bones."), InContext);
		return true;
	}

	TArray<int32> BoneArray = SelectedBones.Array();
	BoneArray.Sort();
	OutSelection.SetFromArray(BoneArray);

	UE_LOG(LogPCGUtilsGeometryCollection, Verbose,
		TEXT("Select Bones From Points: %d point(s) -> %d unique bone(s) of %d"),
		NumConsidered, BoneArray.Num(), NumTransforms);
	return true;
}

void UPCGGeometryCollectionSelectionFromPointsFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		FName LocalAttribute = BoneIndexAttribute;
		bool bLocalValidate = bValidateSourceIdentity;
		Ar << LocalAttribute;
		Ar << bLocalValidate;
		for (FName Name : {DataIdAttribute, SourceIdAttribute, SourceStateIdAttribute, SourceRevisionAttribute})
		{
			Ar << Name;
		}
	}
}

UPCGGeometryCollectionSelectionFromPointsSettings::UPCGGeometryCollectionSelectionFromPointsSettings()
{
#if WITH_EDITORONLY_DATA
	// Deprecated: Selector | From Points replaces it in the palette.
	bExposeToLibrary = false;
#endif
}

#if WITH_EDITOR
FText UPCGGeometryCollectionSelectionFromPointsSettings::GetUndecoratedNodeTitle() const
{
	return LOCTEXT("Title", "GC | Select | Bones From Points");
}

FText UPCGGeometryCollectionSelectionFromPointsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Builds a Geometry Collection bone selection from bone indices carried on PCG points, so the spatial "
		"filtering can be done with ordinary PCG and PCGEx nodes upstream. Duplicate, negative and "
		"out-of-range indices are dropped, and points authored against a different collection state are "
		"rejected rather than silently applied to the wrong pieces.");
}

FString UPCGGeometryCollectionSelectionFromPointsSettings::GetAdditionalTitleInformation() const
{
	return BoneIndexAttribute.ToString();
}
#endif

FName UPCGGeometryCollectionSelectionFromPointsSettings::GetMainOutputPin() const
{
	return PCGUtilsGeometryCollectionSelectionFactoryConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGGeometryCollectionSelectionFromPointsSettings::GetFactoryTypeId() const
{
	return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGGeometryCollectionSelectionFromPointsSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(
		PCGGeometryCollectionSelectionFromPointsConstants::PointsInputPin, EPCGDataType::Point, true, true).SetRequiredPin();
	return Pins;
}

UPCGUtilsGeometryCollectionFactoryData* UPCGGeometryCollectionSelectionFromPointsSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory) const
{
	TArray<TObjectPtr<const UPCGBasePointData>> Inputs;
	for (const FPCGTaggedData& Input :
		InContext->InputData.GetInputsByPin(PCGGeometryCollectionSelectionFromPointsConstants::PointsInputPin))
	{
		if (const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Input.Data))
		{
			Inputs.Add(Points);
		}
	}

	if (Inputs.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(
			LOCTEXT("MissingPoints", "Select Bones From Points requires point data on its Points pin."), InContext);
		return nullptr;
	}

	UPCGGeometryCollectionSelectionFromPointsFactoryData* Factory = InFactory
		? Cast<UPCGGeometryCollectionSelectionFromPointsFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGGeometryCollectionSelectionFromPointsFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->PointData = MoveTemp(Inputs);
	Factory->BoneIndexAttribute = BoneIndexAttribute;
	Factory->bValidateSourceIdentity = bValidateSourceIdentity;
	Factory->DataIdAttribute = DataIdAttribute;
	Factory->SourceIdAttribute = SourceIdAttribute;
	Factory->SourceStateIdAttribute = SourceStateIdAttribute;
	Factory->SourceRevisionAttribute = SourceRevisionAttribute;
	return Super::CreateFactory(InContext, Factory);
}

#undef LOCTEXT_NAMESPACE
