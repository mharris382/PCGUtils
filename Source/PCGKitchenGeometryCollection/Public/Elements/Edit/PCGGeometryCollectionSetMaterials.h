// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionSetMaterials.generated.h"

namespace PCGGeometryCollectionSetMaterialsConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/**
 * Gives the interior faces (made by cuts) and the exterior faces (the original surface) of a Geometry Collection a
 * material each. The interior material is also remembered for cuts made after this node.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection Set Material Assign Interior Exterior Internal Faces Bones Fracture GC GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSetMaterialsSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
	UPCGGeometryCollectionSetMaterialsSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSetMaterials"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Off leaves the interior faces' materials, and the one remembered for later cuts, as they are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bSetInteriorMaterial = false;

	/**
	 * Material of the interior faces: every face a cut has made so far. Later GC | Fracture nodes give it to the faces
	 * they cut from these bones too, so this node can come before the first fracture. In @Data mode: Soft Object Path or
	 * String, read from each GC's @Data.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bSetInteriorMaterial"))
	FPCGUtilsInputShorthandMaterial InteriorMaterial = FPCGUtilsInputShorthandMaterial(TEXT("InteriorMaterial"));

	/** Off leaves the exterior faces' materials as they are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bSetExteriorMaterial = false;

	/**
	 * Material of the exterior faces: the original surface, untouched by any cut. Replaces every slot those faces used,
	 * so leave it off for a mesh with several materials. In @Data mode: Soft Object Path or String, read from each GC's
	 * @Data.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bSetExteriorMaterial"))
	FPCGUtilsInputShorthandMaterial ExteriorMaterial = FPCGUtilsInputShorthandMaterial(TEXT("ExteriorMaterial"));

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionSetMaterialsElement : public IPCGElement
{
public:
	/** Loads material assets. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
