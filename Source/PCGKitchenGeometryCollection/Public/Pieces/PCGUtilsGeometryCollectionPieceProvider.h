// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Pieces/PCGUtilsDynMeshPieceProvider.h"

/**
 * Hands a Geometry Collection's pieces to mesh nodes (see Pieces/PCGUtilsDynMeshPieceProvider.h in PCGUtilsDynMeshCore
 * and Docs/PCGUtilsDynMesh/PieceInputs.md). Registered by this module at startup.
 *
 * A piece's working mesh is the cached piece view, welded (the collection stores a hard corner as separate vertices,
 * and an unwelded piece would tear open there when its vertices move), in collection space (the bone's global
 * transform applied), so world and actor-local settings mean what they mean on GC | To DynMesh's output.
 *
 * Its @Data holds the collection's @Data attributes and then the bone's own Bones attributes, so a setting that reads
 * `@Data.Name` on a mesh reads this piece's value of Name. Where both domains have the name, the bone's value is the
 * one used, and Open warns naming the attribute.
 *
 * Giving a piece back accepts moved vertices only: the triangles must be the ones handed out (so the piece cannot
 * have gained an open edge), and every position must be finite. Positions go back to every collection vertex of the
 * welded corner, in bone space; normals are recomputed per collection vertex, which keeps the hard corners; tangents
 * are re-squared against the new normals. Publish makes one revision of the same lineage: bone ids, hierarchy,
 * transforms and attributes are kept.
 */
class PCGKITCHENGEOMETRYCOLLECTION_API FPCGUtilsGeometryCollectionPieceProvider final : public IPCGUtilsDynMeshPieceProvider
{
public:
	virtual FPCGDataTypeIdentifier GetDataTypes() const override;
	virtual FPCGDataTypeIdentifier GetPieceSelectorTypes() const override;
	virtual bool HandlesData(const UPCGData* Data) const override;
	virtual bool IsPieceSelector(const UPCGData* Data) const override;
	virtual TSharedPtr<IPCGUtilsDynMeshPieceSession> Open(FPCGContext* Context, const UPCGData* Input,
		TConstArrayView<const UPCGData*> PieceSelectors, int32 InputIndex) const override;
};
