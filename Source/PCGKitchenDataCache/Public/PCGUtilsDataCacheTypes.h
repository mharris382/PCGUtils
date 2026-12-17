#pragma once

#include "CoreMinimal.h"
#include "PCGUtilsDataCacheTypes.generated.h"

UENUM(BlueprintType)
enum class EPCGUtilsDataCache : uint8
{
	Offline,
	Runtime
};

UENUM()
enum class EPCGUtilsDataCacheReferenceOutput : uint8
{
	PointData UMETA(DisplayName="Point Data"),
	AttributeSet UMETA(DisplayName="Attribute Set")
};

namespace PCGUtilsDataCache
{
	PCGKITCHENDATACACHE_API extern const FName CacheAssetPathAttribute;
}
