// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "PCGUtilsSettingsCategories.h"
#include "Selections/GeometrySelection.h"

#include "PCGUtilsDynMeshSelectionSource.generated.h"

namespace PCGUtilsDynMeshSelectionSourceConstants
{
	inline const FName CandidatesPin = TEXT("Candidates");
	inline const FName SelectionPin = TEXT("Selection");
	inline constexpr int32 SelectorPreconfiguredIndex = 1000;
	inline constexpr int32 SelectionPreconfiguredIndex = 1001;
}

/**
 * Shared public contract for selection queries. One element authors the same predicate as either a deferred
 * Selector or an immediately materialized, mesh-bound Selection.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshSelectionSourceSettings
	: public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

	friend class FPCGUtilsDynMeshSelectionSourceElement;

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override
	{
		return PCGUtilsSettingsCategories::AsSettingsType(PCGUtilsSettingsCategories::EValue::DynMeshSelection);
	}
#endif

	/**
	 * Element type this selector tests, regardless of what consumes it. Auto (default) tests the consumer's
	 * element type: Bevel Edges asks for edges, so a face test such as By Normal selects the edges of the faces
	 * that pass. Vertices, Edges or Triangles test that element type with its own data (edge normal = normalized
	 * average of its face normals; vertex normal = angle-weighted average; positions use the vertex, edge
	 * midpoint or triangle centroid), then convert the result to the consumer's element type. Shown only on
	 * selectors that can test more than one element type; see the node documentation for which ones each supports.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Selection Domain", EditCondition="bShowSelectionDomain", EditConditionHides,
			AutomaticDomain="Dynamic", AutomaticDomainTooltip="Auto: the element type is decided when the graph runs. This selector tests the element type of whatever consumes it: vertices for a vertex consumer, edges for Bevel Edges, triangles for Extrude."))
	EPCGUtilsDynMeshSelectorDomain SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Auto;

	/** Set from ExposesSelectionDomain(); hides Selection Domain on selectors that only have one meaningful domain. */
	UPROPERTY(Transient)
	bool bShowSelectionDomain = false;

	virtual void PostInitProperties() override;

	/** Complement the selector in whichever vertex, edge, or face domain consumes it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output", meta=(PCG_Overridable))
	bool bInvertSelection = false;

	/** Deferred selectors compose without a mesh; materialized selections evaluate immediately against Candidates. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, DisplayName="Representation"))
	EPCGUtilsDynMeshSelectionRepresentation Representation =
		EPCGUtilsDynMeshSelectionRepresentation::Selector;

	/** Derived queries can lock materialization to an intrinsic algorithm domain. */
	UPROPERTY(Transient)
	bool bSupportsMaterializedElementTypeOverride = true;

	/** Vertex, edge, or triangle domain used only when materializing this selector inline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, DisplayName="Element Type",
			EditCondition="Representation==EPCGUtilsDynMeshSelectionRepresentation::Selection && bSupportsMaterializedElementTypeOverride",
			EditConditionHides))
	EPCGUtilsDynMeshSelectionElementType SelectionElementType = EPCGUtilsDynMeshSelectionElementType::Triangle;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

#if WITH_EDITOR
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** Invert Selection flags the placed node's title. */
	virtual bool IsNodeTitleInverted() const override { return bInvertSelection; }
	/**
	 * The element domain this node outputs, as a title glyph. As a Selection: its Element Type, when the node lets
	 * the user choose one. As a Selector: its Selection Domain, when the node shows that setting (Auto is no glyph,
	 * since the consumer decides). Nothing when the node has no user-facing domain setting.
	 */
	virtual FString GetNodeTitleDomainGlyph() const override;
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override;
#endif

protected:
#if WITH_EDITOR
	/** Centralized palette formatting for one canonical query name in both public representations. */
	static TArray<FPCGPreConfiguredSettingsInfo> MakeRepresentationPresets(
		const FText& DisplayName, int32 SelectorIndex, int32 SelectionIndex);
	static bool ApplyRepresentationPreset(int32 PreconfiguredIndex, int32 SelectorIndex,
		int32 SelectionIndex, EPCGUtilsDynMeshSelectionRepresentation& OutRepresentation);
#endif

	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
#if WITH_EDITOR
	virtual void ApplyDeprecationBeforeUpdatePins(
		UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
		TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif
	virtual TArray<FPCGPinProperties> InputPinProperties() const final;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

	/** Non-mesh operands used to configure this selection query, such as points, targets, or child selectors. */
	virtual TArray<FPCGPinProperties> SourceInputPinProperties() const { return {}; }

	/** Whether this selector can usefully test more than one element type, and so shows Selection Domain. */
	virtual bool ExposesSelectionDomain() const { return false; }

	/** Domain requested when the Selection representation is materialized. */
	virtual UE::Geometry::EGeometryElementType GetMaterializedElementType() const;
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectionSourceElement final : public IPCGElement
{
public:
	/** Selector materialization may initialize spatial queries that resolve PCG actor transforms. */
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext*) const override { return true; }
	virtual void DisabledPassThroughData(FPCGContext* Context) const override;

protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
