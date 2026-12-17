// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Factories/PCGUtilsDynMeshFactoryData.h"

#include "PCGUtilsDynMeshVertexValueFactory.generated.h"

class UPCGDynamicMeshData;
struct FPCGContext;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Pin type of anything that can give a DynMesh process one float per vertex without writing it to the mesh. Today
 * that is every Painter (the Painter data type derives from this one); the type exists so PCGUtilsDynMesh can
 * declare and read such a pin without depending on the PCGUtilsPainter module. A pin of this type accepts Painter
 * output, and keeps the Painter pin colour and icons.
 */
USTRUCT(meta=(PCG_DataTypeDisplayName="DynMesh Vertex Value"))
struct FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo : public FPCGUtilsDynMeshFactoryDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENDYNMESH_API);
	// Other plugins register conversions into vertex value pins (PCGEx noise -> PainterEx | Noise, in PCGUtilsPCGExInterop).
	PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(PCGKITCHENDYNMESH_API);
};

/** Everything a vertex value source is bound to for one mesh. The mesh must stay alive and unmodified until the evaluator is destroyed. */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshVertexValueContext
{
	/** Logging and allocation. May be null in tests. */
	FPCGContext* Context = nullptr;
	/** Graph data view of Mesh, for sources that read @Data attributes or reuse Geometry Script utilities. May be null. */
	const UPCGDynamicMeshData* MeshData = nullptr;
	/** The mesh whose vertices are evaluated. Required. */
	const UE::Geometry::FDynamicMesh3* Mesh = nullptr;
	/** Mesh-local to world, for sources that work in world space. */
	FTransform LocalToWorld = FTransform::Identity;
	/** Ordinal and count of the meshes on the node's input, for sources paired with per-mesh datasets. */
	int32 DataSetIndex = 0;
	int32 DataSetCount = 1;
};

/** Which value a colour result is reduced to. Scalar results ignore it. Matches EPCGUtilsDynMeshVertexScaleChannel. */
enum class EPCGUtilsDynMeshVertexValueChannel : uint8
{
	Red = 0,
	Green = 1,
	Blue = 2,
	Alpha = 3
};

/**
 * Runtime side of a vertex value source, bound to one mesh.
 *
 * Lifecycle: create one per mesh (CreateVertexValueEvaluator), call Prepare once with that mesh, then Evaluate any
 * number of batches. Evaluate is const and safe to call from several threads after Prepare returned true. Different
 * evaluators may run on different meshes at the same time (one per process input, inside the parallel executor).
 */
class PCGKITCHENDYNMESH_API IPCGUtilsDynMeshVertexValueEvaluator
{
public:
	virtual ~IPCGUtilsDynMeshVertexValueEvaluator() = default;

	/** Binds the source to InContext's mesh. Returns false after logging on the graph when the source cannot run on it. The evaluator may keep a pointer to InContext. */
	virtual bool Prepare(const FPCGUtilsDynMeshVertexValueContext& InContext) = 0;

	/**
	 * Fills OutValues[i] with the value at VertexIDs[i] and OutHasValue[i] with whether there is one (a colour result
	 * without Channel, or a vertex the source cannot reach, has none). Both views have VertexIDs.Num() entries.
	 */
	virtual void Evaluate(TConstArrayView<int32> VertexIDs, EPCGUtilsDynMeshVertexValueChannel Channel,
		TArrayView<float> OutValues, TArrayView<bool> OutHasValue) const = 0;
};

/**
 * Abstract base of the data that can drive a per-vertex amount (Painters today). PCGUtilsDynMesh only sees this
 * class; the implementing module overrides CreateVertexValueEvaluator.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshVertexValueFactoryData : public UPCGUtilsDynMeshFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo)

	/** A new, unprepared evaluator. Safe to call from any thread. Null when this data cannot produce per-vertex values. */
	virtual TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator> CreateVertexValueEvaluator(FPCGContext* InContext) const { return nullptr; }
};
