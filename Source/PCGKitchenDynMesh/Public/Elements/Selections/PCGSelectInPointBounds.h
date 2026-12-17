#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGDynamicMeshSelectionFilterBase.h"
#include "Elements/Selections/PCGDynMeshBoundsSelectionTypes.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGSelectInPointBounds.generated.h"

namespace PCGSelectInPointBoundsConstants
{
	inline const FName PointsInputPin = TEXT("Points");
}

/**
 * Selects Dynamic Mesh elements whose test position(s) fall inside the oriented bounding box of one or more PCG
 * points (point Transform + BoundsMin/BoundsMax). Point rotation is respected - a rotated marker defines a rotated
 * selection volume, not a world-aligned AABB. Multiple points union their regions together.
 *
 * If fed an existing Dynamic Mesh Selection (rather than a bare Dynamic Mesh), the result is intersected with it,
 * so this node can either seed a new selection from a mesh or narrow down an already-filtered one.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(DeprecatedNode, DeprecationMessage="Use Select Bounds (Selector) and Build DynMesh Selection."))
class PCGKITCHENDYNMESH_API UPCGSelectInPointBoundsSettings : public UPCGDynamicMeshSelectionFilterBaseSettings
{
	GENERATED_BODY()

public:
	UPCGSelectInPointBoundsSettings()
	{
#if WITH_EDITORONLY_DATA
		bExposeToLibrary = false;
#endif
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectInPointBounds"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** Point bounds are world space; the mesh is in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	virtual void PostLoad() override;

	/** Type of mesh element to select. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSelectionElementType ElementType = EPCGUtilsDynMeshSelectionElementType::Edge;

	/** How an element's vertices are tested against each point's oriented bounds. Vertices are always tested by exact position, so this is ignored for Vertex elements. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="ElementType!=EPCGUtilsDynMeshSelectionElementType::Vertex", EditConditionHides))
	EPCGDynMeshBoundsTestMode BoundsTestMode = EPCGDynMeshBoundsTestMode::ElementCenterInside;

	/** Before Convert To Local Space moved to the top of the panel (2026-12-15). Loaded into it by PostLoad. */
	UPROPERTY()
	bool bConvertPointsToLocalSpace = true;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGSelectInPointBoundsElement : public FPCGDynamicMeshSelectionFilterBaseElement
{
public:
	/** Resolving the target actor for point/mesh coordinate-space conversion requires the game thread. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }

protected:
	virtual bool ComputeMatchSelection(const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FDynamicMesh3& Mesh, const FPCGDynamicMeshSelectionCandidates& Candidates,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection) const override;
};
