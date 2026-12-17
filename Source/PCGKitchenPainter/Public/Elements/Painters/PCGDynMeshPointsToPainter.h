// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "Metadata/PCGAttributePropertySelector.h"

#include "PCGDynMeshPointsToPainter.generated.h"

class UPCGBasePointData;

UENUM()
enum class EPCGUtilsDynMeshPointsToPainterMode : uint8
{
	Scalar,
	Color
};

/** What the integer ID on each point names on the mesh being painted. */
UENUM()
enum class EPCGUtilsDynMeshPointsToPainterIDType : uint8
{
	/**
	 * Per painted mesh: Vertex IDs when its points carry the Vertex ID Attribute; failing that PolyGroup IDs when they
	 * carry the PolyGroup ID Attribute and the mesh has the PolyGroup layer; failing that Nearest Point.
	 */
	Automatic,

	/** A vertex: the point's value goes to that vertex. One point per vertex at most. */
	VertexIDs UMETA(DisplayName="Vertex IDs"),

	/**
	 * A PolyGroup: the point's value goes to every vertex of every triangle in that group. With the layer GC | To
	 * DynMesh writes (GC_Bone) and the points of GC | Bones To Points, this paints each fracture piece from its bone.
	 */
	PolyGroupIDs UMETA(DisplayName="PolyGroup IDs"),

	/** No IDs are read: each vertex takes the value of the point nearest to it, in world space. */
	NearestPoint,
};

/** Painter backed by point datasets matched to the consuming DynMesh inputs by Mesh ID, or one-to-one in order. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters")
class PCGKITCHENPAINTER_API UPCGDynMeshPointsToPainterFactoryData
	: public UPCGUtilsDynMeshPainterFactoryData
{
	GENERATED_BODY()

public:
	virtual bool CanEvaluateDeferred(FText& OutReason) const override;

	UPROPERTY()
	TArray<TObjectPtr<const UPCGBasePointData>> PointDataSets;

	UPROPERTY()
	EPCGUtilsDynMeshPointsToPainterMode Mode = EPCGUtilsDynMeshPointsToPainterMode::Scalar;

	UPROPERTY()
	FPCGAttributePropertyInputSelector ValueSelector;

	UPROPERTY()
	bool bUseVertexIDs = true;

	UPROPERTY()
	FName VertexIDAttribute = TEXT("VertexIndex");

	UPROPERTY()
	EPCGUtilsDynMeshPointsToPainterIDType IDType = EPCGUtilsDynMeshPointsToPainterIDType::Automatic;

	UPROPERTY()
	FName PolyGroupIDAttribute = TEXT("GC_BoneIndex");

	UPROPERTY()
	FName PolyGroupLayerName = TEXT("GC_Bone");

	UPROPERTY()
	FName MeshIDAttribute = TEXT("DynMeshID");

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshPainterOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Painter | From Points (was Painter | By Vertex ID): maps the values of points back onto the mesh they were made from.
 * The painter counterpart of Selector | From Points: to vertices by vertex ID, to whole PolyGroups by group ID (which
 * paints the pieces of a fractured mesh from its bones), or, when the points carry no ID, to the nearest point.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters", meta=(Keywords="Painter From Points By Vertex ID IDs points index color scalar DynMesh PolyGroup group bone bones piece pieces GC fracture nearest closest"))
class PCGKITCHENPAINTER_API UPCGDynMeshPointsToPainterProviderSettings
	: public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshPointsToPainterProviderSettings();
	virtual void Serialize(FArchive& Ar) override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPointsToPainterMode Mode = EPCGUtilsDynMeshPointsToPainterMode::Scalar;

	/** Scalar source, shown in Scalar mode. Defaults to $Density. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshPointsToPainterMode::Scalar", EditConditionHides))
	FPCGAttributePropertyInputSelector ScalarValueSelector;

	/** Color source, shown in Color mode. Defaults to $Color. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="Mode==EPCGUtilsDynMeshPointsToPainterMode::Color", EditConditionHides))
	FPCGAttributePropertyInputSelector ColorValueSelector;

	/** Use explicit vertex IDs. Disable only for legacy full-mesh point-order correspondence. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bUseVertexIDs = true;

	/**
	 * How each point finds what it paints. Automatic (default), per painted mesh: Vertex IDs when the points carry the
	 * Vertex ID Attribute; failing that PolyGroup IDs when they carry the PolyGroup ID Attribute and the mesh has the
	 * PolyGroup layer; failing that Nearest Point. Vertex IDs: one vertex, as DynMesh | To Points writes them.
	 * PolyGroup IDs: a PolyGroup of the mesh; every vertex of the group's triangles gets the point's value (the points
	 * of GC | Bones To Points on a mesh from GC | To DynMesh paint each fracture piece from its bone). Nearest Point:
	 * no IDs; each vertex takes the value of the point nearest to it. Nodes saved before 2026-12-13 load as Vertex IDs.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Find By", meta=(PCG_Overridable, EditCondition="bUseVertexIDs", EditConditionHides))
	EPCGUtilsDynMeshPointsToPainterIDType IDType = EPCGUtilsDynMeshPointsToPainterIDType::Automatic;

	/**
	 * Integer point attribute holding a vertex ID of the mesh, as the Vertex Index output of DynMesh | To Points.
	 * Required in Vertex IDs mode; looked for first in Automatic.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="bUseVertexIDs && (IDType==EPCGUtilsDynMeshPointsToPainterIDType::VertexIDs || IDType==EPCGUtilsDynMeshPointsToPainterIDType::Automatic)", EditConditionHides))
	FName VertexIDAttribute = TEXT("VertexIndex");

	/**
	 * Required in PolyGroup IDs mode; looked for second in Automatic. Integer point attribute holding a PolyGroup ID of
	 * the mesh. The default is the bone index GC | Bones To Points writes, which is the group ID GC | To DynMesh gives
	 * each piece.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="bUseVertexIDs && (IDType==EPCGUtilsDynMeshPointsToPainterIDType::PolyGroupIDs || IDType==EPCGUtilsDynMeshPointsToPainterIDType::Automatic)", EditConditionHides))
	FName PolyGroupIDAttribute = TEXT("GC_BoneIndex");

	/**
	 * PolyGroup IDs: the mesh's PolyGroup layer the IDs belong to. The default is the layer GC | To DynMesh writes with
	 * Set Polygroup Per Bone. None uses the mesh's default PolyGroups. In PolyGroup IDs mode a mesh without the named
	 * layer is an error; in Automatic it means PolyGroup IDs are not used on that mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, EditCondition="bUseVertexIDs && (IDType==EPCGUtilsDynMeshPointsToPainterIDType::PolyGroupIDs || IDType==EPCGUtilsDynMeshPointsToPainterIDType::Automatic)", EditConditionHides))
	FName PolyGroupLayerName = TEXT("GC_Bone");

	/**
	 * Optional Integer64 point attribute (or @Data attribute) naming the mesh each point was made from, as DynMesh |
	 * To Points writes it. When every point dataset carries it, each mesh takes only its own points, so the points of
	 * several meshes can be filtered and merged into any number of datasets, in any order. When no dataset carries it,
	 * datasets pair with the painted meshes one-to-one in order, as before. None turns matching by ID off; nodes saved
	 * before 2026-12-13 load with None. A mesh that none of the points name is left unpainted, with a warning.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable, EditCondition="bUseVertexIDs", EditConditionHides))
	FName MeshIDAttribute = TEXT("DynMeshID");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshPointsToPainter"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FString GetAdditionalTitleInformation() const override;
#endif

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};
