// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsGeometryCollectionRevisionPublisher.h"
#include "Dataflow/DataflowSelection.h"
#include "Factories/PCGUtilsFractureBoneAttributes.h"
#include "Factories/PCGUtilsGeometryCollectionFactoryData.h"

#include "PCGUtilsFractureFactory.generated.h"

class FGeometryCollection;

namespace PCGUtilsFractureFactoryConstants
{
	/** User-facing pin label. `Factory` is implementation vocabulary and never reaches a graph surface. */
	inline const FName OutputPin = TEXT("Fracture");

	/** Multi-connection input pin on the executor. */
	inline const FName FracturesInputPin = TEXT("Fracture");
}

USTRUCT(meta=(PCG_DataTypeDisplayName="Fracture"))
struct FPCGUtilsFractureFactoryDataTypeInfo : public FPCGUtilsGeometryCollectionFactoryDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENFRACTURE_API);
};

/** One Voronoi diagram a cut uses. */
struct FPCGUtilsFractureDiagram
{
	/** The bone it cuts, or INDEX_NONE when one diagram cuts every target. */
	int32 CutBone = INDEX_NONE;
	/** In the collection's space. */
	TArray<FVector> Sites;
	/** One random seed per site. */
	TArray<int32> Seeds;
};

/** What an operation says about its cut before it runs, while the bones it will cut are still whole. */
struct FPCGUtilsFractureCutRecord
{
	/** The collection's bounds, which is what scattered cutters and an unplaced radial pattern are placed in. */
	FBox BoundsBefore = FBox(ForceInit);
	/** Empty for an operation that is not a Voronoi cut. */
	TArray<FPCGUtilsFractureDiagram> Diagrams;
};

/** The values of each wanted attribute, one per new bone. A Boolean is 0 or 1; unset means it does not apply to that bone. */
using FPCGUtilsFractureBoneValues = TMap<EPCGUtilsFractureBoneAttribute, TArray<TOptional<double>>>;

/**
 * Describes HOW a Geometry Collection should be fractured, with no opinion about WHICH bones - the target
 * selection is resolved by the executor and handed in. That split is what lets one generic executor run
 * Voronoi, Plane, Slice, Brick or Mesh Cutter without knowing anything about any of them.
 *
 * Every FFractureEngineFracturing entry point already has this exact shape (collection + transform selection +
 * parameters), so future factories are thin wrappers rather than ports.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture")
class PCGKITCHENFRACTURE_API UPCGUtilsFractureFactoryData : public UPCGUtilsGeometryCollectionFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsFractureFactoryDataTypeInfo)

	/**
	 * Performs one fracture operation in place.
	 *
	 * @param InOutCollection  A private deep copy owned by the executor. Mutate freely.
	 * @param InTargetBones    Already resolved against InOutCollection, and guaranteed to be correctly sized.
	 * @param InContext        The *executor's* context - for allocation and logging only. Never call
	 *                         GetInputSettings through it: those settings belong to the executor's node, not to
	 *                         the node that authored this factory. Capture what you need at authoring time.
	 * @param OutMutation      What the operation changed, so the publisher knows what to renormalise and a
	 *                         derived cache knows what it may keep. Only read when the call succeeds.
	 *                         Under-reporting is a correctness bug; when unsure use
	 *                         FPCGUtilsGeometryCollectionMutationResult::Everything().
	 * @return false if the operation failed (implementations log their own errors).
	 */
	virtual bool Fracture(
		FGeometryCollection& InOutCollection,
		const FDataflowTransformSelection& InTargetBones,
		FPCGContext* InContext,
		FPCGUtilsGeometryCollectionMutationResult& OutMutation) const
		PURE_VIRTUAL(UPCGUtilsFractureFactoryData::Fracture, return false;);

	/** The Bones attributes to write about the pieces this operation makes. Set by the authoring node's base class. */
	UPROPERTY()
	TArray<FPCGUtilsFractureBoneAttributeRequest> BoneAttributes;

	/**
	 * True when Fracture marks every piece it makes as grout or not. Otherwise the executor gives each new piece the
	 * flag of the bone it was cut from.
	 */
	virtual bool LabelsGrout() const { return false; }

	/**
	 * The material slot the engine's cutter gives every interior face of the bones it makes, older cut faces included.
	 * INDEX_NONE, the usual case, when new faces follow the bone's most common interior slot and older ones keep theirs.
	 */
	virtual int32 GetForcedInteriorMaterial() const { return INDEX_NONE; }

	/**
	 * Describes the cut Fracture is about to make on the same collection and targets. Only called when the operation has
	 * BoneAttributes to write. An override calls Super, which fills BoundsBefore.
	 */
	virtual void DescribeCut(const FGeometryCollection& InCollection, const FDataflowTransformSelection& InTargetBones,
		FPCGUtilsFractureCutRecord& OutCut) const;

	/**
	 * Fills the wanted attributes that only this kind of operation knows. Called straight after Fracture.
	 *
	 * @param InCut        What DescribeCut said.
	 * @param InOutValues  Has one entry per wanted kind, each with a slot for every bone from InFirstNewBone to the end.
	 *                     Leave a kind this operation does not know alone; leave a bone unset when the value does not
	 *                     apply to it, and it keeps the value of the bone it was cut from. The base fills the site kinds.
	 */
	virtual void ComputeBoneAttributes(const FGeometryCollection& InCollection, int32 InFirstNewBone,
		const FPCGUtilsFractureCutRecord& InCut, FPCGUtilsFractureBoneValues& InOutValues) const;

	/** Short description used in the executor's summary log, e.g. "Voronoi (64 sites)". */
	virtual FString GetOperationDescription() const { return TEXT("Fracture"); }

protected:
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

namespace PCGUtilsFractureFactories
{
	/** The set of PCG data types accepted anywhere a Fracture operation is expected. */
	PCGKITCHENFRACTURE_API const TSet<FPCGDataTypeBaseId>& GetFractureFactoryTypes();
}
