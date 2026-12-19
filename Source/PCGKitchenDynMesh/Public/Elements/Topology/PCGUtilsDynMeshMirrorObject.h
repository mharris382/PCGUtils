// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "PCGPin.h"

class UPCGDynamicMeshData;
class UPCGUtilsDynMeshBuilderFactoryData;
struct FPCGContext;

namespace PCGDynMeshMirrorConstants
{
	/** The optional pin of DynMesh | Mirror and Modifier | Mirror: the object to mirror about. */
	inline const FName MirrorObjectPin = TEXT("Mirror Object");
}

/**
 * What a Mirror Object pin held, captured by value while the node ran (2026-12-18: the one place the pin is declared,
 * checked and read; DynMesh | Mirror and Modifier | Mirror both use it). A point gives its transform and local bounds,
 * a DynMesh its vertex positions, a Builder its realised vertex positions and its own placed frame.
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshMirrorObject
{
	/** None: nothing connected, the mesh is mirrored about itself. */
	enum class EReferenceKind : uint8 { None, Mesh, Point, Builder };
	EReferenceKind ReferenceKind = EReferenceKind::None;
	/**
	 * Mesh reference: its vertex positions (DynMesh data coordinates, the same space as the mirrored mesh). Builder
	 * reference: the Builder realised as authored, for inputs that are not Builders (a Builder input realises it for its
	 * own seed instead, see FPCGUtilsDynMeshProcessInvocation::ReferenceMeshData); null when every input is a Builder.
	 */
	TSharedPtr<const TArray<FVector>> ReferenceVertices;
	/** Builder reference realised as authored: its placed Builder frame, when it reports one. */
	bool bHasReferenceFrame = false;
	FTransform ReferenceFrame = FTransform::Identity;
	/** Point reference: the point's world transform and its local bounds. */
	FTransform ReferencePointTransform = FTransform::Identity;
	FBox ReferencePointBounds = FBox(FVector::ZeroVector, FVector::ZeroVector);

	/** The pin: optional, one connection, one data; a DynMesh, point data or a Builder. */
	static FPCGPinProperties MakePin(const FText& Tooltip);

	/**
	 * Checks the pin against the node's main inputs. Each failed rule gives its own message in OutError, starting with
	 * NodeTitle; the caller adds what it then did (left the input unchanged, ignored the pin). True with nothing
	 * connected. bBuilderInputsNeedBuilder: a Builder main input requires a Builder on the pin.
	 */
	static bool Validate(FPCGContext* InContext, FName MainInputPin, const FText& NodeTitle, bool bBuilderInputsNeedBuilder, FText& OutError);

	/** The Builder on the pin, for a deferred Builder chain to realise per seed; null when the pin holds anything else. */
	static const UPCGUtilsDynMeshBuilderFactoryData* GetDeferredBuilder(FPCGContext* InContext);

	/**
	 * Reads the pin into this struct; call after Validate succeeded. A Builder is realised once, as authored in the actor's
	 * local space, when any main input is not a Builder (such an input has no seed to realise it for).
	 * RealizeNodeName names the node in the Builder's own messages.
	 */
	void Capture(FPCGContext* InContext, FName MainInputPin, const FText& RealizeNodeName);

	/** A frame at the centre of ReferenceVertices with unturned axes; identity when there are none. */
	FTransform GetVerticesCentreFrame() const;

	/** Data's vertex positions; empty for null data. */
	static TArray<FVector> MeshPositions(const UPCGDynamicMeshData* Data);
};
