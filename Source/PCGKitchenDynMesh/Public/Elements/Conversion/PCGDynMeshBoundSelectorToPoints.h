// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsDynMeshIdentity.h"
#include "Elements/Creation/PCGDynMeshRealizeBuilders.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsBase.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshBoundSelectorToPoints.generated.h"

/**
 * DynMesh | Bound Selector To Points: what a bound Selector selects on the mesh it is bound to, as points. One point per
 * selected vertex, edge or triangle, whichever the Selector is about. Inserted by itself when a bound Selector is wired
 * onto a Point pin.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Conversion",
	meta=(Keywords="DynMesh Bound Selector Selection Convert Conversion To Point Points Vertices Edges Triangles Faces"))
class PCGKITCHENDYNMESH_API UPCGDynMeshBoundSelectorToPointsSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshBoundSelectorToPoints"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override
	{
		OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
		return true;
	}
	/** The mesh is in the target actor's space; the points are world space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	/**
	 * What gets a point. Auto takes the type the Selector is about: its own Selection Domain, else what its rule is
	 * defined on (triangles for By Normal, edges for By Face Angle), else triangles.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSelectorDomain PointPer = EPCGUtilsDynMeshSelectorDomain::Auto;

	/** A Selector bound to a Builder: where the Builder's origin sits when it is built for these points, as in DynMesh | To Points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Builders", meta=(PCG_Overridable))
	EPCGUtilsDynMeshBuilderSpace BuilderSpace = EPCGUtilsDynMeshBuilderSpace::ActorLocal;

	/** Point attribute, int32, optional: the vertex ID, written when the points are vertices. None writes nothing. Painter | By Vertex ID and Select | From Vertex IDs read it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName VertexIndexAttribute = TEXT("VertexIndex");

	/** Point attribute, int32, optional: the edge ID, written when the points are edges. None writes nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName EdgeIdAttribute = TEXT("EdgeId");

	/** Point attribute, int32, optional: the triangle ID, written when the points are triangles. None writes nothing. Select | From Triangle IDs reads it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName TriangleIdAttribute = TEXT("TriangleId");

	/** Copy the mesh's @Data attributes onto the points' @Data. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bCopyDataAttributes = true;

	/** Write the mesh's ID and operation count (see Identity) onto the points' @Data, so a later node knows which mesh they were read from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", meta=(PCG_Overridable))
	bool bWriteMeshID = true;

	/** The two @Data attributes the mesh identity is kept in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", AdvancedDisplay, meta=(PCG_Overridable, ShowOnlyInnerProperties, EditCondition="bWriteMeshID"))
	FPCGUtilsDynMeshIdentityNames Identity;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshBoundSelectorToPointsElement final : public IPCGElement
{
public:
	/** A Selector bound to a Builder builds it here, as DynMesh | To Points does. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
