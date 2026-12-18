// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsComparison.h"
#include "Factories/PCGUtilsFactoryProvider.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Selectors/PCGVoxelSelector.h"

#include "PCGVoxelCompareSelector.generated.h"

/** What Voxel | Select | Compare tests. */
UENUM()
enum class EPCGVoxelCompareSelectorMode : uint8
{
	/** The attribute is a number, compared with Value (Voxel | Select | Numeric Compare). */
	Numeric,
	/** The attribute is true or false (Voxel | Select | Bool Compare). A number counts as true when it is not 0. */
	Bool,
};

/**
 * The Voxel Selector made by Voxel | Select | Numeric Compare and Bool Compare: selects the filled cells whose point
 * has an attribute value that passes a test. The attribute is read from the voxel set the selector is used on (the
 * points of the node it is wired into), so the attributes Voxel | Properties writes filter cells directly.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel")
class PCGKITCHENSELECTORS_API UPCGVoxelCompareSelectorData : public UPCGVoxelSelectorData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGVoxelCompareSelectorMode Mode = EPCGVoxelCompareSelectorMode::Numeric;

	UPROPERTY()
	FPCGAttributePropertyInputSelector Attribute;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	UPROPERTY()
	double Value = 1.0;

	UPROPERTY()
	double Tolerance = 0.0001;

	UPROPERTY()
	bool bExpected = true;

	UPROPERTY()
	bool bSelectEmptyCells = false;

	virtual TSharedPtr<FPCGVoxelSelectorOperation> CreateOperation(FPCGContext* Context, const FPCGVoxelGrid& Grid) const override;
	virtual bool PriorityAffectsResult() const override { return false; }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Voxel | Select | Numeric Compare and Voxel | Select | Bool Compare: a Voxel Selector that selects cells by a point
 * attribute of the voxel set it is used on. One node, two palette entries (Mode). No input pins: the attribute is
 * read from the points of the voxel node the selector is wired into, when that node runs.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Voxel",
	meta=(Keywords="Voxel Cell Cells Selector Select Compare Numeric Number Bool Boolean Attribute Filter Threshold Properties Greater Less Equal True False"))
class PCGKITCHENSELECTORS_API UPCGVoxelCompareSelectorSettings : public UPCGUtilsFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGVoxelCompareSelectorSettings();

#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FName GetDefaultNodeName() const override { return TEXT("VoxelCompareSelector"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
	virtual bool IsNodeTitleInverted() const override { return bInvert; }
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGVoxelCompareSelectorSettings, bInvert)
			|| InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGVoxelCompareSelectorSettings, Mode);
	}
#endif
	virtual FString GetAdditionalTitleInformation() const override;

	/** Numeric: the attribute is a number compared with Value. Bool: the attribute is true or false. Set by the palette entry. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings")
	EPCGVoxelCompareSelectorMode Mode = EPCGVoxelCompareSelectorMode::Numeric;

	/**
	 * Required. The point attribute (or point property) to test, read from the voxel set this selector is used on:
	 * one value per point, so every cell of a chunk has its point's value. Numeric mode: any number type. Bool mode:
	 * a Boolean, or a number (true when not 0). Voxel | Properties writes attributes meant for this (OpenSideCount,
	 * IsSurrounded, Depth, ...). It is an error when the voxel set does not have it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGAttributePropertyInputSelector Attribute;

	/** How the attribute value (left) is compared with Value (right). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGVoxelCompareSelectorMode::Numeric", EditConditionHides))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrGreater;

	/** The number the attribute value is compared with. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode == EPCGVoxelCompareSelectorMode::Numeric", EditConditionHides))
	double Value = 1.0;

	/** For Nearly Equal and Nearly Not Equal: how far from Value still counts as equal. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, ClampMin="0",
			EditCondition="Mode == EPCGVoxelCompareSelectorMode::Numeric && (Comparison == EPCGUtilsComparison::NearlyEqual || Comparison == EPCGUtilsComparison::NearlyNotEqual)", EditConditionHides))
	double Tolerance = 0.0001;

	/** Select the cells whose attribute is this: true (default) or false. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Is", EditCondition="Mode == EPCGVoxelCompareSelectorMode::Bool", EditConditionHides))
	bool bExpected = true;

	/**
	 * What to answer for an empty cell, which has no point and so no attribute value. Off (default): not selected.
	 * Only matters to nodes that ask about empty cells.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bSelectEmptyCells = false;

	/** Select every cell the test does not. Applied by the voxel node this selector is wired into. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

	/** Order among the selectors of the pin this one is wired into. Never changes what is selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const override;
};
