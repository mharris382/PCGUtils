// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGFractureGeometryCollection.generated.h"

namespace PCGFractureGeometryCollectionConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/**
 * The one executor that runs any fracture operation.
 *
 * It contains no Voronoi-, plane-, slice- or cutter-specific behaviour: it validates and copies the
 * collection, resolves the target bones, and hands both to whatever Fracture operations are connected. New
 * fracture types are added as operations, never by editing this node.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection Apply Fracture Shatter Break GC"))
class PCGKITCHENFRACTURE_API UPCGFractureGeometryCollectionSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("FractureGC"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/**
	 * Keep the un-fractured shape of every bone that was cut, hidden inside the collection.
	 *
	 * Unreal's cutters do not delete the geometry they replace - they mark every one of its faces invisible
	 * and leave it on the bone, which is now a cluster. Nothing downstream can use it: the engine's own
	 * converter, Fracture Mode and every node in this module read pieces (rigid bones with geometry) and skip
	 * clusters. It is simply carried along, and a second fracture level stacks another hidden copy on top.
	 *
	 * Leave this off. Turn it on only if you specifically need the pre-fracture surface still present in the
	 * collection, and expect the vertex and face counts to grow with every fracture.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bKeepHiddenSourceGeometry = false;

	/**
	 * Reassign the material slot of every interior (fracture-generated) face after the operations run.
	 *
	 * Lives here rather than on each Fracture operation because it is a property of the result, not of any one
	 * fracture algorithm - Unreal's fracture entry points do not expose an internal material id at all.
	 * Note it retags every internal face, including ones produced by an earlier fracture in the same chain.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials", meta=(PCG_Overridable))
	bool bOverrideInternalMaterial = false;

	/** Index into the collection's material array. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Materials",
		meta=(PCG_Overridable, EditCondition="bOverrideInternalMaterial", ClampMin="0"))
	int32 InternalMaterialID = 0;

	/**
	 * Mark the faces this node cuts in a named PolyGroup layer of their own, so they can still be told apart after
	 * more fractures, pruning and conversions.
	 *
	 * The GC's interior flag is one flag for every cut ever made. A named layer remembers these cuts only: later
	 * fractures, GC | To DynMesh and GC | From DynMesh all keep it. Pick the faces with Select | PolyGroup, Group
	 * Layer Name set to this name and Group ID 2.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups", meta=(PCG_Overridable))
	bool bNameInteriorFaces = false;

	/**
	 * Name of the PolyGroup layer for the faces this node cuts (integer per face: 2 cut by this node, 1 already there,
	 * 0 cut later by a fracture that does not write this layer). Required while Name Interior Faces is on. If the GC
	 * already keeps this layer, these faces are added to the ones it marks.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|PolyGroups",
		meta=(PCG_Overridable, EditCondition="bNameInteriorFaces"))
	FName InteriorFacesLayerName = TEXT("InteriorFaces");

	/** Emit a reusable Selector containing every bone created by this fracture execution. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selections")
	bool bOutputResultSelector = false;

	virtual bool HasDynamicPins() const override { return true; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENFRACTURE_API FPCGFractureGeometryCollectionElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
