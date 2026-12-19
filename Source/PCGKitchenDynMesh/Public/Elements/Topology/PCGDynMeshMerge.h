// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshBuilderFactory.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshMerge.generated.h"

class UMaterialInterface;
namespace UE::Geometry { class FDynamicMesh3; }

namespace PCGDynMeshMergeConstants
{
	inline const FName InputPin = TEXT("In");
	inline const FName OutputPin = TEXT("Out");
}

namespace PCGUtilsDynMeshMerge
{
	/**
	 * Appends From to Into as separate geometry: nothing is welded, cut or unioned. From's material IDs are moved onto
	 * IntoMaterials, which gains any material it did not have, so every triangle keeps its material.
	 */
	PCGKITCHENDYNMESH_API void Append(UE::Geometry::FDynamicMesh3& Into, TArray<UMaterialInterface*>& IntoMaterials,
		const UE::Geometry::FDynamicMesh3& From, TConstArrayView<TObjectPtr<UMaterialInterface>> FromMaterials);
}

/**
 * Several Builders as one Builder. Nothing is fitted here: for each seed every child is built against that seed
 * exactly as it would be on its own, with its own fitting, and the results are appended into one mesh. Realization
 * needs no knowledge of this node; it builds the root and the root builds its children.
 */
UCLASS()
class PCGKITCHENDYNMESH_API UPCGDynMeshMergeBuilderData : public UPCGUtilsDynMeshBuilderFactoryData
{
	GENERATED_BODY()

public:
	/** The merged Builders, in the order they were connected. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGUtilsDynMeshBuilderFactoryData>> Sources;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshBuilderOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Merges everything on its input into one: DynMesh data into one DynMesh, Builders into one Builder. The parts stay
 * separate geometry in one mesh (no Boolean, no welding).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="Merge Append Combine Join Group Builder Builders DynMesh Dynamic Mesh Union materials with"))
class PCGKITCHENDYNMESH_API UPCGDynMeshMergeSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshMerge"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshTopology);
	}
#endif

	/** The output is a Builder when Builders are connected and a DynMesh otherwise. */
	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshMergeElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
