// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionOperationBase.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGSelectionBoundaryEdges.generated.h"

namespace PCGSelectionBoundaryEdgesConstants
{
	inline const FName SelectionInputPin = TEXT("Selection");
	inline const FName BoundaryOutputPin = TEXT("Boundary");
}

/** Converts an existing DynMesh selection into the edge selection around its triangle-region boundary. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Boundary of Selection Selection Outline Selection Selector DynMesh Select edges"))
class PCGKITCHENDYNMESH_API UPCGSelectionBoundaryEdgesSettings : public UPCGUtilsDynMeshSelectionOperationSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectionBoundaryEdges"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	/** Do not include region-boundary edges that are also open boundaries of the mesh itself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bExcludeMeshBoundaryEdges = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

protected:
	/** Its output is always edges, so there is no Selection Domain to choose. */
	virtual bool ExposesSelectionDomain() const override { return false; }
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const override;
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext,
		const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const override;
	virtual UE::Geometry::EGeometryElementType GetMaterializedOutputElementType(
		const UPCGDynamicMeshSelectionData* SelectionData) const override;
};
