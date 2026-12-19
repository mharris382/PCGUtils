// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGCommon.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionSource.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"

#include "PCGDynMeshSelectionFromPointsFactory.generated.h"

class UPCGBasePointData;

/** Whether the integer values read from PCG points are Dynamic Mesh vertex IDs or triangle IDs. */
UENUM()
enum class EPCGDynMeshSelectionFromPointsIDMode : uint8
{
	VertexIDs UMETA(DisplayName="Vertex IDs"),
	TriangleIDs UMETA(DisplayName="Triangle IDs")
};

namespace PCGDynMeshSelectionFromPointsFactoryConstants
{
	inline const FName PointsInputPin = TEXT("Points");

	/** Vertex ID presets reuse the shared Selector/Selection representation indices from the source base. */
	inline constexpr int32 VertexIDSelectorPreconfiguredIndex =
		PCGUtilsDynMeshSelectionSourceConstants::SelectorPreconfiguredIndex;
	inline constexpr int32 VertexIDSelectionPreconfiguredIndex =
		PCGUtilsDynMeshSelectionSourceConstants::SelectionPreconfiguredIndex;

	/** "Selection From Triangle IDs" alias presets. */
	inline constexpr int32 TriangleIDSelectorPreconfiguredIndex = 1100;
	inline constexpr int32 TriangleIDSelectionPreconfiguredIndex = 1101;
}

/** Selection factory that matches vertex or triangle IDs read from an integer attribute on PCG points. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshSelectionFromPointsFactoryData
	: public UPCGUtilsDynMeshDomainSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PointData;

	UPROPERTY()
	EPCGDynMeshSelectionFromPointsIDMode IDMode = EPCGDynMeshSelectionFromPointsIDMode::VertexIDs;

	UPROPERTY()
	FName VertexIndexAttribute = TEXT("VertexIndex");

	UPROPERTY()
	FName TriangleIdAttribute = TEXT("TriangleId");

	UPROPERTY()
	FName MeshIDAttribute = TEXT("DynMeshID");

protected:
	virtual UE::Geometry::EGeometryElementType GetNativeElementTypeInternal() const override
	{
		return IDMode == EPCGDynMeshSelectionFromPointsIDMode::TriangleIDs
			? UE::Geometry::EGeometryElementType::Face
			: UE::Geometry::EGeometryElementType::Vertex;
	}
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateNativeOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Deprecated 2026-12-13: hidden from the palette in favour of Selector | From Points (PCGUtilsSelectors), which works on
 * every domain and is listed for meshes as Select | Vertices / Triangles / Edges From Points. Saved nodes still load
 * and run exactly as before; they are not upgraded automatically.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Vertex IDs Triangle IDs Face IDs Point Indices Selection Selector Selection From Triangle IDs DynMesh Select convert index array list set",
		DeprecatedNode, DeprecationMessage="Use Select | Vertices From Points or Select | Triangles From Points (Selector | From Points)."))
class PCGKITCHENDYNMESH_API UPCGDynMeshSelectionFromPointsFactoryProviderSettings
	: public UPCGUtilsDynMeshDomainSelectionSourceSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshSelectionFromPointsFactoryProviderSettings();

#if WITH_EDITOR
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSelectionFromPointsFactory"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/** Whether the point values are Dynamic Mesh vertex IDs or triangle IDs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshSelectionFromPointsIDMode IDMode = EPCGDynMeshSelectionFromPointsIDMode::VertexIDs;

	/** Integer point attribute containing Dynamic Mesh vertex IDs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="IDMode == EPCGDynMeshSelectionFromPointsIDMode::VertexIDs", EditConditionHides))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/** Integer point attribute containing Dynamic Mesh triangle IDs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="IDMode == EPCGDynMeshSelectionFromPointsIDMode::TriangleIDs", EditConditionHides))
	FName TriangleIdAttribute = TEXT("TriangleId");

	/**
	 * Optional Integer64 point attribute (or @Data attribute) naming the mesh each point was made from, as DynMesh |
	 * To Points writes it. A point data that carries it gives each mesh only the points made from that mesh, so with
	 * several meshes a vertex or triangle ID never selects on a mesh it was not read from. Point data without it is
	 * used for every mesh, as before. None turns matching off; nodes saved before 2026-12-13 load with None. A mesh
	 * that none of the points name gets an empty selection, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	FName MeshIDAttribute = TEXT("DynMeshID");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual void Serialize(FArchive& Ar) override;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> SourceInputPinProperties() const override;
};
