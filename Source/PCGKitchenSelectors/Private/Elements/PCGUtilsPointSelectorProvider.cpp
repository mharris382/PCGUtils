// Copyright Max Harris

#include "Elements/PCGUtilsPointSelectorProvider.h"

#include "Elements/PCGSelectorConversions.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "PCGContext.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Selectors/PCGUtilsPointSelectorWrappers.h"

#define LOCTEXT_NAMESPACE "PCGUtilsPointSelectorProvider"

namespace PCGUtilsPointSelectorProviderPrivate
{
	bool IsMeshDomain(EPCGUtilsSelectorDomain Domain)
	{
		return Domain == EPCGUtilsSelectorDomain::MeshTriangles || Domain == EPCGUtilsSelectorDomain::MeshEdges
			|| Domain == EPCGUtilsSelectorDomain::MeshVertices;
	}

	EPCGUtilsDynMeshSelectorDomain ToDynMeshDomain(EPCGUtilsSelectorDomain Domain)
	{
		switch (Domain)
		{
		case EPCGUtilsSelectorDomain::MeshTriangles: return EPCGUtilsDynMeshSelectorDomain::Triangles;
		case EPCGUtilsSelectorDomain::MeshEdges: return EPCGUtilsDynMeshSelectorDomain::Edges;
		case EPCGUtilsSelectorDomain::MeshVertices: return EPCGUtilsDynMeshSelectorDomain::Vertices;
		default: return EPCGUtilsDynMeshSelectorDomain::Auto;
		}
	}
}

#if WITH_EDITOR
EPCGSettingsType UPCGUtilsPointSelectorProviderSettings::GetType() const
{
	return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::Selectors);
}

FLinearColor UPCGUtilsPointSelectorProviderSettings::GetNodeTitleColor() const
{
	return PCGUtilsSelectorColors::Neutral();
}
#endif

FName UPCGUtilsPointSelectorProviderSettings::GetMainOutputPin() const
{
	return PCGUtilsSelectorPins::SelectorLabel;
}

const FPCGDataTypeBaseId& UPCGUtilsPointSelectorProviderSettings::GetFactoryTypeId() const
{
	switch (SelectorDomain)
	{
	case EPCGUtilsSelectorDomain::MeshTriangles:
	case EPCGUtilsSelectorDomain::MeshEdges:
	case EPCGUtilsSelectorDomain::MeshVertices:
		return FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId();
	case EPCGUtilsSelectorDomain::GCBones:
		return FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId();
	case EPCGUtilsSelectorDomain::Voxels:
		return FPCGVoxelSelectorDataTypeInfo::AsId();
	case EPCGUtilsSelectorDomain::Any:
	default:
		return FPCGUtilsSelectorDataTypeInfo::AsId();
	}
}

#if WITH_EDITOR
EPCGChangeType UPCGUtilsPointSelectorProviderSettings::GetChangeTypeForProperty(const FName& InPropertyName) const
{
	EPCGChangeType ChangeType = Super::GetChangeTypeForProperty(InPropertyName);
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGUtilsPointSelectorProviderSettings, SelectorDomain))
	{
		ChangeType |= EPCGChangeType::Structural;
	}
	return ChangeType;
}
#endif

UPCGUtilsFactoryData* UPCGUtilsPointSelectorProviderSettings::CreateFactoryBase(FPCGContext* InContext) const
{
	check(InContext);
	UPCGUtilsPointSelectorData* PointSelector = CreatePointSelector(InContext);
	if (!PointSelector)
	{
		return nullptr;
	}
	// Carried on the selector; the domain it is converted to applies it, once, with its own invert.
	PointSelector->bInvert = bInvert;
	if (!PointSelector->Prepare(InContext))
	{
		return nullptr;
	}
	if (SelectorDomain == EPCGUtilsSelectorDomain::Any)
	{
		return PointSelector;
	}

	// The inline conversion: what the Selector | To node would put out. Match only reaches the domain where an element
	// stands as several points; elsewhere it is hidden, so a stale value there must not fail the node.
	using namespace PCGUtilsPointSelectorProviderPrivate;
	const bool bMatchInUse =
		(SelectorDomain == EPCGUtilsSelectorDomain::MeshTriangles && MeshTrianglePoints == EPCGUtilsDynMeshTrianglePoints::Vertices) ||
		(SelectorDomain == EPCGUtilsSelectorDomain::MeshEdges && MeshEdgePoints == EPCGUtilsDynMeshEdgePoints::Vertices) ||
		(SelectorDomain == EPCGUtilsSelectorDomain::GCBones && GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::Center
			&& GCBonePoints != EPCGUtilsGeometryCollectionBonePoints::CenterWithBounds);
	const EPCGUtilsElementPointMatch MatchInUse = bMatchInUse ? Match : EPCGUtilsElementPointMatch::Any;
#if WITH_EDITOR
	const FText NodeTitle = GetDefaultNodeTitle();
#else
	const FText NodeTitle = FText::FromString(GetClass()->GetName());
#endif
	if (!PCGUtilsSelectorConversions::CheckMatchFraction(InContext, NodeTitle,
		LOCTEXT("MatchFractionPath", "Match Fraction"), MatchInUse, MatchFraction))
	{
		return nullptr;
	}

	if (IsMeshDomain(SelectorDomain))
	{
		FPCGUtilsDynMeshPointConversion Conversion;
		Conversion.TrianglePoints = MeshTrianglePoints;
		Conversion.EdgePoints = MeshEdgePoints;
		Conversion.Match = MatchInUse;
		Conversion.MatchFraction = MatchFraction;
		return PCGUtilsSelectorConversions::WrapForDynMesh(InContext, PointSelector, Conversion, MeshPriority,
			ToDynMeshDomain(SelectorDomain), bAllowPartialInclusion);
	}
	if (SelectorDomain == EPCGUtilsSelectorDomain::GCBones)
	{
		FPCGUtilsGeometryCollectionPointConversion Conversion;
		Conversion.BonePoints = GCBonePoints;
		Conversion.Match = MatchInUse;
		Conversion.MatchFraction = MatchFraction;
		return PCGUtilsSelectorConversions::WrapForGC(InContext, PointSelector, Conversion);
	}
	FPCGVoxelPointConversion Conversion;
	Conversion.CellPoints = VoxelCellPoints;
	return PCGUtilsSelectorConversions::WrapForVoxel(InContext, PointSelector, Conversion);
}

#undef LOCTEXT_NAMESPACE
