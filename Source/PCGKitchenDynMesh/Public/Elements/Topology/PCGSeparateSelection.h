#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGSeparateSelection.generated.h"

/** Which GeometryScript mesh-edit operation to delegate the split to, mirroring Delete Mesh Selection's Delete Mode. */
UENUM()
enum class EPCGDynMeshSeparationMode : uint8
{
	/** Splits along exactly the selected/unselected triangles. Vertices shared across the split are duplicated onto both outputs. */
	Triangles,

	/** Splits along every vertex touched by the selection, which also removes all triangles incident to those vertices from the opposite output - a cleaner cut than Triangles mode when the selection's triangles share vertices with the rest of the mesh. */
	Vertices
};

/**
 * Splits a Dynamic Mesh Selection's source mesh into two independent Dynamic Mesh outputs: Selected (only the
 * selected elements) and Unselected (everything else). Each output is a full deep copy of the source mesh with the
 * opposite side deleted via GeometryScript - no region extraction/weld is involved, since the two halves are meant
 * to end up as separate meshes rather than being recombined.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh", meta=(Keywords="DynMesh mesh selection selector separate split selection sub copy get from"))
class PCGKITCHENDYNMESH_API UPCGSeparateSelectionSettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** This node's element runs its own loop over the inputs, not the process base's, so it has no Cache Result. */
	virtual bool SupportsResultCache() const override { return false; }

	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
	/** Own executor: its loop does not go through the process base, so the parallel path does not apply (yet: ParallelInputs.md Stage 2). */
	virtual bool SupportsParallelInputs() const override { return false; }

public:
	virtual bool RequiresSelection() const override { return true; }
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override
	{
		OutElementType = SeparationMode == EPCGDynMeshSeparationMode::Triangles
			? UE::Geometry::EGeometryElementType::Face : UE::Geometry::EGeometryElementType::Vertex;
		return true;
	}

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SeparateSelection"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
#endif

	/** Whether to split along the exact selected elements, or every vertex the selection touches (and, transitively, every triangle incident to those vertices). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshSeparationMode SeparationMode = EPCGDynMeshSeparationMode::Triangles;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	/** This node already has an output named Selected (the separated selected part), so it offers no Selected Selector. */
	virtual bool OffersSelectedOutput() const override { return false; }
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGSeparateSelectionElement : public FPCGUtilsDynMeshProcessBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
