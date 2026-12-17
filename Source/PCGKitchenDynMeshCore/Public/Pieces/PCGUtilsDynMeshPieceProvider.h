// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/Registry/PCGDataTypeIdentifier.h"

class UPCGData;
class UPCGDynamicMeshData;
struct FPCGContext;

/**
 * Mesh nodes on data that is made of mesh pieces (a Geometry Collection's pieces).
 *
 * A provider is registered by the module that owns such a data type. A mesh node that opts in
 * (UPCGUtilsDynMeshProcessBaseSettings::AcceptsPieceInputs) then takes that data on its main pin: the process base
 * opens a session, takes each chosen piece as an ordinary DynMesh, runs its operation on it, gives it back, and
 * publishes one result of the same kind as the input. The process base sees only these interfaces, so
 * PCGUtilsDynMesh never depends on the module that owns the data.
 *
 * What a piece mesh is:
 *  - a closed working mesh in the input data's own local space (the space a DynMesh made from the same data would
 *    use), so a node's space settings mean what they mean on a mesh;
 *  - welded, so moving a vertex cannot open a seam inside the piece;
 *  - carrying, in its @Data domain, the values a setting reads for this piece (see the provider's own notes for
 *    where they come from).
 *
 * The rule every provider enforces when a piece is given back: the piece may not be left with more open edges than
 * it had. A failure names the piece.
 */
struct FPCGUtilsDynMeshPiece
{
	/** The piece as mesh data the operation may change in place. Null when Take failed. */
	UPCGDynamicMeshData* MeshData = nullptr;
	/** Names the piece in messages: "bone 12". */
	FText Label;
};

/** One input's pieces, from Open to Publish. */
class PCGKITCHENDYNMESHCORE_API IPCGUtilsDynMeshPieceSession
{
public:
	virtual ~IPCGUtilsDynMeshPieceSession() = default;

	/** How many pieces the operation runs on (those the piece selectors chose; every piece without any). */
	virtual int32 Num() const = 0;

	/** Makes piece Index's working mesh. Any thread; different indices may be taken at the same time. False: logged. */
	virtual bool Take(FPCGContext* Context, int32 Index, FPCGUtilsDynMeshPiece& OutPiece) = 0;

	/**
	 * Takes piece Index back after the operation ran on it. Any thread; different indices may be given back at the same
	 * time. False with OutError naming the piece and the failed rule; the piece then keeps its input geometry.
	 */
	virtual bool GiveBack(FPCGContext* Context, int32 Index, const FPCGUtilsDynMeshPiece& Piece, FText& OutError) = 0;

	/**
	 * The result for this input: the input, with the pieces given back so far changed. Called once, on the executing
	 * thread, after every GiveBack. Returns the input itself when nothing was changed. Null: logged.
	 */
	virtual const UPCGData* Publish(FPCGContext* Context) = 0;
};

/** Registered once per data type made of mesh pieces. Stateless; called from any thread. */
class PCGKITCHENDYNMESHCORE_API IPCGUtilsDynMeshPieceProvider
{
public:
	virtual ~IPCGUtilsDynMeshPieceProvider() = default;

	/** The data type whose pieces this hands out; added to an opted-in node's main input and output pins. */
	virtual FPCGDataTypeIdentifier GetDataTypes() const = 0;

	/** The selector type that chooses pieces of that data; added to an opted-in node's Selector pin. */
	virtual FPCGDataTypeIdentifier GetPieceSelectorTypes() const = 0;

	virtual bool HandlesData(const UPCGData* Data) const = 0;
	virtual bool IsPieceSelector(const UPCGData* Data) const = 0;

	/**
	 * Opens Input. PieceSelectors are the data on the node's Selector pin for which IsPieceSelector is true (their
	 * union chooses the pieces; none means every piece). InputIndex is the input's place on the pin, for messages.
	 * Null: the input is skipped, and the reason has been logged.
	 */
	virtual TSharedPtr<IPCGUtilsDynMeshPieceSession> Open(FPCGContext* Context, const UPCGData* Input,
		TConstArrayView<const UPCGData*> PieceSelectors, int32 InputIndex) const = 0;
};

namespace PCGUtilsDynMeshPieceProviders
{
	/** Registers a provider for the life of its module. The pointer must stay valid until Unregister. */
	PCGKITCHENDYNMESHCORE_API void Register(const IPCGUtilsDynMeshPieceProvider* Provider);
	PCGKITCHENDYNMESHCORE_API void Unregister(const IPCGUtilsDynMeshPieceProvider* Provider);

	/** The provider whose data type Data is, or null. */
	PCGKITCHENDYNMESHCORE_API const IPCGUtilsDynMeshPieceProvider* FindForData(const UPCGData* Data);
	/** The provider whose piece selector Data is, or null. */
	PCGKITCHENDYNMESHCORE_API const IPCGUtilsDynMeshPieceProvider* FindForSelector(const UPCGData* Data);

	/** Adds every registered provider's data types to InOutTypes. False when there are no providers. */
	PCGKITCHENDYNMESHCORE_API bool AddDataTypes(FPCGDataTypeIdentifier& InOutTypes);
	/** Adds every registered provider's piece selector types to InOutTypes. False when there are no providers. */
	PCGKITCHENDYNMESHCORE_API bool AddPieceSelectorTypes(FPCGDataTypeIdentifier& InOutTypes);
}
