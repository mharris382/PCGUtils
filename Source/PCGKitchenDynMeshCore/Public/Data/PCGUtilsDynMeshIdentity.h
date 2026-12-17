// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsDynMeshIdentity.generated.h"

class UPCGData;
class UPCGDynamicMeshData;

/**
 * Which @Data attributes carry a DynMesh's identity. One struct so every node that writes or reads the identity
 * exposes the same two names.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESHCORE_API FPCGUtilsDynMeshIdentityNames
{
	GENERATED_BODY()

	/**
	 * @Data attribute, int64: the mesh's ID. It stays the same through every node the mesh passes, so data made from
	 * a mesh earlier in the graph (points from DynMesh | To Points, say) can be matched to that mesh later. Written by
	 * every DynMesh process node unless Write Mesh ID is off; read by nodes that pair other data with a mesh (the
	 * Groups pin of DynMesh | Merge). A mesh without the attribute counts as having its data's own unique ID.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", meta=(PCG_Overridable))
	FName MeshIDAttributeName = TEXT("DynMeshID");

	/**
	 * @Data attribute, int32: how many topology-changing nodes the mesh has been through (nodes that add, remove or
	 * reconnect vertices and triangles; moving vertices or editing UVs does not count). Vertex and triangle IDs read
	 * off a mesh are only good for a mesh with the same count. A mesh without the attribute counts as 0.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Advanced", meta=(PCG_Overridable))
	FName OperationCountAttributeName = TEXT("DynMeshOpCount");
};

/**
 * A DynMesh's identity: an ID that survives processing, and a count of topology changes.
 *
 * Why: several pieces of PCG data can refer to one mesh (selection groups as point data, one data per group), and
 * with more than one mesh on a pin something has to say which mesh each belongs to. The ID has to exist on the mesh
 * before the graph branches, which is why the rule below never needs a node to have "assigned" it first.
 *
 * The rule: a mesh's ID is its @Data ID attribute when it has one, otherwise the UID of its PCG data object. A process
 * node stamps its output with its input's ID (so the output of Extrude still answers to the ID its input had), and a
 * conversion node (To Points) stamps what it makes with the ID of the mesh it read.
 */
namespace PCGUtilsDynMeshIdentity
{
	/** The ID attribute's value when Data has one (int64), otherwise Data's UID. */
	PCGKITCHENDYNMESHCORE_API int64 GetMeshID(const UPCGData& Data, FName MeshIDAttributeName);

	/** True and the value when Data has the ID attribute. Use for data that refers to a mesh (it has no fallback). */
	PCGKITCHENDYNMESHCORE_API bool FindMeshID(const UPCGData& Data, FName MeshIDAttributeName, int64& OutMeshID);

	/** The operation count attribute's value (int32), or 0 without one. */
	PCGKITCHENDYNMESHCORE_API int32 GetOperationCount(const UPCGData& Data, FName OperationCountAttributeName);

	/**
	 * Writes Source's identity onto Target's @Data: its ID, and its operation count plus one when bTopologyChanged.
	 * Target may be the processed mesh or anything made from the mesh. A None name skips that attribute.
	 */
	PCGKITCHENDYNMESHCORE_API void Stamp(UPCGData& Target, const UPCGData& Source, const FPCGUtilsDynMeshIdentityNames& Names,
		bool bTopologyChanged);

	/**
	 * Makes Target's two identity attributes exactly what Source's are: copied where Source has them, removed where it
	 * does not. For a Target whose @Data came from somewhere other than Source (a result reused from an earlier run),
	 * so it never answers to an ID from that earlier run. A None name skips that attribute.
	 */
	PCGKITCHENDYNMESHCORE_API void CopyFrom(UPCGData& Target, const UPCGData& Source, const FPCGUtilsDynMeshIdentityNames& Names);
}
