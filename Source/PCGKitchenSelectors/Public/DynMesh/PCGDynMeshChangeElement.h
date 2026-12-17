// Copyright Max Harris

#pragma once

// Select | Change Element: a Selector as another element type (vertices, edges, triangles), and as GC bones.

#include "CoreMinimal.h"
#include "Elements/Selections/PCGGeometryCollectionSelectionFromDynMesh.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionOperationBase.h"
#include "PCGUtilsDynMeshNodeColor.h"

#include "PCGDynMeshChangeElement.generated.h"

namespace PCGDynMeshChangeElementConstants
{
	inline const FName SelectorPin = TEXT("Selector");
	inline constexpr int32 PresetVertices = 0;
	inline constexpr int32 PresetEdges = 1;
	inline constexpr int32 PresetTriangles = 2;
}

/** The element type Select | Change Element puts out. */
UENUM()
enum class EPCGDynMeshChangeElementTarget : uint8
{
	/** ● The vertices of what the input selects. */
	Vertices UMETA(DisplayName="Vertices ●"),
	/** △ The edges of what the input selects. */
	Edges UMETA(DisplayName="Edges △"),
	/** ▲ The triangles of what the input selects. */
	Triangles UMETA(DisplayName="Triangles ▲")
};

/**
 * The Selector Select | Change Element emits: Inner, evaluated in Target's element type (SelectionDomain is fixed to it).
 * Selects exactly what Inner selects in that type; a consumer of another type converts the answer.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENSELECTORS_API UPCGDynMeshChangeElementFactoryData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData> Inner;

	/** How the answer in the target type converts to a consumer of another type. */
	UPROPERTY()
	bool bAllowPartialInclusion = true;

protected:
	virtual bool AllowsPartialInclusionWhenConverting() const override { return bAllowPartialInclusion; }
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/**
 * Select | Change Element (➔ ●, ➔ △, ➔ ▲): the same selection, as another element type. The input is converted to the
 * target type (the triangles' vertices, the vertices' edges...) and what comes out is fixed to that type, so whatever
 * consumes it gets that selection converted to its own type. Faces ➔ ● ➔ ▲ grows a face selection by its corners'
 * neighbours; ▲ ➔ △ is the faces' edges, outline and inside alike. Allow Partial Inclusion (Advanced) says how the
 * conversion counts an element that is only partly in the input. Drawn compact: the arrow and the target glyph are
 * the whole title.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections",
	meta=(Keywords="Change Element Domain Convert Conversion Type Vertex Vertices Edge Edges Triangle Triangles Face Faces To Selection Selector DynMesh Select"))
class PCGKITCHENSELECTORS_API UPCGDynMeshChangeElementSettings : public UPCGUtilsDynMeshSelectionOperationSettings
{
	GENERATED_BODY()

public:
	UPCGDynMeshChangeElementSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshChangeElement"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return PCGUtilsDynMeshNodeColor::Title; }
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool ShouldShowCompactNodeTitle() const override { return true; }
	virtual bool CanUserEditTitle() const override { return false; }
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override;
#endif

	/** The element type the selection is converted to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGDynMeshChangeElementTarget Target = EPCGDynMeshChangeElementTarget::Vertices;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	/** The target type as a mesh element type. */
	UE::Geometry::EGeometryElementType GetTargetElementType() const;

protected:
	/** The target is the node's whole purpose, so the shared Selection Domain row is not shown. */
	virtual bool ExposesSelectionDomain() const override { return false; }
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const override;
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext, const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const override;
	virtual UE::Geometry::EGeometryElementType GetMaterializedOutputElementType(
		const UPCGDynamicMeshSelectionData* SelectionData) const override;
};

/**
 * GC | Select | Change Element ➔🦴: a DynMesh Selector as GC bones, the pieces whose surface it selects anything on (Any) or
 * everything on (All). The same node as GC | Select | By Mesh Predicate, drawn as the fourth Change Element.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Fracture|Selections",
	meta=(Keywords="Change Element Domain Convert Conversion Bone Bones Piece Pieces GC Geometry Collection To From Mesh Surface"))
class PCGKITCHENSELECTORS_API UPCGDynMeshChangeElementToBonesSettings : public UPCGGeometryCollectionSelectionFromDynMeshSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("DynMeshChangeElementToBones"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;
#endif
};
