// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Details/PCGUtilsPointShorthands.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Metadata/PCGAttributePropertySelector.h"

#include "PCGGeometryCollectionSelectByAttribute.generated.h"

/** What kind of value the two operands are read as. */
UENUM()
enum class EPCGGeometryCollectionAttributeCompareType : uint8
{
	/** Integer32, Integer64, Float or Double attributes. */
	Numeric UMETA(DisplayName="Numeric"),

	/** Boolean attributes. */
	Boolean UMETA(DisplayName="Boolean")
};

UENUM()
enum class EPCGGeometryCollectionBooleanComparison : uint8
{
	Equal UMETA(DisplayName="Equal"),
	NotEqual UMETA(DisplayName="Not Equal")
};

/** Selects pieces by comparing one of their Bones attributes with a constant or another attribute. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectByAttributeFactoryData
	: public UPCGUtilsGeometryCollectionSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGGeometryCollectionAttributeCompareType Type = EPCGGeometryCollectionAttributeCompareType::Numeric;

	UPROPERTY()
	FPCGAttributePropertyInputSelector OperandA;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::NearlyEqual;

	UPROPERTY()
	FPCGUtilsPointShorthandDouble OperandB;

	UPROPERTY()
	double Tolerance = UE_DOUBLE_KINDA_SMALL_NUMBER;

	UPROPERTY()
	EPCGGeometryCollectionBooleanComparison BooleanComparison = EPCGGeometryCollectionBooleanComparison::Equal;

	UPROPERTY()
	FPCGUtilsPointShorthandBoolean BooleanOperandB = FPCGUtilsPointShorthandBoolean(true);

	virtual bool Evaluate(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FPCGContext* InContext,
		FDataflowTransformSelection& OutSelection) const override;
	virtual void ApplyInversion(
		const FPCGUtilsGeometryCollectionSelectionEvaluationContext& InEvaluationContext,
		FDataflowTransformSelection& InOutSelection) const override;

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * GC | Select | By Numeric Attribute and By Bool Attribute: keeps the pieces whose own attribute passes a comparison,
 * the way a numeric or boolean compare filter does for points. One node with two palette entries.
 *
 * Any Bones attribute can be read: one a fracture wrote (Bone Attributes), one copied in from points, or one added with
 * the stock attribute nodes. Both operands are read from the collection being selected. Only pieces are tested; lift the
 * result to clusters with the hierarchy selectors.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Geometry Collection GC Attribute Metadata Numeric Bool Boolean Compare Comparison Filter Value Threshold Tag Grout Operation Index Pieces Bones"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSelectByAttributeSettings
	: public UPCGUtilsGeometryCollectionSelectionFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGGeometryCollectionSelectByAttributeSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSelectByAttribute"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** Whether to compare numbers or Booleans. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionAttributeCompareType Type = EPCGGeometryCollectionAttributeCompareType::Numeric;

	/**
	 * The attribute to test on each piece. Required. A bare name reads the Bones domain; '@Data.Name' reads one value for
	 * the whole collection. Numeric needs Integer32, Integer64, Float or Double; Boolean needs Boolean.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGAttributePropertyInputSelector OperandA;

	/** How Operand A is compared with Operand B. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Type == EPCGGeometryCollectionAttributeCompareType::Numeric", EditConditionHides))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::NearlyEqual;

	/** What to compare with: a number, or a numeric attribute of the same collection (per bone, or '@Data.Name'). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Type == EPCGGeometryCollectionAttributeCompareType::Numeric", EditConditionHides))
	FPCGUtilsPointShorthandDouble OperandB;

	/** How far apart two values may be and still count as nearly equal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0",
		EditCondition="Type == EPCGGeometryCollectionAttributeCompareType::Numeric && (Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual)", EditConditionHides))
	double Tolerance = UE_DOUBLE_KINDA_SMALL_NUMBER;

	/** How Operand A is compared with Operand B. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Comparison",
		EditCondition="Type == EPCGGeometryCollectionAttributeCompareType::Boolean", EditConditionHides))
	EPCGGeometryCollectionBooleanComparison BooleanComparison = EPCGGeometryCollectionBooleanComparison::Equal;

	/** What to compare with: true or false, or a Boolean attribute of the same collection (per bone, or '@Data.Name'). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, DisplayName="Operand B",
		EditCondition="Type == EPCGGeometryCollectionAttributeCompareType::Boolean", EditConditionHides))
	FPCGUtilsPointShorthandBoolean BooleanOperandB = FPCGUtilsPointShorthandBoolean(true);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsGeometryCollectionFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsGeometryCollectionFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
