// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Creation/CreatePrimitive/PCGCreatePrimitiveSettingsBase.h"
#include "Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h"

#include "PCGDynMeshSourcePrimitive.generated.h"

class UPCGDynamicMeshData;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGDynMeshBuilderFromDynMeshConstants
{
	inline const FName DynMeshPin = TEXT("DynMesh");
}

/**
 * The options object behind Builder | From DynMesh: the role UPCGCreatePrimitiveStaticMeshSettings plays for a Static
 * Mesh asset. It holds a copy of the DynMesh data's mesh, made when the Builder node runs, and appends a copy at the
 * placement transform. The copy is never changed, so realising it later on any thread only reads it.
 *
 * ContentHash and Materials are reflected so the Builder's CRC (which serializes this object) changes with the mesh.
 */
UCLASS(DisplayName = "DynMesh")
class PCGKITCHENDYNMESH_API UPCGCreatePrimitiveDynMeshSettings : public UPCGCreatePrimitiveSettingsBase
{
	GENERATED_BODY()

public:
	/** Hash of the mesh's vertices and triangles. */
	UPROPERTY()
	uint32 ContentHash = 0;

	/** The source data's materials: the realised mesh's material IDs index these. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialInterface>> Materials;

	/** The source mesh, in its own space. Not reflected. */
	TSharedPtr<const UE::Geometry::FDynamicMesh3> Mesh;

	virtual void AppendPrimitive(UDynamicMesh* TargetMesh, const FTransform& Transform) const override;
	virtual TArray<UMaterialInterface*> GetPrimitiveMaterials() const override;
};

class UPCGPrimitiveBuilderFactoryData;

namespace PCGUtilsDynMeshSourceBuilder
{
	/**
	 * A Builder whose shape is a copy of Data's mesh, with its materials, fitted by Fitting. Null when Data holds no
	 * mesh or a mesh with no triangles; nothing is logged, so the caller can name its own input. Used by Builder | From
	 * DynMesh and by DynMesh | Copy Builders when it outputs Builders.
	 */
	PCGKITCHENDYNMESH_API UPCGPrimitiveBuilderFactoryData* Make(
		FPCGContext* Context, const UPCGDynamicMeshData* Data, const FPCGUtilsFittingDetails& Fitting);
}

/**
 * Builder | From DynMesh: DynMesh data as a Builder, one per input. A leaf like the primitive Builders, whose shape is
 * the mesh as it came in: its natural frame is the mesh's own origin and axes and its natural bounds the mesh's
 * bounding box, so the Fitting block places it in each seed exactly as it places a Static Mesh. Realised with no
 * seeds (DynMesh | Copy Builders, No Seeds) it gives the mesh back where it was. Inserted when DynMesh data is
 * wired onto a Builder pin. The other way is DynMesh | Copy Builders.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Creation",
	meta=(Keywords="DynMesh Builder Build Builders deferred convert conversion to from dynamic mesh", PCGUtilsDoc="PCGUtilsDynMesh/PrimitiveBuilder.md"))
class PCGKITCHENDYNMESH_API UPCGDynMeshBuilderFromDynMeshSettings : public UPCGPrimitiveBuilderProviderSettingsBase
{
	GENERATED_BODY()

public:
	/** The input already is a mesh: nothing to put out as a DynMesh here. */
	virtual bool OffersDynMeshOutput() const override { return false; }

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("BuilderFromDynMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Each output keeps the tags of the DynMesh it was made from. */
	virtual FName GetOutputSourcePin() const override { return PCGDynMeshBuilderFromDynMeshConstants::DynMeshPin; }

	/** The first input's Builder: the whole result when one DynMesh is connected. */
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;
	/** One Builder per DynMesh on the DynMesh pin, in order. */
	virtual void CreateFactoriesBase(FPCGContext* InContext, TArray<UPCGUtilsFactoryData*>& OutFactories) const override;

	/**
	 * Warn when a mesh is not closed (it has boundary edges). A union or other boolean with an open mesh gives poor
	 * results. The mesh is never repaired here.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bWarnIfNotClosed = false;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	/** Unused: this node makes one options object per input (MakePrimitive). */
	virtual UPCGCreatePrimitiveSettingsBase* CreatePrimitiveSettings(FPCGContext* InContext) const override { return nullptr; }

private:
	UPCGCreatePrimitiveSettingsBase* MakePrimitive(FPCGContext* InContext, const UPCGDynamicMeshData* Data, int32 InputIndex) const;
};
