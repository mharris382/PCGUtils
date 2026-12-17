// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGDynMeshBoundsSelectionTypes.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Details/PCGUtilsComparison.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Metadata/PCGAttributePropertySelector.h"

#include "PCGDynMeshBoundsSelectionFactory.generated.h"

class UPCGBasePointData;

namespace PCGDynMeshBoundsSelectionFactoryConstants
{
	inline const FName PointsInputPin = TEXT("Points");
}

/** Selection factory that tests mesh elements against the oriented bounds of one or more PCG points. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshBoundsSelectionFactoryData
	: public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PointData;

	UPROPERTY()
	EPCGDynMeshBoundsTestMode BoundsTestMode = EPCGDynMeshBoundsTestMode::ElementCenterInside;

	UPROPERTY()
	bool bConvertPointsToLocalSpace = true;

	UPROPERTY()
	bool bCompareNormal = false;

	UPROPERTY()
	FPCGAttributePropertyInputSelector NormalDirectionAttribute;

	UPROPERTY()
	FPCGUtilsDotComparison NormalComparison;

	UPROPERTY()
	EPCGDynMeshBoundsNormalOverlapMode NormalOverlapMode = EPCGDynMeshBoundsNormalOverlapMode::Any;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Deprecated 2026-12-11: hidden from the palette in favour of Selector | In Bounds (PCGUtilsSelectors), which works on
 * every domain. Saved nodes still load and run exactly as before; they are not upgraded automatically.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Select Bounds Point Bounds Selection Selector DynMesh",
		DeprecatedNode, DeprecationMessage="Use Selector | In Bounds (any domain)."))
class PCGKITCHENDYNMESH_API UPCGDynMeshBoundsSelectionFactoryProviderSettings
	: public UPCGUtilsDynMeshSelectionSourceSettings
{
	GENERATED_BODY()

protected:
	/** Tests any element type directly, so Selection Domain is meaningful here. */
	virtual bool ExposesSelectionDomain() const override { return true; }


public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshBoundsSelectionFactory"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** Point bounds are world space; the mesh is in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** How edge and triangle vertices are tested against each oriented point bound. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshBoundsTestMode BoundsTestMode = EPCGDynMeshBoundsTestMode::ElementCenterInside;

	/**
	 * Also require an element's normal to agree with a direction given by the point whose bounds it lies in.
	 * Each point supplies its own direction, so one node can select the faces facing one way under one point
	 * and the faces facing another way under the next.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Normal", meta=(PCG_Overridable))
	bool bCompareNormal = false;

	/**
	 * Attribute or property of the Points input giving the direction an element's normal is compared with.
	 * A vector in world space, or anything that converts to one; it need not be normalized but must not be zero.
	 * Defaults to the point's forward axis ($Rotation.Forward). Required when Compare Normal is on, unused
	 * otherwise.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Normal",
		meta=(PCG_Overridable, EditCondition="bCompareNormal", EditConditionHides))
	FPCGAttributePropertyInputSelector NormalDirectionAttribute;

	/**
	 * How closely an element's normal must agree with its point's direction. By default the dot product of the
	 * two must be at least 0.9. A threshold attribute is read from the Points input, one value per point.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Normal",
		meta=(PCG_Overridable, EditCondition="bCompareNormal", EditConditionHides))
	FPCGUtilsDotComparison NormalComparison;

	/** Whether an element lying in several points' bounds must pass the normal comparison for any or for all of them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Normal",
		meta=(PCG_Overridable, EditCondition="bCompareNormal", EditConditionHides))
	EPCGDynMeshBoundsNormalOverlapMode NormalOverlapMode = EPCGDynMeshBoundsNormalOverlapMode::Any;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	UPCGDynMeshBoundsSelectionFactoryProviderSettings();

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertPointsToLocalSpace = true;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> SourceInputPinProperties() const override;
};
