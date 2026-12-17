#pragma once

#include "CoreMinimal.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selections/GeometrySelection.h"

#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGDynamicMeshSelectionBase.generated.h"

class UPCGDynamicMeshData;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Whole-mesh or incoming-selection evaluation domain shared by all materialized selection nodes. Incoming
 * selections are converted lazily with GeometryScript's inclusive domain rules by the Process* method used by
 * the node, so expensive predicates only run on converted candidates.
 */
class PCGKITCHENDYNMESH_API FPCGDynamicMeshSelectionCandidates
{
public:
	FPCGDynamicMeshSelectionCandidates(const UE::Geometry::FDynamicMesh3& InMesh,
		const UE::Geometry::FGeometrySelection* InSelection);

	bool IsRestricted() const { return bHasIncomingSelection; }

	void ProcessVertices(TFunctionRef<void(int32)> Function) const;
	void ProcessEdges(TFunctionRef<void(int32)> Function) const;
	void ProcessTriangles(TFunctionRef<void(int32)> Function) const;

	/** Materializes the candidate set in a Triangle-topology element domain for defensive result clamping. */
	bool BuildSelection(UE::Geometry::EGeometryElementType ElementType,
		UE::Geometry::FGeometrySelection& OutSelection) const;

private:
	const UE::Geometry::FDynamicMesh3& Mesh;
	FGeometryScriptMeshSelection ScriptSelection;
	bool bHasIncomingSelection = false;
};

namespace PCGDynamicMeshSelectionConstants
{
	inline const FName MeshInputPin = TEXT("Mesh");
	inline const FName SelectionOutputPin = TEXT("Selection");
}

/** Common pin contract for nodes that author a selection from a PCG Dynamic Mesh or narrow an existing selection. */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynamicMeshSelectionBaseSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshSelection);
	}
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
};

/** Executes the common mesh validation and selection-data creation path. */
class PCGKITCHENDYNMESH_API FPCGDynamicMeshSelectionBaseElement : public IPCGDynamicMeshBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;

	/**
	 * Called, in input order, for a Builder on the Mesh pin instead of CreateSelection. Only a node whose Mesh pin
	 * accepts Builders (Realize Selection) receives one; the default reports that the node cannot take it.
	 */
	virtual void ExecuteBuilderInput(FPCGContext* Context, const FPCGTaggedData& Input) const;

	virtual bool CreateSelection(const UPCGDynamicMeshData* MeshData,
		const UE::Geometry::FDynamicMesh3& Mesh, const FPCGDynamicMeshSelectionCandidates& Candidates,
		FPCGContext* Context,
		UE::Geometry::FGeometrySelection& OutSelection) const = 0;
};
