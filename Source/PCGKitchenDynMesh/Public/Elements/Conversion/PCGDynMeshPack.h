// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/PCGUtilsPackedDynMesh.h"
#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Elements/PCGUtilsDynMeshSettingsBase.h"
#include "PCGUtilsDynMeshNodeColor.h"
#include "PCGUtilsSettingsCategories.h"

#include "PCGDynMeshPack.generated.h"

namespace PCGDynMeshPackConstants
{
	inline const FName MeshPin = TEXT("DynMesh");
	inline const FName PointsPin = TEXT("Points");
}

/** Where a packed mesh's point sits. */
UENUM(BlueprintType)
enum class EPCGDynMeshPackPivot : uint8
{
	BoundsCenter UMETA(ToolTip="The center of the mesh's bounds. The same place GC | Bones To Points puts a piece's point."),
	MeshOrigin UMETA(ToolTip="The mesh's own origin: the target actor's location, when Convert To Local Space is on.")
};

/** Stores any number of meshes in one point data: one point per mesh, with the whole mesh behind a Soft Object Path. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh Pack To Points Store Compress Mesh Reference Soft Object Path Attribute Physics Instance Convert"))
class PCGKITCHENDYNMESH_API UPCGDynMeshPackSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPack"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** The meshes are in the target actor's space; the points are world space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	/**
	 * Point attribute (Soft Object Path) that refers to each point's mesh, a UDynamicMesh with its vertices relative to
	 * the point. Required; DynMesh | Unpack must read the same name. The mesh lives until the PCG component generates
	 * again or is cleaned up, and is never saved, so use it within the same generation.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName MeshAttributeName = PCGUtilsPackedDynMesh::DefaultMeshAttribute;

	/** Where each point sits on its mesh. Moving or rotating the point moves the mesh about this place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshPackPivot Pivot = EPCGDynMeshPackPivot::BoundsCenter;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class FPCGDynMeshPackElement : public IPCGDynamicMeshBaseElement
{
public:
	/** Creates objects. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	/** Every generation must claim its meshes again, or the component drops them. */
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

/** The reverse of the Pack nodes: one mesh per point, where the point is now. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh",
	meta=(Keywords="DynMesh Unpack From Points Restore Mesh Reference Soft Object Path Attribute Physics Instance Convert GC Bones"))
class PCGKITCHENDYNMESH_API UPCGDynMeshUnpackSettings : public UPCGUtilsDynMeshSettingsBase
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshConversion);
	}
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshUnpack"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	/** The points are world space; the meshes come out in the target actor's space. */
	virtual bool UsesLocalSpaceConversion() const override { return true; }
#endif

	/**
	 * Point attribute (Soft Object Path or String) that refers to each point's UDynamicMesh. Required. Written by
	 * DynMesh | Pack and GC | Pack, but any UDynamicMesh another node refers to works. Not copied to the mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FName MeshAttributeName = PCGUtilsPackedDynMesh::DefaultMeshAttribute;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class FPCGDynMeshUnpackElement : public IPCGElement
{
public:
	/** Resolves objects. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	/** The path does not say whether the mesh behind it has changed. */
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }
};
