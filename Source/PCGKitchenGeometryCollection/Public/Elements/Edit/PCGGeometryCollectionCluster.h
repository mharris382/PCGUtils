// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsFractureElementBase.h"

#include "PCGGeometryCollectionCluster.generated.h"

namespace PCGGeometryCollectionClusterConstants
{
	inline const FName CollectionInputPin = TEXT("GC");
	inline const FName CollectionOutputPin = TEXT("GC");
}

/** The Fracture Mode cluster tool GC | Cluster runs. */
UENUM()
enum class EPCGGeometryCollectionClusterOperation : uint8
{
	/**
	 * Fracture Mode's Auto Cluster: groups the children of each target cluster into new clusters by position
	 * (K-means). Targets are the selected clusters, and the parent cluster of each selected piece; with no
	 * Selection, the parent cluster of every piece (as if every piece were selected in Fracture Mode).
	 */
	Auto UMETA(DisplayName="Auto Cluster"),

	/** Fracture Mode's Cluster: puts the selected bones under one new cluster (Selection required). */
	ClusterSelected UMETA(DisplayName="Cluster Selected"),

	/**
	 * Fracture Mode's Merge: merges the selected clusters into one. A selected piece stands for its parent
	 * cluster (Selection required).
	 */
	Merge UMETA(DisplayName="Merge"),

	/**
	 * Fracture Mode's Magnet: makes a cluster of each selected bone together with its touching neighbours, and
	 * their neighbours out to Magnet Iterations (Selection required).
	 */
	Magnet UMETA(DisplayName="Magnet"),

	/**
	 * Fracture Mode's Flatten: moves every piece under each target cluster directly beneath it and removes the
	 * clusters in between. Targets are the selected clusters; with no Selection, every root.
	 */
	Flatten UMETA(DisplayName="Flatten"),

	/**
	 * Fracture Mode's Uncluster: removes the selected clusters, moving their children up to the cluster's parent. A
	 * selected piece stands for its parent cluster; the root is never removed (Selection required).
	 */
	Uncluster UMETA(DisplayName="Uncluster"),

	/** Fracture Mode's Level: moves the selected bones up one level, to their grandparent (Selection required). */
	MoveUp UMETA(DisplayName="Move Up A Level")
};

/** How Auto Cluster decides how many clusters to make. Mirrors Fracture Mode's Cluster Size Method. */
UENUM()
enum class EPCGGeometryCollectionClusterSizeMethod : uint8
{
	/** A fixed number of clusters per target (Cluster Sites). */
	ByNumber UMETA(DisplayName="By Number"),

	/** A fraction of the target's child count (Cluster Fraction). */
	ByFractionOfInput UMETA(DisplayName="By Fraction Of Input"),

	/** Clusters roughly Cluster Size across: the collection's bounds volume divided by a cube of that side. */
	BySize UMETA(DisplayName="By Size"),

	/** One starting site per cell of a Grid X x Y x Z grid over the target's bounds. */
	ByGrid UMETA(DisplayName="By Grid")
};

