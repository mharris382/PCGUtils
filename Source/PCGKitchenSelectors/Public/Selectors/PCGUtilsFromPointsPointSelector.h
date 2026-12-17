// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGUtilsFromPointsPointSelector.generated.h"

class UPCGBasePointData;

/** How Selector | From Points finds the elements its points stand for. */
UENUM(BlueprintType)
enum class EPCGUtilsSelectorFromPointsMatch : uint8
{
	/**
	 * Per point data: by the ID attribute of the element type asked for when the points carry it, otherwise by
	 * another ID attribute they do carry (converted), otherwise by position.
	 */
	Automatic,

	/** By an ID attribute only. Point data with none of the ID attributes that can serve the element type is an error. */
	ByID UMETA(DisplayName="By ID"),

	/** By position only; ID attributes are not read. */
	ByPosition UMETA(DisplayName="By Position"),
};

/**
 * The Selector made by Selector | From Points: points that stand for elements, one point per selected element.
 *
 * Its answer is per element, not per point, so it overrides SelectElements: an element set says what its elements are
 * (FPCGUtilsElementPoints::Kind) and which data they belong to, and this selector looks for the matching ID attribute
 * on its points. See Docs/PCGUtilsSelectors.md, "Selector | From Points".
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENSELECTORS_API UPCGUtilsFromPointsPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PointData;

	UPROPERTY()
	EPCGUtilsSelectorFromPointsMatch Match = EPCGUtilsSelectorFromPointsMatch::Automatic;

	UPROPERTY()
	FName VertexIDAttribute = TEXT("VertexIndex");

	UPROPERTY()
	FName TriangleIDAttribute = TEXT("TriangleId");

	UPROPERTY()
	FName BoneIDAttribute = TEXT("GC_BoneIndex");

	UPROPERTY()
	FName MeshIDAttribute = TEXT("DynMeshID");

	UPROPERTY()
	FName CollectionIDAttribute = TEXT("GC_DataId");

	/** By position: a point further than this from every element selects nothing. 0: no limit. */
	UPROPERTY()
	double MaxDistance = 0.0;

	/** Per point, for consumers with no elements of their own: each of this selector's points selects the nearest point asked about. */
	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;
	virtual bool SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const override;

	struct FSourceSpatial;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

private:
	/** Every point of PointData with a grid over their positions, made on first use (voxel cells are asked about one at a time). */
	TSharedPtr<const FSourceSpatial> GetSourceSpatial() const;

	mutable FCriticalSection SourceSpatialLock;
	mutable TSharedPtr<const FSourceSpatial> SourceSpatial;
};
