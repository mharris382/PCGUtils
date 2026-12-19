#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDeleteDynamicMeshSelection.generated.h"

/** Which GeometryScript mesh-edit operation to delegate the deletion to. */
UENUM()
enum class EPCGDeleteDynamicMeshSelectionMode : uint8
{
	/** Deletes exactly the selected triangles (UGeometryScriptLibrary_MeshBasicEditFunctions::DeleteSelectedTrianglesFromMesh). Vertices still used by other, unselected triangles are left intact. */
	Triangles,

	/** Deletes every vertex touched by the selection (UGeometryScriptLibrary_MeshBasicEditFunctions::DeleteVerticesFromMesh), which also removes all triangles incident to those vertices - a broader deletion than Triangles mode when the selection's triangles share vertices with unselected triangles. */
	Vertices
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh selection selector delete remove selection vertex vertices triangles selected material id polygroup from by in"))
class PCGKITCHENDYNMESH_API UPCGDeleteDynamicMeshSelectionSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
	virtual bool RequiresSelection() const override { return true; }
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = DeleteMode == EPCGDeleteDynamicMeshSelectionMode::Triangles
			? UE::Geometry::EGeometryElementType::Face : UE::Geometry::EGeometryElementType::Vertex;
		return true;
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DeleteDynMeshSelection"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title;	}
#endif

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(
		FPCGContext* InContext) const override;

	virtual bool SupportsDeferredBuilderProcessing() const override { return true; }

protected:
#if WITH_EDITOR
	virtual void ApplyDeprecationBeforeUpdatePins(
		UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	/** Whether to delete the selected triangles only, or every vertex the selection touches (and, transitively, every triangle incident to those vertices). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	EPCGDeleteDynamicMeshSelectionMode DeleteMode = EPCGDeleteDynamicMeshSelectionMode::Triangles;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }
};

/** Uses the process base's default executor: all the work lives in the reusable operation. */
class PCGKITCHENDYNMESH_API FPCGDeleteDynamicMeshSelectionElement : public FPCGUtilsDynMeshProcessBaseElement
{
};

/** Deletes the effective selection from the mesh, as triangles or as every vertex the selection touches. */
class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshDeleteSelectionOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGDeleteDynamicMeshSelectionMode DeleteMode = EPCGDeleteDynamicMeshSelectionMode::Triangles;

	virtual bool Execute(
		const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};