/**
 * Fracture Mode's cluster tools as one node: Auto Cluster, Cluster Selected, Merge, Magnet, Flatten, Uncluster and
 * Move Up A Level, chosen by Operation.
 *
 * Each operation calls the same engine function as the Fracture Mode button (FFractureEngineClustering and
 * FGeometryCollectionClusteringUtility), so the hierarchy it makes is the one the editor would make. Only the
 * hierarchy changes: no geometry is cut or moved in the world, though child transforms are re-expressed
 * relative to their new parent cluster.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture",
	meta=(Keywords="Geometry Collection GC Cluster Auto Cluster Uncluster Flatten Merge Magnet Level Move Up Hierarchy Group Fracture GeometryCollection"))
class PCGKITCHENGEOMETRYCOLLECTION_API UPCGGeometryCollectionClusterSettings : public UPCGUtilsFractureElementBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GCCluster"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
	/** One palette entry per Fracture Mode button. Indices are saved in graphs: append, never reorder. */
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif

	/**
	 * Which Fracture Mode cluster tool to run. Auto Cluster (every piece) and Flatten (every root) work on the whole
	 * collection when the Selection pin is empty; every other operation needs a Selection.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGGeometryCollectionClusterOperation Operation = EPCGGeometryCollectionClusterOperation::Auto;

	// --- Auto Cluster ---------------------------------------------------------------------------------

	/** How many clusters Auto Cluster aims for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto", EditConditionHides))
	EPCGGeometryCollectionClusterSizeMethod ClusterSizeMethod = EPCGGeometryCollectionClusterSizeMethod::ByNumber;

	/** Clusters to make in each target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, DisplayName="Cluster Sites", ClampMin="1", UIMin="2", UIMax="5000",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::ByNumber", EditConditionHides))
	int32 SiteCount = 10;

	/** Clusters to make, as a fraction of the target's child count (at least 2). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, DisplayName="Cluster Fraction", ClampMin="0", ClampMax="0.5",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::ByFractionOfInput", EditConditionHides))
	float SiteCountFraction = 0.25f;

	/**
	 * Rough cluster width in cm. The cluster count is the whole collection's bounds volume divided by a cube of this
	 * side (as in Fracture Mode, even when the target is a smaller cluster).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, DisplayName="Cluster Size", ClampMin="0.0001", Units="cm",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::BySize", EditConditionHides))
	float SiteSize = 100.0f;

	/** Grid cells along X, Y and Z over the target's bounds; one starting site per cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, DisplayName="Grid", ClampMin="1", UIMax="20",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::ByGrid", EditConditionHides))
	FIntVector Grid = FIntVector(2, 2, 2);

	/** K-means passes that let grid sites drift towards their pieces. 0 keeps the clusters on the grid cells. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, ClampMin="0", UIMax="5",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod == EPCGGeometryCollectionClusterSizeMethod::ByGrid", EditConditionHides))
	int32 DriftIterations = 0;

	/**
	 * Clusters smaller than this (cube root of their volume, in cm) are merged into a touching neighbour where there
	 * is one. 0 turns this off.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, ClampMin="0", Units="cm", EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto", EditConditionHides))
	float MinimumSize = 0.0f;

	/** Split a cluster whose pieces do not touch into one cluster per touching group. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, DisplayName="Enforce Cluster Connectivity", EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto", EditConditionHides))
	bool bEnforceConnectivity = true;

	/**
	 * When Enforce Cluster Connectivity splits clusters and the count overshoots, retry with fewer sites until it
	 * is close to the requested number. Not used by By Grid or Prefer Convexity.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && bEnforceConnectivity && !bPreferConvexity && ClusterSizeMethod != EPCGGeometryCollectionClusterSizeMethod::ByGrid", EditConditionHides))
	bool bEnforceSiteParameters = true;

	/** Leave a lone piece where it is rather than giving it a cluster of its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster",
		meta=(PCG_Overridable, EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto", EditConditionHides))
	bool bAvoidIsolated = true;

	/**
	 * Merge pieces into clusters that stay close to convex instead of K-means. Uses Cluster Sites as the target
	 * count whatever the Cluster Size Method; not available with By Grid.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && ClusterSizeMethod != EPCGGeometryCollectionClusterSizeMethod::ByGrid", EditConditionHides))
	bool bPreferConvexity = false;

	/** How far a merged cluster may stray from its convex hull, in cm. 0 lets the merge choose freely. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Auto Cluster", AdvancedDisplay,
		meta=(PCG_Overridable, ClampMin="0", Units="cm",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Auto && bPreferConvexity && ClusterSizeMethod != EPCGGeometryCollectionClusterSizeMethod::ByGrid", EditConditionHides))
	double ConcavityTolerance = 0.0;

	// --- Magnet ---------------------------------------------------------------------------------------

	/** Rings of touching neighbours Magnet pulls into each new cluster. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Magnet Iterations", ClampMin="1", UIMax="10",
			EditCondition="Operation == EPCGGeometryCollectionClusterOperation::Magnet", EditConditionHides))
	int32 MagnetIterations = 1;

	/** True for the operations that have something to do with no Selection connected. */
	bool WorksWithoutSelection() const
	{
		return Operation == EPCGGeometryCollectionClusterOperation::Auto
			|| Operation == EPCGGeometryCollectionClusterOperation::Flatten;
	}

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class PCGKITCHENGEOMETRYCOLLECTION_API FPCGGeometryCollectionClusterElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
