// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "PCGManagedResource.h"
#include "UDynamicMesh.h"

#include "PCGUtilsPackedDynMesh.generated.h"

class UMaterialInterface;
class UPCGBasePointData;
class UPCGData;
struct FPCGContext;

/**
 * A mesh a point refers to: a plain UDynamicMesh to anything that only knows that class, plus the materials its
 * material IDs index, which UDynamicMesh has no place for. Treat it as read-only: points with equal geometry share one.
 */
UCLASS(Transient)
class PCGKITCHENDYNMESHCORE_API UPCGUtilsPackedDynMesh : public UDynamicMesh
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> Materials;
};

/**
 * Keeps the packed meshes of one Pack node alive for as long as the PCG component keeps that generation: until the next
 * generate (unless packed again) or a cleanup. Nothing is saved; after loading a level the list is empty.
 */
UCLASS()
class PCGKITCHENDYNMESHCORE_API UPCGUtilsPackedDynMeshResource : public UPCGManagedResource
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient, DuplicateTransient)
	TArray<TObjectPtr<UPCGUtilsPackedDynMesh>> Meshes;
};

/**
 * Meshes inside points.
 *
 * PCG metadata has no object reference, only a Soft Object Path, and a path keeps nothing alive. Store therefore copies
 * each mesh into an object of its own, owned by the PCG component, and hands back its path. The object is named after
 * its content, so the same mesh gets the same path in every generation and nodes after it can reuse their cached results.
 *
 * Neither PCGEx nor Box3D is involved: any library that resolves the path gets a UDynamicMesh whose vertices are
 * relative to the point that carries it.
 */
namespace PCGUtilsPackedDynMesh
{
	/** Default name of the point attribute (Soft Object Path) the Pack nodes write and Unpack reads. */
	inline const FName DefaultMeshAttribute = TEXT("PackedMesh");

	struct FItem
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		TArray<TObjectPtr<UMaterialInterface>> Materials;
	};

	/**
	 * Stores the meshes and returns one path per item. Main thread only. The calling node must not be cacheable: a
	 * generation that skips it would drop the meshes.
	 *
	 * @param InCarrier  The point data that will hold the paths. Only used when the graph runs without a component (a
	 *                   test): the meshes then live as long as this object.
	 */
	PCGKITCHENDYNMESHCORE_API TArray<FSoftObjectPath> Store(FPCGContext* InContext, const UPCGData* InCarrier, TArray<FItem>&& InItems);

	/**
	 * Writes the paths to a new elements attribute, one per point. Every point must have its metadata entry set or
	 * invalid already. False when the points have an attribute of that name, or the name is invalid.
	 */
	PCGKITCHENDYNMESHCORE_API bool WritePaths(UPCGBasePointData& InOutPoints, FName InAttributeName, TConstArrayView<FSoftObjectPath> InPaths);
}
