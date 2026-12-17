// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGDynamicMeshSelectionBase.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"

#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGBuildDynMeshSelection.generated.h"

class UPCGUtilsDynMeshSelectionFactoryData;

/**
 * Evaluates a tree of selection factories against a DynMesh and emits existing materialized selection data. Given a
 * Builder, it emits a Builder that carries that selection as its active selection (see ExecuteBuilderInput).
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections", meta=(Keywords="DynMesh mesh build selection selector"))
class PCGKITCHENDYNMESH_API UPCGBuildDynMeshSelectionSettings
	: public UPCGDynamicMeshSelectionBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("BuildDynMeshSelection"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	/** Element domain tested by every factory in the input tree. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSelectionElementType ElementType = EPCGUtilsDynMeshSelectionElementType::Triangle;

	/** The output pin follows the Mesh pin: a Builder in gives a Builder out, anything else DynMesh Selection. */
	virtual bool HasDynamicPins() const override { return true; }
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

namespace PCGBuildDynMeshSelection
{
	/** The Geometry element type Realize Selection's Element Type setting names. False for an unknown value. */
	PCGKITCHENDYNMESH_API bool ToGeometryElementType(EPCGUtilsDynMeshSelectionElementType ElementType,
		UE::Geometry::EGeometryElementType& OutElementType);

	/**
	 * What Realize Selection computes on one mesh: every element of ElementType among Candidates that passes all
	 * Factories (already sorted by priority). Shared by the node on realised meshes and by the Builder decorator it
	 * emits for a Builder, so both select the same elements. Errors name the failing Selector; false when one fails.
	 */
	PCGKITCHENDYNMESH_API bool EvaluateSelectors(
		TConstArrayView<const UPCGUtilsDynMeshSelectionFactoryData*> Factories,
		UE::Geometry::EGeometryElementType ElementType,
		const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FDynamicMesh3& Mesh,
		const FPCGDynamicMeshSelectionCandidates& Candidates,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection);
}

class PCGKITCHENDYNMESH_API FPCGBuildDynMeshSelectionElement
	: public FPCGDynamicMeshSelectionBaseElement
{
public:
	/** Spatial factories may resolve the mesh target actor while initializing their operations. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }

protected:
	/**
	 * A Builder on the Mesh pin becomes a Builder that, when realised, realises the original and then sets this
	 * node's selection as the active selection of the result: exactly what the node gives on the realised mesh.
	 * The next node of the chain therefore works on that selection, as it would downstream of the realised node.
	 */
	virtual void ExecuteBuilderInput(FPCGContext* Context, const FPCGTaggedData& Input) const override;

	virtual bool CreateSelection(const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FDynamicMesh3& Mesh, const FPCGDynamicMeshSelectionCandidates& Candidates,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection) const override;
};
