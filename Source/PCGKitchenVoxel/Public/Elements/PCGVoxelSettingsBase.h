// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PCGUtilsSettingsCategories.h"
#include "PCGUtilsVoxel.h"
#include "Selectors/PCGVoxelSelector.h"
#include "Voxel/PCGVoxelGrid.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGVoxelSettingsBase.generated.h"

/**
 * Base of every Voxel | node: the palette category, the title color, and how the node reads a voxel set (Grid).
 * Nodes deriving straight from UPCGSettings must override GetType() or they land under Generic; this does it once.
 */
UCLASS(Abstract)
class PCGKITCHENVOXEL_API UPCGVoxelSettingsBase : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Voxel);
	}
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsVoxelNodeColor::Title; }
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif

	/** How the voxel set is read: cell size, grid placement, chunks, and what to do with points that break the contract. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Grid", meta=(PCG_Overridable))
	FPCGVoxelGridReadSettings Grid;

	/**
	 * Whether this node has the optional Selector pin (Voxel Selectors, always the last input pin). False by default:
	 * a node that limits its work to selected cells overrides this to return true, appends the pin with
	 * AddVoxelSelectorPin, and reads it with GetVoxelSelectors and PCGVoxelSelectors::SelectGridCells. Nothing
	 * connected must mean exactly what the node did before it had the pin.
	 */
	virtual bool UsesVoxelSelector() const { return false; }

	/** The voxel selectors connected to the Selector pin. Empty when the node has no such pin or nothing is connected. */
	TArray<TObjectPtr<const UPCGVoxelSelectorData>> GetVoxelSelectors(FPCGContext* Context) const;

protected:
	/**
	 * Appends the optional Selector pin when UsesVoxelSelector() is true; does nothing otherwise. Call it last in
	 * InputPinProperties, so the pin follows the data pin and any required pins. Tooltip says what a selected cell
	 * means for this node and what nothing connected means.
	 */
	void AddVoxelSelectorPin(TArray<FPCGPinProperties>& Pins, const FText& Tooltip) const;
};
