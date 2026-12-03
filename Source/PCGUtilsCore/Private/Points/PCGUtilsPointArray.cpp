// Copyright Max Harris

#include "Points/PCGUtilsPointArray.h"

#include "Data/PCGBasePointData.h"
#include "Data/PCGPointArrayData.h"
#include "PCGContext.h"

namespace PCGUtilsPointArray
{
	static UPCGPointArrayData* Convert(FPCGContext* Context, const UPCGBasePointData* In)
	{
		UPCGPointArrayData* Out = FPCGContext::NewObject_AnyThread<UPCGPointArrayData>(Context);
		Out->InitializeFromDataWithParams(FPCGInitializeFromDataParams(In));
		UPCGBasePointData::SetPoints(In, Out, {}, /*bCopyAll=*/true);
		// The source is often a temporary: own the attribute values instead of reading them through it.
		Out->Flatten();
		return Out;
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
