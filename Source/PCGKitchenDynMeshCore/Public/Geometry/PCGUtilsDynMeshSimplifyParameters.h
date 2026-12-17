// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "GeometryScript/MeshSimplifyFunctions.h"

#include "PCGUtilsDynMeshSimplifyParameters.generated.h"

class UDynamicMesh;

UENUM(BlueprintType)
enum class EPCGDynMeshSimplifyMode : uint8
{
	Planar,
	PolygroupTopology UMETA(DisplayName="Polygroup Topology"),
	TriangleCount UMETA(DisplayName="Triangle Count"),
	VertexCount UMETA(DisplayName="Vertex Count"),
	Tolerance,
	EdgeLength UMETA(DisplayName="Edge Length"),
	ClusterEdgeLength UMETA(DisplayName="Cluster Edge Length")
};

/**
 * One Geometry Script simplification, as a value. Used outside a PCG graph by brush components that simplify
 * their mesh once and cache it; the DynMesh | Simplify node runs the same code through ApplySimplify().
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FPCGDynMeshSimplifyParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify")
	EPCGDynMeshSimplifyMode Mode = EPCGDynMeshSimplifyMode::TriangleCount;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify",
		meta=(EditCondition="Mode==EPCGDynMeshSimplifyMode::Planar", EditConditionHides))
	FGeometryScriptPlanarSimplifyOptions PlanarOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify",
		meta=(EditCondition="Mode==EPCGDynMeshSimplifyMode::PolygroupTopology", EditConditionHides))
	FGeometryScriptPolygroupSimplifyOptions PolygroupOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify",
		meta=(EditCondition="Mode==EPCGDynMeshSimplifyMode::PolygroupTopology", EditConditionHides))
	FGeometryScriptGroupLayer GroupLayer;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify", meta=(ClampMin="1",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::TriangleCount", EditConditionHides))
	int32 TargetTriangleCount = 500;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify", meta=(ClampMin="1",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::VertexCount", EditConditionHides))
	int32 TargetVertexCount = 250;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify", meta=(ClampMin="0.0",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::Tolerance", EditConditionHides))
	float GeometricTolerance = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify", meta=(ClampMin="0.0",
		EditCondition="Mode==EPCGDynMeshSimplifyMode::EdgeLength || Mode==EPCGDynMeshSimplifyMode::ClusterEdgeLength", EditConditionHides))
	double TargetEdgeLength = 10.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify",
		meta=(EditCondition="Mode==EPCGDynMeshSimplifyMode::TriangleCount || Mode==EPCGDynMeshSimplifyMode::VertexCount || Mode==EPCGDynMeshSimplifyMode::Tolerance || Mode==EPCGDynMeshSimplifyMode::EdgeLength", EditConditionHides))
	FGeometryScriptSimplifyMeshOptions SimplifyOptions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify",
		meta=(EditCondition="Mode==EPCGDynMeshSimplifyMode::ClusterEdgeLength", EditConditionHides))
	FGeometryScriptClusterSimplifyMeshOptions ClusterOptions;

	/** True when the selected mode's options ask Geometry Script to compact the mesh afterwards. */
	bool WantsAutoCompact() const;
};

namespace PCGUtilsDynMeshSimplify
{
	/**
	 * Runs the simplification on Mesh. bSuppressAutoCompact turns off each mode's own compaction, for callers that
	 * still need the pre-simplify element IDs (region restoration) and compact afterwards themselves.
	 *
	 * Planar, Triangle Count, Vertex Count, Tolerance and Edge Length run the engine's simplifier from here rather
	 * than through Geometry Script, for two reasons. Geometry Script leaves the simplifier's Mesh/Group/Material
	 * BoundaryConstraint members uninitialised and the simplifier reads them after each collapse, so the same input
	 * could give a different mesh on each run. And it cannot hold a selection's border still.
	 *
	 * SelectedTriangles (only for modes where SupportsSelectedTriangles is true) limits the change to those triangles,
	 * in place: every vertex of an unselected triangle is pinned, so nothing outside the selection changes and no
	 * hole can open along its border. Target counts then count the selected triangles, or their vertices.
	 */
	PCGKITCHENDYNMESHCORE_API void ApplySimplify(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters,
		bool bSuppressAutoCompact = false, const TSet<int32>* SelectedTriangles = nullptr);

	/** False for Polygroup Topology and Cluster Edge Length, which only run on a whole mesh. */
	PCGKITCHENDYNMESHCORE_API bool SupportsSelectedTriangles(EPCGDynMeshSimplifyMode Mode);

	PCGKITCHENDYNMESHCORE_API FText ModeText(EPCGDynMeshSimplifyMode Mode);
}
