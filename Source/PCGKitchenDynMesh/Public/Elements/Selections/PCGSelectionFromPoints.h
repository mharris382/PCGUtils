#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGDynamicMeshSelectionBase.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGSelectionFromPoints.generated.h"

namespace PCGSelectionFromPointsConstants
{
	inline const FName PointsInputPin = TEXT("Points");
}

/** Creates a dynamic-mesh vertex selection from vertex IDs stored on PCG points. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(DeprecatedNode, DeprecationMessage="Use Select from Points (Selector) and Build DynMesh Selection."))
class PCGKITCHENDYNMESH_API UPCGSelectionFromPointsSettings : public UPCGDynamicMeshSelectionBaseSettings
{
	GENERATED_BODY()

public:
	UPCGSelectionFromPointsSettings()
	{
#if WITH_EDITORONLY_DATA
		bExposeToLibrary = false;
#endif
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectionFromPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName VertexIndexAttribute = TEXT("VertexIndex");

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGSelectionFromPointsElement : public FPCGDynamicMeshSelectionBaseElement
{
protected:
	virtual bool CreateSelection(const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FDynamicMesh3& Mesh, const FPCGDynamicMeshSelectionCandidates& Candidates,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection) const override;
};
