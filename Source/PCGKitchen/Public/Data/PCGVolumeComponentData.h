// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGVolumeComponentData.generated.h"

/**
 * Authored values shared by a volume's spatial and DynMesh outputs.
 *
 * Every field's Category is the struct's own name on purpose: shown with ShowOnlyInnerProperties, the Details panel
 * then lists the fields under the owning property's category (the Volume header) instead of a second header.
 */
USTRUCT(BlueprintType)
struct PCGKITCHEN_API FVolumeComponentData
{
	GENERATED_BODY()

	/** General-purpose ID for grouping or identifying volumes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="VolumeComponentData")
	int32 VolumeID = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="VolumeComponentData", meta=(ClampMin="0", ClampMax="1", UIMin="0", UIMax="1"))
	float VolumeDensity = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="VolumeComponentData")
	FLinearColor VolumeColor = FLinearColor::White;
};
