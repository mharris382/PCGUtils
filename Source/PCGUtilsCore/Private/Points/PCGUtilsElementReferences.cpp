// Copyright Max Harris

#include "Points/PCGUtilsElementReferences.h"

#include "Data/PCGBasePointData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"

#define LOCTEXT_NAMESPACE "PCGUtilsElementReferences"

int64 FPCGUtilsElementReferenceRouter::FPointDataIdentity::GetId(const int64 InEntryKey) const
{
	return PerPoint ? PerPoint->GetValueFromItemKey(InEntryKey) : DataLevel;
}

void FPCGUtilsElementReferenceRouter::InitializeIds(
	TConstArrayView<int64> InTargetIds, const FName InDataIdAttribute, const FText& InProducerNode)
{
	InputDataIds.Reset();
	InputDataIds.Append(InTargetIds);
	NumInputs = InTargetIds.Num();
	DataIdAttribute = InDataIdAttribute;
	ProducerNode = InProducerNode;
}

bool FPCGUtilsElementReferenceRouter::ResolveIdentity(
	const UPCGBasePointData& InPoints,
	const int32 InPointsIndex,
	const FText& InNodeName,
	FPointDataIdentity& OutIdentity,
	FText& OutError) const
{
	OutIdentity = FPointDataIdentity();
	if (DataIdAttribute.IsNone())
	{
		// Identity routing switched off by the user.
		return true;
	}

	const UPCGMetadata* Metadata = InPoints.ConstMetadata();
	if (!Metadata)
	{
		return true;
	}

	auto TypeName = [](int16 TypeId)
	{
		return StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(TypeId);
	};

	if (const FPCGMetadataDomain* Elements = Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Elements))
	{
		if (const FPCGMetadataAttributeBase* Base = Elements->GetConstAttribute(DataIdAttribute))
		{
			if (Base->GetTypeId() != static_cast<int16>(EPCGMetadataTypes::Integer64))
			{
				OutError = FText::Format(LOCTEXT("DataIdType",
					"{0}: point attribute '{1}' (Data Id Attribute) on Points input {2} is {3}; it must be Integer64, as {4} writes it."),
					InNodeName, FText::FromName(DataIdAttribute), FText::AsNumber(InPointsIndex), TypeName(Base->GetTypeId()), ProducerNode);
				return false;
			}
			OutIdentity.PerPoint = static_cast<const FPCGMetadataAttribute<int64>*>(Base);
			return true;
		}
	}

	if (const FPCGMetadataDomain* DataDomain = Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data))
	{
		if (const FPCGMetadataAttributeBase* Base = DataDomain->GetConstAttribute(DataIdAttribute))
		{
			if (Base->GetTypeId() != static_cast<int16>(EPCGMetadataTypes::Integer64))
			{
				OutError = FText::Format(LOCTEXT("DataIdDataType",
					"{0}: @Data attribute '{1}' (Data Id Attribute) on Points input {2} is {3}; it must be Integer64."),
					InNodeName, FText::FromName(DataIdAttribute), FText::AsNumber(InPointsIndex), TypeName(Base->GetTypeId()));
				return false;
			}
			OutIdentity.DataLevel = static_cast<const FPCGMetadataAttribute<int64>*>(Base)->GetValueFromItemKey(PCGFirstEntryKey);
			OutIdentity.bHasDataLevel = true;
		}
	}
	return true;
}

FPCGUtilsElementReferenceRouter::ERoute FPCGUtilsElementReferenceRouter::Classify(
	const int64 InPointDataId, const int64 InTargetDataId) const
{
	if (InPointDataId == InTargetDataId)
	{
		return ERoute::Target;
	}
	return InputDataIds.Contains(InPointDataId) ? ERoute::OtherInput : ERoute::Unmatched;
}

#undef LOCTEXT_NAMESPACE
