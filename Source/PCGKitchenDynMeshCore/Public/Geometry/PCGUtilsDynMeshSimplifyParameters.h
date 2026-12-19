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
	ClusterEdgeLength UMETA(DisplayName="Cluster Edge Length"),
	Ratio UMETA(DisplayName="Ratio (Collapse)", ToolTip="Edge collapse to a fraction of the triangles, keeping the overall shape."),
	UnSubdivide UMETA(DisplayName="Un-Subdivide", ToolTip="Reverses grid subdivision: each pass merges every 2x2 block of quads into one quad."),
	PlanarAngle UMETA(DisplayName="Planar (Angle Limit)", ToolTip="Merges faces that are flat within an angle limit, with borders to keep (materials, PolyGroups, UV and normal seams), then retriangulates them.")
};

/**
 * One Geometry Script simplification, as a value. Used outside a PCG graph by brush components that simplify
 * their mesh once and cache it; the DynMesh | Simplify node runs the same code through ApplySimplify().
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FPCGDynMeshSimplifyParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Simplify", meta=(InvalidEnumValues="Ratio,UnSubdivide,PlanarAngle"))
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
	 * SelectedTriangles limits the change to those triangles, and no hole opens along their border. Target counts then
	 * count the selected triangles, or their vertices. The modes above work in place with every vertex of an unselected
	 * triangle pinned. Polygroup Topology and Cluster Edge Length rebuild the mesh they are given, so the selection is
	 * cut out, rebuilt with its border vertices kept, and joined back edge by edge. Cluster Edge Length also keeps any
	 * open edges of the mesh itself that the selection touches.
	 *
	 * Returns false, with Mesh unchanged, when a rebuilt selection did not fit its border, and for the Decimate modes
	 * (Ratio, Un-Subdivide, Planar (Angle Limit)), which only the DynMesh | Simplify node runs.
	 */
	PCGKITCHENDYNMESHCORE_API bool ApplySimplify(UDynamicMesh* Mesh, const FPCGDynMeshSimplifyParameters& Parameters,
		bool bSuppressAutoCompact = false, const TSet<int32>* SelectedTriangles = nullptr);

	PCGKITCHENDYNMESHCORE_API FText ModeText(EPCGDynMeshSimplifyMode Mode);
}
