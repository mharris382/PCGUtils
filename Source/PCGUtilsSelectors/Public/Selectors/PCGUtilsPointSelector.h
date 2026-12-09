// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Data/Registry/PCGDataType.h"
#include "Factories/PCGUtilsFactoryData.h"
#include "Points/PCGUtilsElementPoints.h"

#include "PCGUtilsPointSelector.generated.h"

struct FPCGContext;

/**
 * The Selector pin type: a selector that belongs to no one domain. It is what every Selector | node puts out and
 * what Selector | To Voxel, To DynMesh and To GC take. A Voxel Selector, DynMesh Selector or GC Selection pin does
 * not take it as it is: the PCG editor inserts the matching Selector | To node when the wire is dropped.
 */
USTRUCT(meta=(PCG_DataTypeDisplayName="Selector"))
struct FPCGUtilsSelectorDataTypeInfo : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGUTILSSELECTORS_API);

	/** Other plugins may register data that converts to a Selector when wired onto its pin (PCGUtilsConversions). */
	PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(PCGUTILSSELECTORS_API);
};

namespace PCGUtilsSelectorPins
{
	/** The output of every Selector | node, and the input of the Selector | To nodes. */
	inline const FName SelectorLabel = TEXT("Selector");
}

namespace PCGUtilsSelectorColors
{
	/** A neutral light slate, for the Selector | node titles and the Selector pin: they belong to no one domain. */
	inline FLinearColor Neutral() { return FLinearColor::FromSRGBColor(FColor::FromHex(TEXT("8A94A6FF"))); }
}

/**
 * A point selector at work. Its single job is a batch answer: given a set of points, one bit per point.
 *
 * It knows nothing about meshes, bones or cells, and nothing about Invert or the match rule: the wrapper that
 * holds it turns elements into points, calls Select once, and reduces the answer. Select is const and may be
 * called from several threads at once (DynMesh nodes evaluate their inputs in parallel).
 */
class PCGUTILSSELECTORS_API FPCGUtilsPointSelectorOperation
{
public:
	virtual ~FPCGUtilsPointSelectorOperation() = default;

	/**
	 * Fills OutMask with one bit per point of Points, in order: true where the point is selected. False (already
	 * logged on the graph) when the points could not be evaluated.
	 *
	 * Read Points.GetTransforms() and GetLocalBounds() when that is enough. Call Points.GetOrBuildPointData only
	 * when real point data is needed (attributes, an engine or third-party point filter): it is made on the first
	 * call and costs a point data per evaluation.
	 */
	virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const = 0;
};

/**
 * A Selector: something that selects points and nothing else. It is what a Selector | node puts on its Selector pin.
 * A Selector | To node hands it to the wrapper of its domain (UPCGVoxelPointSelectorData,
 * UPCGUtilsDynMeshPointSelectorData, UPCGUtilsGeometryCollectionPointSelectorData), and the wrapper is what a
 * Voxel, DynMesh or GC node receives.
 *
 * Never changed once its node has made it. Prepare (from UPCGUtilsFactoryData) is called once by the node, before
 * the selector is used; do one-time work there.
 */
UCLASS(Abstract, ClassGroup=(Procedural))
class PCGUTILSSELECTORS_API UPCGUtilsPointSelectorData : public UPCGUtilsFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsSelectorDataTypeInfo)

	/**
	 * Select everything this selector does not. Never applied by the selector or its operation: the Selector | To
	 * node copies it into its domain's own invert flag, so the domain's machinery applies it exactly once.
	 */
	UPROPERTY()
	bool bInvert = false;

	/** The selector ready to answer. Null (already logged on the graph) when it cannot be evaluated. Context may be null in tests. */
	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const
		PURE_VIRTUAL(UPCGUtilsPointSelectorData::CreateOperation, return nullptr;);

	/**
	 * Set when this selector gives the same answer for everything, whatever it is shown (Selector | All, Selector |
	 * None). The wrappers then answer every element of their domain directly, converting nothing to points, so the
	 * answer does not depend on the conversion or the match rule (a GC piece without valid bounds is still selected
	 * by All). Unset (the default): the selector is asked about points as usual.
	 */
	virtual TOptional<bool> GetConstantAnswer() const { return {}; }

	/**
	 * One bit per element of Points: what every wrapper asks after its domain's conversion. The default runs the
	 * operation once over the points and reduces the answer with Points' match rule. A selector whose answer is
	 * defined per element rather than per point overrides it: Selector | AND / OR / NOT combine their inputs' element
	 * answers (each input reduced and inverted on its own first), as the domain compounds do. False (already logged)
	 * when the selector could not be evaluated. Invert is not applied here.
	 */
	virtual bool SelectElements(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutElementMask) const;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

namespace PCGUtilsPointSelectors
{
	/**
	 * What every wrapper does after its domain's conversion: runs the point selector once over Points and reduces
	 * the answer with Points' match rule. OutElementMask has one bit per element of Points. False (already logged)
	 * when the selector could not be evaluated.
	 */
	PCGUTILSSELECTORS_API bool SelectElements(const UPCGUtilsPointSelectorData* Selector, const FPCGUtilsElementPoints& Points,
		FPCGContext* Context, TBitArray<>& OutElementMask);
}
