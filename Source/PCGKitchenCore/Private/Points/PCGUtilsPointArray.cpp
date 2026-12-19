// Copyright Max Harris

#include "Points/PCGUtilsPointArray.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataCommon.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "Utils/PCGValueRange.h"

namespace PCGUtilsPointArray
{
	static UPCGPointArrayData* Convert(FPCGContext* Context, const UPCGBasePointData* In)
	{
		UPCGPointArrayData* Out = FPCGContext::NewObject_AnyThread<UPCGPointArrayData>(Context);
		Out->InitializeFromDataWithParams(FPCGInitializeFromDataParams(In));
		UPCGBasePointData::SetPoints(In, Out, {}, /*bCopyAll=*/true);
		// The source is often a temporary: own the attribute values instead of reading them through it.
		FlattenPoints(Out);
		return Out;
	}

	void FlattenPoints(UPCGBasePointData* Points)
	{
		if (!Points)
		{
			return;
		}

		// UPCGBasePointData::Flatten (UE 5.8) only clears the point keys when the metadata has no attribute in ANY
		// domain, but FPCGMetadataDomain::FlattenAndCompress drops every entry of a domain that has no attribute.
		// Points that carry keys while only @Data has attributes are then renumbered 0..N-1 against an element
		// domain with no entries: "Output generated for pin '...' does not have valid point metadata". Keys with no
		// per-point attribute hold no value, so clear them first; a later attribute write allocates new ones.
		const UPCGMetadata* Metadata = Points->ConstMetadata();
		const FPCGMetadataDomain* Elements = Metadata ? Metadata->GetConstDefaultMetadataDomain() : nullptr;
		const bool bNoPointAttributes = Elements && Elements->GetAttributeCount() == 0;
		auto ClearKeys = [Points]()
		{
			// Allocated, not freed: on data made without initialised values the next write would allocate them
			// again and read whatever the memory held as keys.
			TPCGValueRange<int64> Keys = Points->GetMetadataEntryValueRange(/*bAllocate=*/true);
			for (int32 Index = 0; Index < Keys.Num(); ++Index)
			{
				Keys[Index] = PCGInvalidEntryKey;
			}
		};
		if (bNoPointAttributes)
		{
			ClearKeys();
		}

		Points->Flatten();

		if (bNoPointAttributes)
		{
			// Flatten allocates the keys again, and does not initialise them on data made without initialised values.
			ClearKeys();
		}
	}

	UPCGPointArrayData* ToPointArray(FPCGContext* Context, UPCGBasePointData* In)
	{
		if (!In)
		{
			return nullptr;
		}
		if (UPCGPointArrayData* Array = Cast<UPCGPointArrayData>(In))
		{
			return Array;
		}
		return Convert(Context, In);
	}

	UPCGPointArrayData* DuplicateAsPointArray(FPCGContext* Context, const UPCGBasePointData* In)
	{
		if (!In)
		{
			return nullptr;
		}
		if (In->IsA<UPCGPointArrayData>())
		{
			return Cast<UPCGPointArrayData>(In->DuplicateData(Context));
		}
		return Convert(Context, In);
	}

	UPCGData* DuplicateData(FPCGContext* Context, const UPCGData* In, bool bInitializeMetadata)
	{
		if (!In)
		{
			return nullptr;
		}
		const UPCGBasePointData* Points = Cast<UPCGBasePointData>(In);
		if (Points && !Points->IsA<UPCGPointArrayData>())
		{
			return Convert(Context, Points);
		}
		return In->DuplicateData(Context, bInitializeMetadata);
	}
}
