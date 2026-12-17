// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Elements/PCGUtilsFractureElementBase.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"

#include "PCGGeometryCollectionSelectionFromPoints.generated.h"

class UPCGBasePointData;

namespace PCGGeometryCollectionSelectionFromPointsConstants
{
	inline const FName PointsInputPin = TEXT("Points");
}

/** Turns bone indices carried on PCG points into a native Geometry Collection bone selection. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectionFromPointsFactoryData : public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PointData;

	UPROPERTY()
	FName BoneIndexAttribute;

	UPROPERTY()
	bool bValidateSourceIdentity = true;

	UPROPERTY()
	FName DataIdAttribute = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

	UPROPERTY()
	FName SourceIdAttribute = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	UPROPERTY()
	FName SourceStateIdAttribute = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	UPROPERTY()
	FName SourceRevisionAttribute = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Authors a reusable bone selection from points, so all the spatial logic can stay in ordinary PCG/PCGEx
 * filters upstream. This node does the bookkeeping those filters cannot: proving the bone indices still refer
 * to the collection state they were read from.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Selection Bone Indices From Points",
		DeprecatedNode, DeprecationMessage="Use GC | Select | From Points (Selector | From Points with Domain GC Bones)."))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectionFromPointsSettings : public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
	/** Deprecated 2026-12-13: hidden from the palette in favour of Selector | From Points. Saved nodes load and run as before. */
	UPCGGeometryCollectionSelectionFromPointsSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectionFromPoints"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
#endif

	/** Integer point attribute holding Geometry Collection bone indices, as written by GC Bones To Points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName BoneIndexAttribute = PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute;

	/**
	 * Require the points' recorded source collection state to match the collection being selected against.
	 *
	 * Leave this on. Bone indices are only meaningful against one exact collection state - fracture and prune
	 * both reindex them - so applying stale indices does not fail, it silently selects the wrong pieces.
	 * Disable only when deliberately re-applying indices to a collection you know is structurally identical.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bValidateSourceIdentity = true;

	/**
	 * Optional Integer64 point attribute (or @Data attribute) naming the GC data each point was made from, as GC |
	 * Bones To Points writes it. When the points carry it, each GC this selector is evaluated against takes only its
	 * own points, so the points of several GCs can be filtered and merged into one point data and still select the
	 * right bones; points made from no GC on the consuming node are ignored with one warning. When absent the
	 * selector behaves as before (Validate Source Identity applies). None turns identity routing off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName DataIdAttribute = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

	/** Integer64 point attribute with the source collection lineage id. Required by Validate Source Identity on points without a Data Id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceIdAttribute = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	/** Integer64 point attribute with the exact source collection state. Required by Validate Source Identity on points without a Data Id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceStateIdAttribute = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	/** Optional Integer32 point attribute with the source revision, used only to word the stale-points error. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceRevisionAttribute = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
