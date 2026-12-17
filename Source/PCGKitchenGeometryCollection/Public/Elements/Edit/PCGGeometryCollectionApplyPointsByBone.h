// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionApplyPointsByBone.generated.h"

namespace PCGGeometryCollectionApplyPointsByBoneConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName PointsInputPin = TEXT("Points");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/** Which point attributes are written onto the bones. */
UENUM()
enum class EPCGGeometryCollectionApplyAttributeFilter : uint8
{
	/** Only attributes the GC's Bones domain already has: the round trip from GC | Bones To Points. */
	ExistingBoneAttributes,

	/** Every point attribute except the identity attributes named below and the GC_BoneId guard. */
	All,

	/** Only the attributes listed in Attribute Names. */
	Include,

	/** Every point attribute (as All) except those listed in Attribute Names. */
	Exclude
};

/**
 * Writes point attributes onto the Bones domain of the Geometry Collection the points came from: the way back
 * from GC | Bones To Points, mirroring DynMesh | Apply Points By Vertex ID.
 *
 * With Apply Transforms (the default) it also moves each bone to where its point was moved, through the same code
 * as GC | Transform Bones in From Points mode. When no point moved, or with Apply Transforms off, the collection
 * itself is unchanged (same StateId), so every selection authored against the input still resolves.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection GC Apply Points By Bone Attributes Write Back Bones Metadata GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionApplyPointsByBoneSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCApplyPointsByBone"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Required Integer32 point attribute: the bone each point writes to (GC | Bones To Points writes it). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName BoneIndexAttributeName = PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute;

	/**
	 * Move each bone to where its point was moved (position and rotation, not scale), as GC | Transform Bones does in
	 * From Points mode with its default settings. On by default. Points left where GC | Bones To Points put them move
	 * nothing, and the collection then keeps its state, so selections authored against it still resolve. Turn this
	 * off to write attributes only, or to use GC | Transform Bones for its other options (scale, duplicates, pivot).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bApplyTransforms = true;

	/**
	 * The points are in world space, not the collection's own space. Must match the setting GC | Bones To Points made
	 * them with, which also defaults to world space.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable, EditCondition="bApplyTransforms"))
	bool bPointsAreWorldSpace = true;

	/** Which point attributes are written. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionApplyAttributeFilter AttributeFilter = EPCGGeometryCollectionApplyAttributeFilter::ExistingBoneAttributes;

	/** Point attribute names for Include and Exclude. A listed name missing from the points is an error under Include. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="AttributeFilter == EPCGGeometryCollectionApplyAttributeFilter::Include || AttributeFilter == EPCGGeometryCollectionApplyAttributeFilter::Exclude", EditConditionHides))
	TArray<FName> AttributeNames;

	/**
	 * Require the points' recorded source state to match the collection. Leave this on: a bone index is only
	 * meaningful against one exact state, so stale points would write their values onto the wrong bones.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	bool bValidateSourceIdentity = true;

	/** Integer64 point attribute with the source collection id. Required when validating; never written to bones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	/** Integer64 point attribute with the source collection state. Required when validating; never written to bones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceStateIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	/** Integer32 point attribute with the source revision (optional, diagnostics only); never written to bones. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceRevisionAttributeName = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	/**
	 * Optional Integer64 point attribute (or @Data attribute) naming the GC data each point was made from, as GC |
	 * Bones To Points writes it; never written to bones. When the points carry it, each GC input takes only its own
	 * points, whatever the input order and even after the points of several GCs were merged into one point data;
	 * points made from no GC on this node are ignored with one warning. When absent every point is offered to every
	 * GC as before (Validate Source Identity applies). None turns identity routing off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Identity", AdvancedDisplay, meta=(PCG_Overridable))
	FName DataIdAttributeName = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionApplyPointsByBoneElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
