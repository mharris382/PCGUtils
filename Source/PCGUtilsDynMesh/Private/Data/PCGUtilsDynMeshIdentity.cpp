// Copyright Max Harris

#include "Data/PCGUtilsDynMeshIdentity.h"

#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttribute.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGUtilsDynMeshIdentity)

namespace PCGUtilsDynMeshIdentityPrivate
{
	template <typename T>
	static bool ReadIdentityValue(const UPCGData& Data, FName AttributeName, T& OutValue)
	{
		if (AttributeName.IsNone())
		{
			return false;
		}
		const UPCGMetadata* Metadata = Data.ConstMetadata();
		const FPCGMetadataDomain* Domain = Metadata ? Metadata->GetConstMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		const FPCGMetadataAttribute<T>* Attribute = Domain ? Domain->GetConstTypedAttribute<T>(AttributeName) : nullptr;
		if (!Attribute)
		{
			return false;
		}
		OutValue = Attribute->GetValueFromItemKey(PCGFirstEntryKey);
		return true;
	}

	template <typename T>
	static void WriteIdentityValue(UPCGData& Data, FName AttributeName, const T& Value)
	{
		if (AttributeName.IsNone() || !FPCGMetadataAttributeBase::IsValidName(AttributeName))
		{
			return;
		}
		UPCGMetadata* Metadata = Data.MutableMetadata();
		FPCGMetadataDomain* Domain = Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr;
		if (!Domain)
		{
			return;
		}
		// Replace, whatever type an attribute of this name had before (including one inherited from upstream).
		Domain->DeleteAttribute(AttributeName);
		Domain->CreateAttribute<T>(AttributeName, Value, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
	}
}

bool PCGUtilsDynMeshIdentity::FindMeshID(const UPCGData& Data, FName MeshIDAttributeName, int64& OutMeshID)
{
	return PCGUtilsDynMeshIdentityPrivate::ReadIdentityValue<int64>(Data, MeshIDAttributeName, OutMeshID);
}

int64 PCGUtilsDynMeshIdentity::GetMeshID(const UPCGData& Data, FName MeshIDAttributeName)
{
	int64 MeshID = 0;
	return FindMeshID(Data, MeshIDAttributeName, MeshID) ? MeshID : static_cast<int64>(Data.UID);
}

int32 PCGUtilsDynMeshIdentity::GetOperationCount(const UPCGData& Data, FName OperationCountAttributeName)
{
	int32 Count = 0;
	PCGUtilsDynMeshIdentityPrivate::ReadIdentityValue<int32>(Data, OperationCountAttributeName, Count);
	return Count;
}

void PCGUtilsDynMeshIdentity::Stamp(UPCGData& Target, const UPCGData& Source, const FPCGUtilsDynMeshIdentityNames& Names,
	bool bTopologyChanged)
{
	// Read both before writing: Target may have inherited Source's metadata, or be Source itself.
	const int64 MeshID = GetMeshID(Source, Names.MeshIDAttributeName);
	const int32 Count = GetOperationCount(Source, Names.OperationCountAttributeName) + (bTopologyChanged ? 1 : 0);
	PCGUtilsDynMeshIdentityPrivate::WriteIdentityValue<int64>(Target, Names.MeshIDAttributeName, MeshID);
	PCGUtilsDynMeshIdentityPrivate::WriteIdentityValue<int32>(Target, Names.OperationCountAttributeName, Count);
}

namespace PCGUtilsDynMeshIdentityPrivate
{
	template <typename T>
	static void CopyIdentityValue(UPCGData& Target, const UPCGData& Source, FName AttributeName)
	{
		if (AttributeName.IsNone())
		{
			return;
		}
		T Value{};
		if (ReadIdentityValue<T>(Source, AttributeName, Value))
		{
			WriteIdentityValue<T>(Target, AttributeName, Value);
			return;
		}
		UPCGMetadata* Metadata = Target.MutableMetadata();
		if (FPCGMetadataDomain* Domain = Metadata ? Metadata->GetMetadataDomain(PCGMetadataDomainID::Data) : nullptr)
		{
			if (Domain->HasAttribute(AttributeName))
			{
				Domain->DeleteAttribute(AttributeName);
			}
		}
	}
}

void PCGUtilsDynMeshIdentity::CopyFrom(UPCGData& Target, const UPCGData& Source, const FPCGUtilsDynMeshIdentityNames& Names)
{
	PCGUtilsDynMeshIdentityPrivate::CopyIdentityValue<int64>(Target, Source, Names.MeshIDAttributeName);
	PCGUtilsDynMeshIdentityPrivate::CopyIdentityValue<int32>(Target, Source, Names.OperationCountAttributeName);
}
