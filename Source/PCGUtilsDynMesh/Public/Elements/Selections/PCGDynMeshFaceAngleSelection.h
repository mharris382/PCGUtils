// Copyright Max Harris

#pragma once

#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshDotComparison.h"

#include "PCGDynMeshFaceAngleSelection.generated.h"

/** Which way the surface folds across an edge, judged from outward face normals (consistent winding). */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshEdgeFold : uint8
{
	Any UMETA(DisplayName="Any", ToolTip="Ridges and valleys alike: only the angle comparison decides."),
	Convex UMETA(DisplayName="Convex (Ridge)", ToolTip="Only edges where the surface turns away from its normals, like the outside corner of a box or a stair nosing."),
	Concave UMETA(DisplayName="Concave (Valley)", ToolTip="Only edges where the surface turns towards its normals, like the inside corner where a stair tread meets the next riser.")
};

/** Native edge predicate comparing the geometric normals of the two adjacent faces. */
UCLASS()
class PCGUTILSDYNMESH_API UPCGDynMeshFaceAngleSelectionFactoryData : public UPCGUtilsDynMeshDomainSelectionFactoryData
{
	GENERATED_BODY()
public:
	UPCGDynMeshFaceAngleSelectionFactoryData();
	UPROPERTY()
	FPCGUtilsDynMeshDotComparison Comparison;
	UPROPERTY()
	EPCGUtilsDynMeshEdgeFold Fold = EPCGUtilsDynMeshEdgeFold::Any;
protected:
	virtual UE::Geometry::EGeometryElementType GetNativeElementTypeInternal() const override
	{ return UE::Geometry::EGeometryElementType::Edge; }
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateNativeOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="DynMesh Select Selector Selection Face Angle Edge Dihedral Sharp Crease Normal"))
class PCGUTILSDYNMESH_API UPCGDynMeshFaceAngleSelectionSettings : public UPCGUtilsDynMeshDomainSelectionSourceSettings
{
	GENERATED_BODY()
public:
	UPCGDynMeshFaceAngleSelectionSettings();
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshFaceAngleSelection"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif
	/** Compares geometric face-normal agreement. The default Less or Equal at 45 degrees uses unsigned normal agreement, selecting turns
	 * from 45 to 135 degrees. Opposite normals count as aligned.
	 * Attribute thresholds are required numeric @Data values on the mesh. Boundaries and degenerate faces are excluded.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsDynMeshDotComparison Comparison;

	/**
	 * Keep only ridges (Convex) or only valleys (Concave), on top of the angle comparison. Needs consistently
	 * wound, outward-facing triangles. Flat edges are neither, so they never pass Convex or Concave.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshEdgeFold Fold = EPCGUtilsDynMeshEdgeFold::Any;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(FPCGContext* Context, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;
};
