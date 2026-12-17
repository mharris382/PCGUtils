// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Data/PCGUtilsPackedDynMesh.h"
#include "Elements/PCGUtilsFractureElementBase.h"
#include "FunctionLibraries/PCGUtilsGeometryCollectionBonePoints.h"

#include "PCGGeometryCollectionPack.generated.h"

namespace PCGGeometryCollectionPackConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName PointsOutputPin = TEXT("Points");
}

/** GC | Bones To Points, with each piece's own mesh on its point. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection Pack Bones Pieces To Points Store Mesh Reference Soft Object Path Physics Convert Fracture GC GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionPackSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCPack"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** The GC is in the target actor's space; the points are world space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	/**
	 * Point attribute (Soft Object Path) that refers to each piece's mesh, a UDynamicMesh with its vertices relative to
	 * the point. Required; DynMesh | Unpack must read the same name. The mesh lives until the PCG component generates
	 * again or is cleaned up, and is never saved, so use it within the same generation.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName MeshAttributeName = PCGUtilsPackedDynMesh::DefaultMeshAttribute;

	/** Weld edges at normal, UV and color seams, so each piece is one closed mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bWeldVertices = true;

	/** Copies every Bones attribute of the piece's bone onto its point, under the same name and type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bCopyBoneAttributes = true;

	/**
	 * Writes the interior material chosen with GC | Set Materials on each point, so an unpacked piece turned back into
	 * a GC still uses it for later cuts. Nothing is written for a GC that never went through GC | Set Materials.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bKeepInteriorMaterial = true;

	/** Optional point attribute (Soft Object Path) Keep Interior Material writes. Must match GC | From DynMesh's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, EditCondition="bKeepInteriorMaterial", EditConditionHides))
	FName InteriorMaterialAttributeName = PCGUtilsGeometryCollectionIdentity::InteriorMaterialAttribute;

	/** What else each point says about its bone: the same attributes as GC | Bones To Points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Bone Attributes", meta=(PCG_Overridable, ShowOnlyInnerProperties))
	FPCGUtilsGeometryCollectionBonePointAttributes BoneAttributes;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionPackElement : public IPCGElement
{
public:
	/** Creates objects. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	/** Every generation must claim its meshes again, or the component drops them. */
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
