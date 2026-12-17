// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshDomainSelectionFactory.h"

#include "PCGUtilsDynMeshSelectionOperationBase.generated.h"

class UPCGDynamicMeshSelectionData;

UENUM()
enum class EPCGUtilsDynMeshSelectionOperationMode : uint8
{
	Selection UMETA(DisplayName="Selection (Materialized)"),
	Selector UMETA(DisplayName="Selector (Deferred)")
};

namespace PCGUtilsDynMeshSelectionOperationConstants
{
	inline const FName SelectionPin = TEXT("Selection");
	inline constexpr int32 SelectorPreconfiguredIndex = 1000;
	inline constexpr int32 SelectionPreconfiguredIndex = 1001;
}

/**
 * Shared settings base for operations that transform an existing selection.
 * The same node can either process materialized selection data or decorate an upstream selector.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGUtilsDynMeshSelectionOperationSettings
	: public UPCGUtilsDynMeshDomainSelectionFactoryProviderSettings
{
	GENERATED_BODY()

	friend class FPCGUtilsDynMeshSelectionOperationElement;

public:
	/** Choose whether this element emits a reusable deferred Selector or materializes a mesh-bound Selection. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings|Output",
		meta=(PCG_Overridable, DisplayName="Representation"))
	EPCGUtilsDynMeshSelectionOperationMode OperationMode = EPCGUtilsDynMeshSelectionOperationMode::Selection;

	/**
	 * Element type this decorator works in. Auto (default) works in the consumer's element type (as a Selection, the
	 * incoming Selection's type). Vertices, Edges or Triangles work in that type whatever the input is: the input is
	 * converted to it first (Allow Partial Inclusion says how), the decorator runs, and its result is converted to the
	 * consumer's type. Expand on Edges grows along edges even when a triangle selection comes in and a triangle
	 * consumer reads the result. As a Selection, a fixed type is also the output Selection's type.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, DisplayName="Selection Domain", EditCondition="bShowSelectionDomain", EditConditionHides,
			AutomaticDomain="Dynamic", AutomaticDomainTooltip="Auto: the element type is decided when the graph runs. As a Selector, this works in the element type of whatever consumes it; as a Selection, in the element type of the incoming Selection."))
	EPCGUtilsDynMeshSelectorDomain SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Auto;

	/** Set from ExposesSelectionDomain(); hides Selection Domain on decorators that have one intrinsic element type. */
	UPROPERTY(Transient)
	bool bShowSelectionDomain = true;

	virtual void PostInitProperties() override;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

	/** In Selector mode the Selector pin reads bound (gold) while a bound Selector is wired in, rule (yellow) otherwise. */
	virtual bool HasDynamicPins() const override;
	virtual FPCGDataTypeIdentifier GetCurrentPinTypesID(const UPCGPin* InPin) const override;

#if WITH_EDITOR
	virtual TArray<FPCGPreConfiguredSettingsInfo> GetPreconfiguredInfo() const override;
	virtual bool OnlyExposePreconfiguredSettings() const override { return true; }
	virtual bool GroupPreconfiguredSettings() const override { return false; }
	virtual void ApplyPreconfiguredSettings(const FPCGPreConfiguredSettingsInfo& PreconfiguredInfo) override;

	/** A fixed Selection Domain shows its glyph after the title (Auto shows none: the consumer decides). */
	virtual FString GetNodeTitleDomainGlyph() const override;
	virtual bool IsNodeTitleDecorationProperty(const FName& InPropertyName) const override;
#endif

protected:
	/** Whether Selection Domain is shown. False for a decorator whose output has one intrinsic element type. */
	virtual bool ExposesSelectionDomain() const { return true; }

	/**
	 * CreateDecoratorFactory, then the settings every decorator shares: Selection Domain (checked against what the
	 * decorator can work in, with an error naming the domain when it cannot).
	 */
	UPCGUtilsDynMeshSelectionFactoryData* CreateConfiguredDecorator(
		FPCGContext* InContext, const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const;

#if WITH_EDITOR
	/** Centralized palette formatting for one canonical operation name in both public representations. */
	static TArray<FPCGPreConfiguredSettingsInfo> MakeRepresentationPresets(
		const FText& DisplayName, int32 SelectorIndex, int32 SelectionIndex);
	static bool ApplyRepresentationPreset(int32 PreconfiguredIndex, int32 SelectorIndex,
		int32 SelectionIndex, EPCGUtilsDynMeshSelectionOperationMode& OutMode);
#endif

#if WITH_EDITOR
	virtual void ApplyDeprecationBeforeUpdatePins(
		UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins,
		TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

	/** Pins consumed only while this node is operating as a selector decorator. */
	virtual TArray<FPCGPinProperties> SelectorInputPinProperties() const PURE_VIRTUAL(
		UPCGUtilsDynMeshSelectionOperationSettings::SelectorInputPinProperties, return {};);

	/** Creates the one canonical decorator implementation around either a deferred or materialized child. */
	virtual UPCGUtilsDynMeshSelectionFactoryData* CreateDecoratorFactory(
		FPCGContext* InContext,
		const UPCGUtilsDynMeshSelectionFactoryData* ChildSelector) const PURE_VIRTUAL(
		UPCGUtilsDynMeshSelectionOperationSettings::CreateDecoratorFactory, return nullptr;);

	/** Output domain used when materializing this decorator. Most modifiers preserve their input domain. */
	virtual UE::Geometry::EGeometryElementType GetMaterializedOutputElementType(
		const UPCGDynamicMeshSelectionData* SelectionData) const;
};

class PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectionOperationElement final : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;

public:
	virtual void DisabledPassThroughData(FPCGContext* Context) const override;
};
