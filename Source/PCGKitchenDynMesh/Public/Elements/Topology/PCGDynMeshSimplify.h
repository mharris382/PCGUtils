// Copyright Max Harris

#pragma once

#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGUtilsDynMeshProcessBase.h"
#include "Geometry/PCGUtilsDynMeshSimplifyParameters.h"

#include "Geometry/PCGUtilsDynMeshProperties.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGDynMeshSimplify.generated.h"

/**
 * Reduces triangles: Geometry Script's mesh simplification library and the modes of Blender's Decimate modifier, as one
 * selection-aware DynMesh process.
 *
 * The palette has two entries (2026-12-18): DynMesh | Simplify, and DynMesh | Decimate, which places this node set to
 * Ratio. The Simplify entry's SearchHints hold the words of every Geometry Script function the modes run.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Topology",
	meta=(Keywords="DynMesh mesh simplify decimate collapse ratio unsubdivide un-subdivide planar dissolve limited blender reduce triangles vertices selection selector apply"))
class PCGKITCHENDYNMESH_API UPCGDynMeshSimplifySettings : public UPCGUtilsDynMeshProcessBaseSettings
{
	GENERATED_BODY()


public:
	/** Adds, removes or reconnects mesh elements: the DynMesh operation count goes up by one. */
	virtual bool ChangesMeshTopology() const override { return true; }

