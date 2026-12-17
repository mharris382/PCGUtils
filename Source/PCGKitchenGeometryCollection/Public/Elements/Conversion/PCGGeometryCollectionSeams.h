// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGGeometryCollectionData.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionSeams.generated.h"

namespace PCGGeometryCollectionSeamsConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName PathsOutputPin = TEXT("Paths");
	inline const FName PointsOutputPin = TEXT("Points");
	inline const FName EdgesOutputPin = TEXT("Edges");
}

/**
 * Shared settings of the two seam nodes. A seam is where a piece's original surface meets a surface a cut made. Both
 * nodes find the same seams (PCGUtilsGeometryCollectionSeams) and differ only in what they put out.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture")
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSeamsSettingsBase : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
	/** True for the node that puts the seams out as a cluster (points and edges) and not as paths. */
	virtual bool EmitsCluster() const { return false; }

	/**
	 * Join the seams of different pieces where they coincide. Off, every piece keeps its own seams, so the seam between
	 * two touching pieces comes out twice, once per piece. On, it comes out once, owned by both. Pieces that have
	 * moved apart no longer coincide and are not joined: this does not find the middle of a gap.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bMergeCoincidentSeams = false;

	/** Seam points of different pieces closer than this are joined when merging. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="bMergeCoincidentSeams", EditConditionHides, ClampMin="0.0", Units="cm"))
	double MergeTolerance = 0.1;

	/**
	 * Corners of one piece closer than this count as one seam point. A piece stores a corner on a hard edge as several
	 * vertices, so some welding is always needed; raise it only if seams come out broken into short pieces.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable, ClampMin="0.0", Units="cm"))
	double WeldTolerance = 0.001;

	/** Ignore faces the collection marks hidden. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	bool bVisibleFacesOnly = true;

	/** Put the seams out in world space. Off, they stay in the collection's own space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bOutputToWorldSpace = true;

	// --- Identity: always written, so the points can select their bones with GC | Select | Bones From Points. ---

	/** Int32 point attribute, always written: the bone that owns the seam (the lowest index when merging gives it several). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName BoneIndexAttributeName = PCGUtilsGeometryCollectionIdentity::BoneIndexAttribute;

	/** Int64 point attribute, always written: the collection lineage the bone indices came from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceIdAttribute;

	/** Int32 point attribute, always written: the collection's revision. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceRevisionAttributeName = PCGUtilsGeometryCollectionIdentity::SourceRevisionAttribute;

	/** Int64 point attribute, always written: the exact collection state the bone indices are valid for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName SourceStateIdAttributeName = PCGUtilsGeometryCollectionIdentity::SourceStateIdAttribute;

	/** Int64 point attribute, always written: routes points to the GC input they were made from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", AdvancedDisplay, meta=(PCG_Overridable))
	FName DataIdAttributeName = PCGUtilsGeometryCollectionIdentity::DataIdAttribute;

	// --- Optional attributes -------------------------------------------------------------------------------

	/** Write the second bone that owns a merged seam. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, InlineEditConditionToggle, EditCondition="bMergeCoincidentSeams"))
	bool bOutputOtherBoneIndex = true;

	/**
	 * Optional Int32 attribute, written only when merging: the second-lowest bone that owns the seam, -1 when one bone
	 * owns it. On points and on a path's @Data for Seams To Paths; on edges for Seams To Cluster.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputOtherBoneIndex"))
	FName OtherBoneIndexAttributeName = TEXT("GC_OtherBoneIndex");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, InlineEditConditionToggle, EditCondition="bMergeCoincidentSeams"))
	bool bOutputBoneCount = true;

	/**
	 * Optional Int32 attribute, written only when merging: how many bones own the seam. More than 2 means the two bone
	 * attributes do not name them all.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputBoneCount"))
	FName BoneCountAttributeName = TEXT("GC_SeamBoneCount");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputNormal = true;

	/**
	 * Optional Vector point attribute: the unit normal of the original (exterior) surface at the seam point, in the
	 * output space. The point's rotation has the same normal as its up axis.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputNormal"))
	FName NormalAttributeName = TEXT("SeamNormal");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputDegree = false;

	/** Optional Int32 point attribute: how many seam edges meet at the point. 2 along a seam, 3 or more at a junction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputDegree"))
	FName DegreeAttributeName = TEXT("SeamDegree");

	/**
	 * Copies every Bones attribute of the GC (one value per bone) onto the output, under the same name and type: each
	 * point takes the values of the bone that owns it (Bone Index),
	 * a path takes them on @Data too, and a cluster edge takes those of the bone that owns the edge. A merged seam
	 * belongs to several bones; only the first one's values are copied. An attribute whose name this node writes
	 * itself is skipped with a warning. The GC's @Data attributes are always copied to the output's @Data.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bCopyBoneAttributes = true;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Seams as paths: one point data per run of seam that does not branch, closed loops marked closed. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Seam Seams Crack Fracture Edge Boundary Path Paths Spline Interior Exterior GC Geometry Collection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSeamsToPathsSettings : public UPCGGeometryCollectionSeamsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSeamsToPaths"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** Bool @Data attribute written on every path: true for a closed loop, false for an open run. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	FName IsClosedAttributeName = TEXT("IsClosed");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputSeamIndex = true;

	/** Optional Int32 @Data attribute: the path's number among the paths made from its GC input, from 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputSeamIndex"))
	FName SeamIndexAttributeName = TEXT("SeamIndex");

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
};

/** Seams as a cluster: seam points and the edges between them, in the form PCGEx reads. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Seam Seams Crack Fracture Edge Boundary Cluster Graph Vtx Edges PCGEx Interior Exterior GC Geometry Collection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionSeamsToClusterSettings : public UPCGGeometryCollectionSeamsSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCSeamsToCluster"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	virtual bool EmitsCluster() const override { return true; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, InlineEditConditionToggle))
	bool bOutputEdgeLength = false;

	/** Optional Double edge attribute: the edge's length in the output space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable, EditCondition="bOutputEdgeLength"))
	FName EdgeLengthAttributeName = TEXT("SeamLength");

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionSeamsElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
