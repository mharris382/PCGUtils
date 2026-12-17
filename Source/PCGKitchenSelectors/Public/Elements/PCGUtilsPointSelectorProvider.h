// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshPointConversion.h"
#include "Factories/PCGUtilsFactoryProvider.h"
#include "Factories/PCGUtilsGeometryCollectionPointConversion.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Selectors/PCGVoxelSelector.h"

#include "PCGUtilsPointSelectorProvider.generated.h"

class UPCGUtilsPointSelectorData;

/**
 * Base of every Selector | node: a node that makes a selector that belongs to no one domain. With Domain on Any (the
 * default) its output pin is a Selector (FPCGUtilsSelectorDataTypeInfo), which no Voxel, DynMesh or GC pin takes as
 * it is: wiring it onto one of those pins inserts the Selector | To Voxel, To DynMesh or To GC node, and that node
 * holds the settings that say how the domain's elements are shown to the selector as points.
 *
 * Domain set to anything else converts inline: the output pin is that domain's own selector pin, the node shows that
 * domain's conversion settings, and what comes out is what the Selector | To node would put out.
 *
 * A subclass only says how to make its point selector (CreatePointSelector) and adds its own pins and settings.
 * It contains no per-domain code, and it is in the palette once.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors")
class PCGKITCHENSELECTORS_API UPCGUtilsPointSelectorProviderSettings : public UPCGUtilsFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
#endif

	/** Always Selector. */
	virtual FName GetMainOutputPin() const override;

	/**
	 * The pin type this node puts out. Any: a Selector, converted by the Selector | To node the editor inserts when it
	 * is wired onto a domain's pin. Any other value converts here, with the conversion settings below, so the node
	 * wires straight onto that domain's pin. Changing it changes the output pin's type; a wire the new type cannot
	 * feed is reported by the graph.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Domain", meta=(DisplayPriority="1"))
	EPCGUtilsSelectorDomain SelectorDomain = EPCGUtilsSelectorDomain::Any;

	/** Voxels: how a voxel cell is shown to the selector as a point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Cell Points",
		meta=(PCG_Overridable, DisplayPriority="2", EditCondition="SelectorDomain == EPCGUtilsSelectorDomain::Voxels", EditConditionHides))
	EPCGVoxelCellPoints VoxelCellPoints = EPCGVoxelCellPoints::CenterWithBounds;

	/** Mesh (tris): what stands for a triangle: its centre, its centre with the box round it, or its three vertices. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Triangle Points",
		meta=(PCG_Overridable, DisplayPriority="3", EditCondition="SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles", EditConditionHides))
	EPCGUtilsDynMeshTrianglePoints MeshTrianglePoints = EPCGUtilsDynMeshTrianglePoints::CenterWithBounds;

	/** Mesh (edges): what stands for an edge: its midpoint, its midpoint with the box round it, or its two vertices. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Edge Points",
		meta=(PCG_Overridable, DisplayPriority="4", EditCondition="SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges", EditConditionHides))
	EPCGUtilsDynMeshEdgePoints MeshEdgePoints = EPCGUtilsDynMeshEdgePoints::MidpointWithBounds;

	/**
	 * GC Bones: what stands for a piece: the centre of its bounds, that centre with the bounds, the eight corners of
	 * its bounds, or every vertex of its geometry (exact, heavier).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", DisplayName="Bone Points",
		meta=(PCG_Overridable, DisplayPriority="5", EditCondition="SelectorDomain == EPCGUtilsSelectorDomain::GCBones", EditConditionHides))
	EPCGUtilsGeometryCollectionBonePoints GCBonePoints = EPCGUtilsGeometryCollectionBonePoints::CenterWithBounds;

	/**
	 * Only where an element stands as several points (Triangle or Edge Points set to Vertices, Bone Points set to
	 * Bounds Corners or Vertices): Any selects the element when at least one of its points is selected, All when every
	 * one is, At Least Fraction when at least Match Fraction of them are.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayPriority="6", EditConditionHides, EditCondition=
			"(SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles && MeshTrianglePoints == EPCGUtilsDynMeshTrianglePoints::Vertices) || (SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges && MeshEdgePoints == EPCGUtilsDynMeshEdgePoints::Vertices) || (SelectorDomain == EPCGUtilsSelectorDomain::GCBones && GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::Center && GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::CenterWithBounds)"))
	EPCGUtilsElementPointMatch Match = EPCGUtilsElementPointMatch::Any;

	/** For At Least Fraction: the share of an element's points that must be selected, 0 to 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayPriority="7", ClampMin="0", ClampMax="1", EditConditionHides, EditCondition=
			"Match == EPCGUtilsElementPointMatch::AtLeastFraction && ((SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles && MeshTrianglePoints == EPCGUtilsDynMeshTrianglePoints::Vertices) || (SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges && MeshEdgePoints == EPCGUtilsDynMeshEdgePoints::Vertices) || (SelectorDomain == EPCGUtilsSelectorDomain::GCBones && GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::Center && GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::CenterWithBounds))"))
	double MatchFraction = 0.5;

	/**
	 * Mesh domains, when the consumer asks for another element type than the one tested: on, an element is selected
	 * when any incident tested element is (a vertex of any selected triangle); off, only when every one is.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay,
		meta=(PCG_Overridable, DisplayPriority="8", EditConditionHides, EditCondition=
			"SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles || SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges || SelectorDomain == EPCGUtilsSelectorDomain::MeshVertices"))
	bool bAllowPartialInclusion = true;

	/**
	 * Mesh domains: the DynMesh Selector's Priority. Where several selectors share a pin, the one with the higher
	 * Priority is tested first. It never changes what is selected.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, DisplayName="Priority",
		meta=(PCG_Overridable, DisplayPriority="9", EditConditionHides, EditCondition=
			"SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles || SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges || SelectorDomain == EPCGUtilsSelectorDomain::MeshVertices"))
	int32 MeshPriority = 0;

	/**
	 * Select everything the selector does not, among the same candidates. The domain the selector is converted to
	 * applies it: voxel cells, DynMesh elements, or GC pieces (never clusters).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	bool bInvert = false;

#if WITH_EDITOR
	/** Invert flags the placed node's title; Domain, when set, adds its glyph (none for Any: the domain is chosen downstream). */
	virtual bool IsNodeTitleInverted() const override { return bInvert; }
	virtual FString GetNodeTitleDomainGlyph() const override { return PCGUtilsSelectorGlyphs::ForDomain(SelectorDomain); }
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override
	{
		return InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsPointSelectorProviderSettings, bInvert)
			|| InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsPointSelectorProviderSettings, SelectorDomain);
	}
#endif

protected:
	/**
	 * The one thing a subclass implements: makes this node's point selector from its settings and input pins. Null
	 * (already logged on the graph) emits nothing. The base sets Invert and calls Prepare on it, so do not.
	 */
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const
		PURE_VIRTUAL(UPCGUtilsPointSelectorProviderSettings::CreatePointSelector, return nullptr;);

#if WITH_EDITOR
	/** Domain changes the output pin's type. */
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif

	virtual UPCGUtilsFactoryData* CreateFactoryBase(FPCGContext* InContext) const override final;
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override final;
};
