// Copyright Max Harris

#include "DynMesh/PCGDynMeshChangeElement.h"
#include "PCGUtilsSettingsBase.h"

#include "Data/PCGDynamicMeshSelectionData.h"
#include "Factories/PCGUtilsDynMeshFactories.h"
#include "Helpers/PCGUtilsParallelInputs.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Selections/GeometrySelection.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGDynMeshChangeElement"

namespace
{
	/** Selects what the inner Selector selects, in the element type it is evaluated in (the factory's fixed target). */
	class FChangeElementOperation final : public FPCGUtilsDynMeshSelectionOperation
	{
	public:
		explicit FChangeElementOperation(const UPCGDynMeshChangeElementFactoryData* InFactory) : Factory(InFactory) {}

		virtual bool Initialize(const FPCGUtilsDynMeshSelectionEvaluationContext& InSelectionContext) override
		{
			if (!FPCGUtilsDynMeshSelectionOperation::Initialize(InSelectionContext) || !Factory || !Factory->Inner)
			{
				return false;
			}
			InnerOperation = Factory->Inner->CreateOperation(Context);
			return InnerOperation && InnerOperation->Initialize(InSelectionContext);
		}

		virtual bool TestElement(int32 ElementID) const override
		{
			return InnerOperation && InnerOperation->TestElement(ElementID);
		}

	private:
		TObjectPtr<const UPCGDynMeshChangeElementFactoryData> Factory;
		TSharedPtr<FPCGUtilsDynMeshSelectionOperation> InnerOperation;
	};

	UE::Geometry::EGeometryElementType ChangeElementType(EPCGDynMeshChangeElementTarget Target)
	{
		switch (Target)
		{
		case EPCGDynMeshChangeElementTarget::Edges: return UE::Geometry::EGeometryElementType::Edge;
		case EPCGDynMeshChangeElementTarget::Triangles: return UE::Geometry::EGeometryElementType::Face;
		default: return UE::Geometry::EGeometryElementType::Vertex;
		}
	}

	EPCGUtilsDynMeshSelectorDomain ChangeElementDomain(EPCGDynMeshChangeElementTarget Target)
	{
		switch (Target)
		{
		case EPCGDynMeshChangeElementTarget::Edges: return EPCGUtilsDynMeshSelectorDomain::Edges;
		case EPCGDynMeshChangeElementTarget::Triangles: return EPCGUtilsDynMeshSelectorDomain::Triangles;
		default: return EPCGUtilsDynMeshSelectorDomain::Vertices;
		}
	}
}

TSharedPtr<FPCGUtilsDynMeshSelectionOperation> UPCGDynMeshChangeElementFactoryData::CreateOperationInternal() const
{
	return MakeShared<FChangeElementOperation>(this);
}

void UPCGDynMeshChangeElementFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint32 InnerCrc = Inner ? Inner->GetOrComputeCrc(true).GetValue() : 0;
		bool bLocalPartial = bAllowPartialInclusion;
		Ar << InnerCrc << bLocalPartial;
	}
}

UPCGDynMeshChangeElementSettings::UPCGDynMeshChangeElementSettings()
{
	// A conversion is a deferred Selector by default; Representation can still materialize it.
	OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
}

UE::Geometry::EGeometryElementType UPCGDynMeshChangeElementSettings::GetTargetElementType() const
{
	return ChangeElementType(Target);
}

#if WITH_EDITOR
FText UPCGDynMeshChangeElementSettings::GetUndecoratedNodeTitle() const
{
	switch (Target)
	{
	case EPCGDynMeshChangeElementTarget::Edges: return LOCTEXT("TitleEdges", "➔ △");
	case EPCGDynMeshChangeElementTarget::Triangles: return LOCTEXT("TitleTriangles", "➔ ▲");
	default: return LOCTEXT("TitleVertices", "➔ ●");
	}
}

FText UPCGDynMeshChangeElementSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Select | Change Element: the same selection as another element type. ● vertices, △ edges, ▲ triangles. The input "
		"is converted to the target type and the output is fixed to it, so a consumer of another type converts it again: "
		"triangles ➔ ● then read as triangles grows the selection by its corners' neighbours. Allow Partial Inclusion "
		"(Advanced) says whether an element only partly in the input counts.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshChangeElementSettings::GetPreconfiguredInfo() const
{
	using namespace PCGDynMeshChangeElementConstants;
	const FText Hints = LOCTEXT("PresetHints", "change element domain convert type select selector DynMesh");
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{PresetVertices, LOCTEXT("PresetVertices", "Select | Change Element ➔ ●"),
			LOCTEXT("PresetVerticesTooltip", "The selection as vertices."), Hints},
		{PresetEdges, LOCTEXT("PresetEdges", "Select | Change Element ➔ △"),
			LOCTEXT("PresetEdgesTooltip", "The selection as edges."), Hints},
		{PresetTriangles, LOCTEXT("PresetTriangles", "Select | Change Element ➔ ▲"),
			LOCTEXT("PresetTrianglesTooltip", "The selection as triangles."), Hints}
	});
}

void UPCGDynMeshChangeElementSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	using namespace PCGDynMeshChangeElementConstants;
	OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selector;
	switch (PreconfiguredInfo.PreconfiguredIndex)
	{
	case PresetEdges: Target = EPCGDynMeshChangeElementTarget::Edges; break;
	case PresetTriangles: Target = EPCGDynMeshChangeElementTarget::Triangles; break;
	case PresetVertices: Target = EPCGDynMeshChangeElementTarget::Vertices; break;
	default:
		// The shared Selector / Selection presets of the base, for completeness.
		Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
		break;
	}
}

bool UPCGDynMeshChangeElementSettings::IsNodeTitleDecorationProperty(const FName& InPropertyName) const
{
	return Super::IsNodeTitleDecorationProperty(InPropertyName) || InPropertyName == GET_MEMBER_NAME_CHECKED(UPCGDynMeshChangeElementSettings, Target);
}
#endif

TArray<FPCGPinProperties> UPCGDynMeshChangeElementSettings::SelectorInputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace_GetRef(PCGDynMeshChangeElementConstants::SelectorPin,
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), false, false).SetRequiredPin();
	return Pins;
}

UPCGUtilsDynMeshSelectionFactoryData* UPCGDynMeshChangeElementSettings::CreateDecoratorFactory(
	FPCGContext* InContext, const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const
{
	if (!ChildSelector)
	{
		return nullptr;
	}
	UPCGDynMeshChangeElementFactoryData* Factory = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshChangeElementFactoryData>(InContext);
	Factory->Priority = Priority;
	Factory->Inner = ChildSelector;
	// The whole node: fixed to the target, so the framework evaluates the inner Selector in that type and converts
	// the answer to the consumer's.
	Factory->SelectionDomain = ChangeElementDomain(Target);
	Factory->bAllowPartialInclusion = bAllowPartialInclusion;
	return Factory;
}

UE::Geometry::EGeometryElementType UPCGDynMeshChangeElementSettings::GetMaterializedOutputElementType(
	const UPCGDynamicMeshSelectionData*) const
{
	return ChangeElementType(Target);
}

#if WITH_EDITOR
FText UPCGDynMeshChangeElementToBonesSettings::GetUndecoratedNodeTitle() const
{
	const bool bAll = Aggregation == EPCGGeometryCollectionMeshPredicateAggregation::All;
	switch (SurfaceTarget)
	{
	case EPCGUtilsGeometryCollectionSurfaceTarget::Exterior:
		return bAll ? LOCTEXT("BonesAllEx", "➔🦴 All (ex)") : LOCTEXT("BonesAnyEx", "➔🦴 (ex)");
	case EPCGUtilsGeometryCollectionSurfaceTarget::Interior:
		return bAll ? LOCTEXT("BonesAllIn", "➔🦴 All (in)") : LOCTEXT("BonesAnyIn", "➔🦴 (in)");
	default:
		return bAll ? LOCTEXT("BonesAll", "➔🦴 All") : LOCTEXT("BonesAny", "➔🦴");
	}
}

FText UPCGDynMeshChangeElementToBonesSettings::GetNodeTooltipText() const
{
	return LOCTEXT("BonesTooltip",
		"GC | Select | Change Element ➔🦴: a DynMesh Selector as GC bones. Selects the pieces whose surface the Selector selects "
		"any element of (Aggregation Any) or every element of (All). Pieces only, never clusters. The same node as "
		"GC | Select | By Mesh Predicate.");
}

TArray<FPCGPreConfiguredSettingsInfo> UPCGDynMeshChangeElementToBonesSettings::GetPreconfiguredInfo() const
{
	return PCGUtilsPaletteSearch::WithClassKeywords(this, {
		{PCGGeometryCollectionSelectionFromDynMeshConstants::PreconfiguredAny, LOCTEXT("PresetBones", "GC | Select | Change Element ➔🦴"),
			LOCTEXT("PresetBonesTooltip", "The selection as GC bones: the pieces it selects anything on."),
			LOCTEXT("PresetBonesHints", "change element domain convert bone bones piece pieces GC geometry collection from mesh")}
	});
}

void UPCGDynMeshChangeElementToBonesSettings::ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo)
{
	Super::ApplyPreconfiguredSettings(PreconfiguredInfo);
}
#endif

#undef LOCTEXT_NAMESPACE
