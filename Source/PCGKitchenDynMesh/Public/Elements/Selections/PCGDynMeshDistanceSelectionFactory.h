// Copyright Max Harris
// Distance filter concepts adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsStandardEnums.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Details/PCGUtilsComparison.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"

#include "PCGDynMeshDistanceSelectionFactory.generated.h"

class UPCGBasePointData;

namespace PCGDynMeshDistanceSelectionFactoryConstants
{
	inline const FName TargetsInputPin = TEXT("Targets");
}

/** Selection factory comparing each mesh element's distance to its nearest target PCG point. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshDistanceSelectionFactoryData
	: public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> TargetPointData;

	UPROPERTY()
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrSmaller;

	UPROPERTY()
	double DistanceThreshold = 100.0;

	UPROPERTY()
	double Tolerance = 0.001;

	UPROPERTY()
	EPCGUtilsDistanceShape TargetDistanceMode = EPCGUtilsDistanceShape::Center;

	UPROPERTY()
	EPCGUtilsDistanceMetric DistanceMetric = EPCGUtilsDistanceMetric::Euclidean;

	UPROPERTY()
	bool bOverlapIsZero = true;

	UPROPERTY()
	bool bConvertTargetsToLocalSpace = true;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Deprecated 2026-12-11: hidden from the palette in favour of Selector | By Distance (PCGUtilsSelectors), which works
 * on every domain. Saved nodes still load and run exactly as before; they are not upgraded automatically.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Proximity Range Selection Selector DynMesh Select",
		DeprecatedNode, DeprecationMessage="Use Selector | By Distance (any domain)."))
class PCGKITCHENDYNMESH_API UPCGDynMeshDistanceSelectionFactoryProviderSettings
	: public UPCGUtilsDynMeshSelectionSourceSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshDistanceSelectionFactoryProviderSettings()
	{
#if WITH_EDITORONLY_DATA
		// Deprecated: Selector | By Distance replaces it in the palette.
		bExposeToLibrary = false;
#endif
	}

protected:
	/** Tests any element type directly, so Selection Domain is meaningful here. */
	virtual bool ExposesSelectionDomain() const override { return true; }


public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshDistanceSelectionFactory"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** Target points are world space; the mesh is in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsComparison Comparison = EPCGUtilsComparison::EqualOrSmaller;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	double DistanceThreshold = 100.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0",
		EditCondition="Comparison==EPCGUtilsComparison::NearlyEqual || Comparison==EPCGUtilsComparison::NearlyNotEqual", EditConditionHides, Units="cm"))
	double Tolerance = 0.001;

	/** Which part of each target point is spatialized when measuring distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDistanceShape TargetDistanceMode = EPCGUtilsDistanceShape::Center;

	/** When using target bounds, positions inside the target volume have zero distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="TargetDistanceMode!=EPCGUtilsDistanceShape::Center", EditConditionHides))
	bool bOverlapIsZero = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDistanceMetric DistanceMetric = EPCGUtilsDistanceMetric::Euclidean;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertTargetsToLocalSpace = true;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> SourceInputPinProperties() const override;
};
