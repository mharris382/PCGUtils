// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Elements/Points/PCGPaintPoints.h"

#include "PCGSelectorByPainter.generated.h"

namespace PCGSelectorByPainterPins
{
	inline const FName PainterLabel = TEXT("Painter");
}

/**
 * Selector | By Painter: turns a Painter into a Selector. The Painter is evaluated at every point the selector is
 * shown (a voxel cell's centre, a DynMesh triangle's centre or its vertices, a GC piece's corners...), as Point | Paint
 * evaluates it, and a point is selected when "value <Comparison> Threshold" holds.
 *
 * The comparison controls are those of a numeric compare filter (PCGEx Filter : Noise): the operator, the value compared
 * with as a constant or an attribute, and a tolerance for the two Nearly comparisons.
 *
 * Dropping a Painter wire on a Selector pin inserts this node; on a Voxel, DynMesh or GC selector pin, this node and
 * the matching Selector | To node (or set Domain here and skip the To node).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Painter Paint To Selector Value Threshold Compare Comparison Weight Mask Field Gradient"))
class PCGKITCHENSELECTORS_API UPCGSelectorByPainterSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorByPainter"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** The comparison, as PCGEx shows it on its compare filters: ">= 0.5", or ">= PainterThreshold". */
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** How each point's Painter value is compared with Threshold: a point is selected when "value <Comparison> Threshold" holds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	/**
	 * The value each point's Painter value is compared with. Painters usually give 0 to 1.
	 * Constant: the number set here. Attribute (a number: Integer32, Integer64, Float or Double; required in that mode,
	 * default 'PainterThreshold'; the constant is never a fallback): read from the data the selector is evaluated
	 * on. On a DynMesh, one value per mesh from its @Data domain ('@Data.Name', or a bare 'Name'). On a Geometry
	 * Collection, one value per bone from a Bones attribute ('Name'), or one per collection from '@Data.Name'. Voxel
	 * cells carry no attributes a Selector can read, so there Attribute mode is an error.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsPointShorthandDouble Threshold = FPCGUtilsPointShorthandDouble(0.5, TEXT("PainterThreshold"));

	/** Nearly Equal / Nearly Not Equal: how far apart two values may be and still count as equal. 0 or more. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0", EditConditionHides,
			EditCondition="Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual"))
	double Tolerance = 0.001;

	/**
	 * Which channel of a color Painter is compared. A scalar Painter ignores it. A channel the Painter leaves
	 * undefined reads 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Color Channel", meta=(PCG_Overridable))
	EPCGPaintPointsFloatChannel Channel = EPCGPaintPointsFloatChannel::R;

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