public:
	UPCGDynMeshSimplifySettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshSimplify"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& PropertyChangedEvent) const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	/** Two palette entries, Simplify and Decimate (Mode Ratio). Every mode is on the placed node. */
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
#endif
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshSimplifyMode Mode = EPCGDynMeshSimplifyMode::Planar;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::TriangleCount", EditConditionHides))
	int32 TargetTriangleCount = 100;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="1",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::VertexCount", EditConditionHides))
	int32 TargetVertexCount = 100;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Tolerance", EditConditionHides))
	float GeometricTolerance = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, ClampMin="0.0",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::EdgeLength || Mode==EPCGDynMeshSimplifyMode::ClusterEdgeLength", EditConditionHides))
	double TargetEdgeLength = 10.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGDynMeshSimplifyMode::Planar", EditConditionHides, ShowOnlyInnerProperties))
	FGeometryScriptPlanarSimplifyOptions PlanarOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGDynMeshSimplifyMode::PolygroupTopology", EditConditionHides, ShowOnlyInnerProperties))
	FGeometryScriptPolygroupSimplifyOptions PolygroupOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGDynMeshSimplifyMode::PolygroupTopology", EditConditionHides))
	FGeometryScriptGroupLayer GroupLayer;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGDynMeshSimplifyMode::TriangleCount || Mode==EPCGDynMeshSimplifyMode::VertexCount || Mode==EPCGDynMeshSimplifyMode::Tolerance || Mode==EPCGDynMeshSimplifyMode::EdgeLength || Mode==EPCGDynMeshSimplifyMode::Ratio", EditConditionHides, ShowOnlyInnerProperties))
	FGeometryScriptSimplifyMeshOptions SimplifyOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGDynMeshSimplifyMode::ClusterEdgeLength", EditConditionHides, ShowOnlyInnerProperties))
	FGeometryScriptClusterSimplifyMeshOptions ClusterOptions;

	/**
	 * Fraction of the triangles to keep, 0 to 1. 1 keeps everything.
	 *
	 * @Data mode reads one number (Integer32, Integer64, Float or Double) between 0 and 1 per input from the input's
	 * @Data domain. The @Data. prefix is optional on DynMesh data. Required on every input when Mode is Ratio;
	 * the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Ratio", EditConditionHides))
	FPCGUtilsInputShorthandDouble01 Ratio;

	/**
	 * Steer Ratio with the vertex weight map named by Weight Map Name, like Blender's vertex group.
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Ratio; the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Ratio", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bUseWeightMap;

	/**
	 * Name of a vertex weight map (float, 0 to 1) that steers where Ratio removes detail. With a positive Weight
	 * Factor, higher weights keep more detail. Read only when Use Weight Map is on.
	 *
	 * @Data mode reads one Name or String per input from the input's @Data domain, naming a weight map on that
	 * input's mesh. Required on every input that uses a weight map; the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Ratio", EditConditionHides))
	FPCGUtilsInputShorthandName WeightMapName;

	/**
	 * How strongly the weight map steers Ratio. Negative inverts it (higher weights lose detail first). Read only
	 * when Use Weight Map is on.
	 *
	 * @Data mode reads one number (Integer32, Integer64, Float or Double) per input from the input's @Data domain.
	 * Required on every input that uses a weight map; the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Ratio", EditConditionHides))
	FPCGUtilsInputShorthandDouble WeightFactor;

	/**
	 * How many times to un-subdivide. Each pass roughly quarters the quads of a subdivided grid.
	 *
	 * @Data mode reads one integer (Integer32 or Integer64, not negative) per input from the input's @Data domain.
	 * Required on every input when Mode is Un-Subdivide; the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, UIMax="10",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::UnSubdivide", EditConditionHides))
	FPCGUtilsInputShorthandInteger32Abs Iterations;

	/**
	 * Faces whose normals differ by less than this merge into one. Degrees, 0 to 180.
	 *
	 * @Data mode reads one number (Integer32, Integer64, Float or Double) per input from the input's @Data domain,
	 * between 0 and 180. Required on every input when Mode is Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandDoubleAbs AngleLimit;

	/**
	 * Remove every vertex that sits on the outline between exactly two merged faces, whatever its angle. Gives cleaner
	 * results with a high Angle Limit.
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable,
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bAllBoundaries;

	/**
	 * Do not merge faces with different material IDs.
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Delimit", meta=(PCG_Overridable, DisplayName="Material",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bDelimitMaterial;

	/**
	 * Do not merge faces in different polygroups.
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Delimit", meta=(PCG_Overridable, DisplayName="Polygroup",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bDelimitPolygroup;

	/**
	 * Do not merge across UV seams in any UV layer (Blender's Seam and UV delimits).
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Delimit", meta=(PCG_Overridable, DisplayName="UV Seams",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bDelimitUVSeams;

	/**
	 * Do not merge across hard-normal edges (Blender's Sharp delimit).
	 *
	 * @Data mode reads one Boolean per input from the input's @Data domain. Required on every input when Mode is
	 * Planar (Angle Limit); the constant is never used as a fallback.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Delimit", meta=(PCG_Overridable, DisplayName="Normal Seams",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::PlanarAngle", EditConditionHides))
	FPCGUtilsInputShorthandBoolean bDelimitNormalSeams;

	/** Mesh properties written to @Data after this node runs, as DynMesh | Properties writes them. All off by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Mesh Stats", meta=(ShowOnlyInnerProperties))
	FPCGUtilsDynMeshFreeProperties OutputProperties;

	virtual const FPCGUtilsDynMeshFreeProperties* GetInlineFreeProperties() const override { return &OutputProperties; }

	virtual TSharedPtr<const FPCGUtilsDynMeshProcessOperation> CreateProcessOperation(FPCGContext*) const override;
	virtual bool GetRequiredSelectionDomain(UE::Geometry::EGeometryElementType& OutElementType) const override;
	/** A Builder carries no @Data until realized, so settings of the current Mode read from @Data only run on realized meshes. */
	virtual bool SupportsDeferredBuilderProcessing() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSimplifyOperation final : public FPCGUtilsDynMeshProcessOperation
{
public:
	EPCGDynMeshSimplifyMode Mode = EPCGDynMeshSimplifyMode::Planar;
	FGeometryScriptPlanarSimplifyOptions PlanarOptions;
	FGeometryScriptPolygroupSimplifyOptions PolygroupOptions;
	FGeometryScriptGroupLayer GroupLayer;
	int32 TargetTriangleCount = 100;
	int32 TargetVertexCount = 100;
	float GeometricTolerance = 1.0f;
	double TargetEdgeLength = 10.0;
	FGeometryScriptSimplifyMeshOptions SimplifyOptions;
	FGeometryScriptClusterSimplifyMeshOptions ClusterOptions;

	/** Runs the Decimate modes (Ratio, Un-Subdivide, Planar (Angle Limit)). Null in the others. */
	TSharedPtr<const FPCGUtilsDynMeshProcessOperation> Decimate;

	FPCGDynMeshSimplifyParameters ToParameters() const;

	virtual bool Execute(const FPCGUtilsDynMeshProcessInvocation& Invocation,
		FPCGUtilsDynMeshProcessOutcome& OutOutcome) const override;
};

class PCGKITCHENDYNMESH_API FPCGDynMeshSimplifyElement final : public FPCGUtilsDynMeshProcessBaseElement
{
};
