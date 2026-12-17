// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshPointConversion.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Factories/PCGUtilsGeometryCollectionPointConversion.h"
#include "PCGSettings.h"
#include "Selectors/PCGVoxelSelector.h"

#include "PCGUtilsSettingsBase.h"
#include "PCGSelectorConversions.generated.h"

class UPCGUtilsDynMeshPointSelectorData;
class UPCGUtilsFactoryData;
class UPCGUtilsGeometryCollectionPointSelectorData;
class UPCGUtilsPointSelectorData;
class UPCGVoxelPointSelectorData;

/**
 * Base of the three Selector | To nodes: Selector | To Voxel, To DynMesh and To GC. Each takes Selectors (the output
 * of any Selector | node) and puts out one selector of its domain per input, in input order, with the input's tags.
 *
 * This is where a selector that only knows points meets a domain, so the node holds the one thing that meeting
 * needs: Conversion, how the domain's elements are shown to the selector as points. The PCG editor inserts the
 * right one of these when a Selector wire is dropped on a Voxel Selector, DynMesh Selector or GC Selection pin.
 *
 * Drawn compact, with the conversion arrow, like the engine's own conversion nodes.
 */
UCLASS(Abstract, BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors")
class PCGKITCHENSELECTORS_API UPCGUtilsSelectorConversionSettings : public UPCGUtilsSettingsBase
{
	GENERATED_BODY()

	friend class FPCGUtilsSelectorConversionElement;

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override;
	virtual bool CanUserEditTitle() const override { return false; }
#endif

protected:
	/** The output pin's label: the label the domain's own selector nodes give theirs. */
	virtual FName GetOutputPinLabel() const PURE_VIRTUAL(UPCGUtilsSelectorConversionSettings::GetOutputPinLabel, return NAME_None;);

	/** The output pin's type: the domain's own selector type. */
	virtual const FPCGDataTypeBaseId& GetOutputTypeId() const
		PURE_VIRTUAL(UPCGUtilsSelectorConversionSettings::GetOutputTypeId, return FPCGDataTypeInfo::AsId(););

	/** False, with the exact failed setting logged on the graph, when this node's settings cannot be used. Checked once per run. */
	virtual bool ValidateSettings(FPCGContext* InContext) const { return true; }

	/** The domain's selector holding Selector and this node's conversion settings. Invert comes from the selector. */
	virtual UPCGUtilsFactoryData* WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const
		PURE_VIRTUAL(UPCGUtilsSelectorConversionSettings::WrapSelector, return nullptr;);

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/**
 * Selector | To Voxel: a Selector as a Voxel Selector, for the Selector pin of Voxel | Pattern, Extrude, Compress or
 * Offset Surface.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Convert Conversion To Voxel Cell Cells"))
class PCGKITCHENSELECTORS_API UPCGSelectorToVoxelSettings : public UPCGUtilsSelectorConversionSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorToVoxel"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** How a voxel cell is shown to the selector as a point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGVoxelPointConversion Conversion;

protected:
	virtual FName GetOutputPinLabel() const override;
	virtual const FPCGDataTypeBaseId& GetOutputTypeId() const override;
	virtual UPCGUtilsFactoryData* WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const override;
};

/** Selector | To DynMesh: a Selector as a DynMesh Selector, for any DynMesh Selector pin. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Convert Conversion To DynMesh Dynamic Mesh Vertex Edge Triangle Face"))
class PCGKITCHENSELECTORS_API UPCGSelectorToDynMeshSettings : public UPCGUtilsSelectorConversionSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorToDynMesh"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** How DynMesh vertices, edges and triangles are shown to the selector as points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsDynMeshPointConversion Conversion;

	/**
	 * The DynMesh Selector's Priority: where several selectors share a pin, the one with the higher Priority is
	 * tested first. It never changes what is selected.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

protected:
	virtual FName GetOutputPinLabel() const override;
	virtual const FPCGDataTypeBaseId& GetOutputTypeId() const override;
	virtual bool ValidateSettings(FPCGContext* InContext) const override;
	virtual UPCGUtilsFactoryData* WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const override;
};

/** Selector | To GC: a Selector as a GC Selection (pieces only, never clusters), for any GC Selection pin. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector Select Convert Conversion To GC Geometry Collection Piece Pieces Bone Bones Fracture"))
class PCGKITCHENSELECTORS_API UPCGSelectorToGCSettings : public UPCGUtilsSelectorConversionSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorToGC"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

	/** How GC pieces are shown to the selector as points. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	FPCGUtilsGeometryCollectionPointConversion Conversion;

protected:
	virtual FName GetOutputPinLabel() const override;
	virtual const FPCGDataTypeBaseId& GetOutputTypeId() const override;
	virtual bool ValidateSettings(FPCGContext* InContext) const override;
	virtual UPCGUtilsFactoryData* WrapSelector(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector) const override;
};

class PCGKITCHENSELECTORS_API FPCGUtilsSelectorConversionElement final : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;

public:
	/** Inputs reach the node as they are, so an input that is not a Selector is named by its real class. */
	virtual bool SupportsBasePointDataInputs(FPCGContext* Context) const override { return true; }
};

namespace PCGUtilsSelectorConversions
{
	/**
	 * The one place a Selector becomes a domain's selector: used by the Selector | To nodes and by a Selector | node
	 * whose Domain is set (the inline conversion). Each copies the selector's Invert into the domain's own invert
	 * flag, so the domain applies it once.
	 */
	PCGKITCHENSELECTORS_API UPCGVoxelPointSelectorData* WrapForVoxel(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector,
		const FPCGVoxelPointConversion& Conversion);

	/** SelectionDomain Auto tests the consumer's element type; a fixed one tests that type and converts the answer. */
	PCGKITCHENSELECTORS_API UPCGUtilsDynMeshPointSelectorData* WrapForDynMesh(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector,
		const FPCGUtilsDynMeshPointConversion& Conversion, int32 Priority,
		EPCGUtilsDynMeshSelectorDomain SelectionDomain = EPCGUtilsDynMeshSelectorDomain::Auto, bool bAllowPartialInclusion = true);

	PCGKITCHENSELECTORS_API UPCGUtilsGeometryCollectionPointSelectorData* WrapForGC(FPCGContext* InContext, const UPCGUtilsPointSelectorData* Selector,
		const FPCGUtilsGeometryCollectionPointConversion& Conversion);

	/**
	 * False, with the exact failed invariant logged ("<NodeTitle>: <PropertyPath> is <value>; expected a value from 0
	 * to 1."), when Match is At Least Fraction and Fraction is outside 0 to 1.
	 */
	PCGKITCHENSELECTORS_API bool CheckMatchFraction(FPCGContext* InContext, const FText& NodeTitle, const FText& PropertyPath,
		EPCGUtilsElementPointMatch Match, double Fraction);

	/**
	 * Registers "Selector -> Selector | To Voxel / To DynMesh / To GC" for the three domain selector pin types, so
	 * the PCG editor inserts the node when a Selector wire is dropped on one of those pins, and "Painter -> Selector |
	 * By Painter" for the Selector pin. Called by the module at startup; idempotent.
	 */
	PCGKITCHENSELECTORS_API void RegisterConversions();

	/** Removes what RegisterConversions added. Called by the module at shutdown. */
	PCGKITCHENSELECTORS_API void UnregisterConversions();
}
