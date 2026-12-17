// Copyright Max Harris

#pragma once

// DynMesh only. Lives in PCGUtilsSelectors (2026-12-11) to share the random pick (PCGUtilsRandomSubset) with the
// random steps of Select | Expand / Contract and the GC selectors.

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Utilities/PCGUtilsRandomSubset.h"

#include "PCGDynMeshRandomSelection.generated.h"

/** Selects a seeded random Count or Percent of the mesh's elements, in whichever element type it is evaluated. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENSELECTORS_API UPCGDynMeshRandomSelectionFactoryData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPCGUtilsRandomSubsetSettings Random;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Select | Random: a seeded random pick of a mesh's vertices, edges or triangles. Count and Percent count the elements
 * of the type it is evaluated in (the consumer's, or Selection Domain's), over the whole mesh.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Random Shuffle Seed Percent Count Selection Selector DynMesh Select Scatter"))
class PCGKITCHENSELECTORS_API UPCGDynMeshRandomSelectionSettings : public UPCGUtilsDynMeshSelectionSourceSettings
{
	GENERATED_BODY()

protected:
	/** Picks from any element type directly. */
	virtual bool ExposesSelectionDomain() const override { return true; }

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshRandomSelection"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	/** How many elements are picked (a Count, or a Percent of the elements), and the seed that picks them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsRandomSubsetSettings Random;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
