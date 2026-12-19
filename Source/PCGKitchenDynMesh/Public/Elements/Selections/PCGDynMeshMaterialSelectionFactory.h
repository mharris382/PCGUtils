// Copyright Max Harris

#pragma once

#include "Details/PCGUtilsInputShorthands.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"

#include "PCGDynMeshMaterialSelectionFactory.generated.h"

class UMaterialInterface;

/** How Select | By Material decides that a triangle's material matches. */
UENUM()
enum class EPCGUtilsDynMeshMaterialMatch : uint8
{
	/** The triangle's material is the same asset as Material. Compared by path; nothing is loaded. */
	ExactMaterial UMETA(DisplayName="Exact Material"),
	/** The triangle's material and Material share a base material, so instances of one parent match each other and the parent. Needs Material loaded. */
	SameBaseMaterial UMETA(DisplayName="Same Base Material"),
	/** The triangle's material slot (material ID) equals Material Slot. The material asset is ignored. */
	SlotIndex UMETA(DisplayName="Slot Index")
};

/** Triangle-native material predicate; the shared domain adapter handles vertex and edge consumers. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshMaterialSelectionFactoryData
	: public UPCGUtilsDynMeshDomainSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPCGUtilsInputShorthandMaterial Material;

	UPROPERTY()
	EPCGUtilsDynMeshMaterialMatch Match = EPCGUtilsDynMeshMaterialMatch::ExactMaterial;

	UPROPERTY()
	int32 MaterialSlot = 0;

	/** The constant Material, loaded on the game thread by Prepare when Same Base Material needs it. */
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> PreparedConstantMaterial;

	/** Loads the constant Material on the game thread for Same Base Material. */
	virtual bool Prepare(FPCGContext* InContext) override;

protected:
	virtual UE::Geometry::EGeometryElementType GetNativeElementTypeInternal() const override
	{
		return UE::Geometry::EGeometryElementType::Face;
	}
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateNativeOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Selects the triangles whose material matches. A triangle's material is the mesh data's Materials[material ID];
 * a mesh with no material ID attribute has every triangle in slot 0.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Material DynMesh Material ID Slot Section Base Parent Instance Selection Selector Select triangles elements get by"))
class PCGKITCHENDYNMESH_API UPCGDynMeshMaterialSelectionFactoryProviderSettings
	: public UPCGUtilsDynMeshDomainSelectionSourceSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshMaterialSelectionFactoryProviderSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshMaterialSelector"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	/** The material's asset name, the @Data attribute, or the slot; Same Base Material adds "base of". */
	virtual FString GetAdditionalTitleInformation() const override;

	/**
	 * The material to select. Constant: pick the asset. @Data: read it from each mesh's @Data domain, as a Soft
	 * Object Path or String attribute (default `@Data.Material`); the attribute is required in @Data mode and the
	 * constant is not a fallback. Exact Material compares paths and loads nothing. Same Base Material needs the
	 * material loaded: a constant is loaded when the node runs; an @Data material must be one of the mesh's own
	 * materials or already in memory. Unused by Slot Index.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Match != EPCGUtilsDynMeshMaterialMatch::SlotIndex", EditConditionHides))
	FPCGUtilsInputShorthandMaterial Material;

	/**
	 * Exact Material: the triangle's material is that asset. Same Base Material: it shares Material's base material
	 * (instances of one parent match). Slot Index: its material slot equals Material Slot, whatever the slot holds;
	 * use this on meshes with no material list.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshMaterialMatch Match = EPCGUtilsDynMeshMaterialMatch::ExactMaterial;

	/**
	 * The material slot (material ID) to select, from 0. Must not be negative; on a mesh with a material list it must
	 * be a slot of that list. Used only by Slot Index.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, UIMin="0",
		EditCondition="Match == EPCGUtilsDynMeshMaterialMatch::SlotIndex", EditConditionHides))
	int32 MaterialSlot = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
};
