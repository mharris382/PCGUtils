// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Selections/PCGDynMeshPolygroupSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsDynMeshSelectorOutputs.h"

#include "PCGUtilsDynMeshResultSelectionFactory.generated.h"

struct FPCGContext;
struct FPCGPinProperties;
class UPCGSettings;

/**
 * A Selector that came out of a node together with the geometry it describes (a topology node's Result pin), as
 * opposed to a pure rule such as Select | By Normal that has not met a mesh yet.
 *
 * A child of the DynMesh Selector type, so its wire plugs into every Selector pin exactly as before. It exists so the
 * pin can be coloured differently (a bound selection reads apart from a rule) and so inspecting it can show the
 * selection on the meshes it came with. See Docs/PCGUtilsSelectors.md, "Debugging selections and Builders".
 */
USTRUCT(meta=(PCG_DataTypeDisplayName="DynMesh Selector (Bound)"))
struct FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo : public FPCGUtilsDynMeshSelectionFactoryDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PCGKITCHENDYNMESH_API);

	/** A bound Selector knows its mesh, so it converts to points: DynMesh | Bound Selector To Points goes in front of a Point pin. */
	PCGKITCHENDYNMESH_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType,
		TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override;
};

/**
 * What a topology node (Extrude, Inset, Bevel, ...) emits on its Result pin: the By PolyGroup rule that picks its
 * result region, plus the data that node emitted on its main output, kept for display only.
 *
 * Selection behaviour is exactly the PolyGroup Selector's: this class adds no evaluation code, so a consumer cannot
 * tell it from the plain rule. BoundTargets never enters the cache identity and is never read while evaluating: it
 * only lets the editor show the selection on the meshes (or Builders) it was produced with.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshResultSelectionFactoryData : public UPCGDynMeshPolygroupSelectionFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo)

	/**
	 * The producing node's main outputs in output order: DynMesh data, DynMesh Selection data, or Builders. Display
	 * only (inspection and debug); not part of the cache identity, not a data dependency, never used to select.
	 */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGData>> BoundTargets;
};

/**
 * A rule Selector paired with the mesh (or Builder) it was bound to: what Select | Bind emits, and what AND / OR / NOT
 * and the Selector decorators (Expand, Contract, Select Connected, Select Boundary) emit when one of their inputs is
 * bound.
 *
 * Binding never changes what is selected. Evaluation is the wrapped rule's, run on whatever mesh the consumer hands
 * it, in the consumer's element type, with the rule's own Invert and Selection Domain: a consumer cannot tell a bound
 * Selector from its rule. BoundTargets is for display (inspect with A shows the solved selection on it) and for the
 * same-mesh check when bound Selectors are combined. It is part of the cache identity (by object identity, never by
 * hashing the mesh), so inspecting a downstream Selector after the mesh changes shows the new mesh.
 *
 * Stale: the display shows the rule on the bound mesh. A consumer working on a later version of that mesh (after an
 * Extrude, a Remesh, a weld) selects what the rule selects on that later mesh, exactly as the unbound rule would.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshBoundSelectionFactoryData : public UPCGUtilsDynMeshSelectionFactoryData
{
	GENERATED_BODY()

public:
	PCG_ASSIGN_TYPE_INFO(FPCGUtilsDynMeshBoundSelectionFactoryDataTypeInfo)

	/** The rule that selects. Never another UPCGDynMeshBoundSelectionFactoryData (binding unwraps first). */
	UPROPERTY()
	TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData> Inner;

	/** What it is bound to: DynMesh data or Builders (a DynMesh Selection is bound to its mesh). Display and checks only. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGData>> BoundTargets;

	/** The node that bound or composed it, for the Summary ("Bind", "AND", "Expand"...). */
	UPROPERTY()
	FString BoundBy;

	virtual bool SupportsDomain(const FPCGUtilsDynMeshSelectionDomain& Domain) const override;
	virtual bool SupportsSelectionDomain(UE::Geometry::EGeometryElementType ElementType) const override;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateOperationWithContextInternal(FPCGContext* InContext) const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

/** Bound Selectors: what they are bound to, and binding the output of a node that combines or decorates Selectors. */
namespace PCGUtilsDynMeshBoundSelectors
{
	/** True for a topology Result / region-layer Selector and for UPCGDynMeshBoundSelectionFactoryData. */
	PCGKITCHENDYNMESH_API bool IsBound(const UPCGUtilsDynMeshSelectionFactoryData* Selector);

	/** A DynMesh Selection stands for its mesh; DynMesh data and Builders for themselves; anything else is null. */
	PCGKITCHENDYNMESH_API const UPCGData* NormalizeTarget(const UPCGData* Target);

	/** What a bound Selector is bound to, normalized, without duplicates, in order. Empty for a rule. */
	PCGKITCHENDYNMESH_API TArray<const UPCGData*> GetBoundTargets(const UPCGUtilsDynMeshSelectionFactoryData* Selector);

	/** The rule inside a UPCGDynMeshBoundSelectionFactoryData; any other Selector is returned as it is. */
	PCGKITCHENDYNMESH_API const UPCGUtilsDynMeshSelectionFactoryData* Unwrap(const UPCGUtilsDynMeshSelectionFactoryData* Selector);

	/**
	 * The element type a Selector is about: its fixed Selection Domain, else what its rule is defined on (triangles for By
	 * Normal, edges for By Face Angle). AND / OR / NOT take it from their inputs, triangles first. Unset for a rule that
	 * tests any element type directly (In Bounds, By Distance).
	 */
	PCGKITCHENDYNMESH_API TOptional<UE::Geometry::EGeometryElementType> GetOwnElementType(const UPCGUtilsDynMeshSelectionFactoryData* Selector);

	/** "DynMesh 1234 (12 triangles)", "Builder (Box -> Extrude)": a target as the error messages and Summary name it. */
	PCGKITCHENDYNMESH_API FString DescribeTarget(const UPCGData* Target);
	PCGKITCHENDYNMESH_API FString DescribeTargets(TConstArrayView<const UPCGData*> Targets);

	/** Binds Rule (unwrapped first) to Targets. Allocates with PCGUtilsAsyncObjects, so callable from a worker. */
	PCGKITCHENDYNMESH_API UPCGDynMeshBoundSelectionFactoryData* Bind(FPCGContext* Context, const UPCGUtilsDynMeshSelectionFactoryData* Rule,
		TConstArrayView<const UPCGData*> Targets, const FString& BoundBy);

	/** One Selector on a combining node's input pin, with its index among that pin's inputs (for messages). */
	struct FInput
	{
		const UPCGUtilsDynMeshSelectionFactoryData* Selector = nullptr;
		int32 Index = INDEX_NONE;
	};

	/** Every Selector on PinLabel with its input index, in pin order. Non-Selector data is skipped (the reader logs it). */
	PCGKITCHENDYNMESH_API TArray<FInput> GatherInputs(const FPCGContext* Context, FName PinLabel);

	/**
	 * What a node that combines or decorates Selectors emits. No bound input: Composed, unchanged (a rule stays a rule).
	 * One or more bound inputs that share their targets: Composed is prepared and wrapped, bound to those targets. Bound
	 * inputs with different targets: an error naming the node, the pin, both input indices and both targets, and null.
	 */
	PCGKITCHENDYNMESH_API UPCGUtilsDynMeshSelectionFactoryData* BindComposition(FPCGContext* Context, UPCGUtilsDynMeshSelectionFactoryData* Composed,
		TConstArrayView<FInput> Inputs, FName PinLabel, const FString& NodeName);

	/**
	 * Whether any wire into InputPins comes from a pin whose current type is the bound Selector type. Lets a combining
	 * node show its output pin gold while a bound Selector is wired in (pin types follow connections, not executions).
	 */
	PCGKITCHENDYNMESH_API bool AnyIncidentEdgeIsBound(const UPCGSettings* Settings, TConstArrayView<FName> InputPins);
}

/**
 * Which part of a region layer a region-layer Selector reads. Each value is one category of one node's Selection
 * Outputs; the layer values it reads are listed on the node's layer-name setting.
 */
UENUM()
enum class EPCGUtilsDynMeshRegionLayerCategory : uint8
{
	/** Planar Cut, Cut: the outline the plane left (edges), their vertices, and the faces on both sides of them. */
	PlanarCutOutline,
	/** Planar Cut, Fill: the cap faces, with their edges and vertices. */
	PlanarCutCap,
	/** Boolean, Overlapping: the intersection rim (edges), their vertices, and the faces either side. */
	BooleanRim,
	/** Boolean, Effected: the faces the Boolean added, their edges and vertices, plus the rim. */
	BooleanEffected
};

/**
 * Values a Planar Cut writes to its region layer (one extended PolyGroup layer per node). Faces it did not make are 0.
 */
namespace PCGUtilsDynMeshPlanarCutLayerValues
{
	/** A face of the cap that fills the cut (Fill Holes on). */
	inline constexpr int32 Cap = 1;
	/** A kept face with an edge the cut left open (no cap there). */
	inline constexpr int32 OpenCutFace = 2;
}

/** Values a Boolean writes to its region layer. Faces from InA it did not touch are 0. */
namespace PCGUtilsDynMeshBooleanLayerValues
{
	/** A face that came from InB (for Subtract, the cavity walls). */
	inline constexpr int32 Operand = 1;
	/** A face from InA with an edge the Boolean left open as a cut boundary. */
	inline constexpr int32 OpenCutFace = 2;
	/** A face that fills a hole the Boolean opened (Fill Holes). */
	inline constexpr int32 HoleFill = 3;
	/** A face of a group a New PolyGroup operation made. */
	inline constexpr int32 NewGroup = 4;
	/** A face from InA that was cut and re-triangulated (Include Split Faces). */
	inline constexpr int32 SplitFace = 5;
}

namespace PCGUtilsDynMeshRegionLayers
{
	/** The extended PolyGroup layer called Name, or null. */
	PCGKITCHENDYNMESH_API const UE::Geometry::FDynamicMeshPolygroupAttribute* FindLayer(const UE::Geometry::FDynamicMesh3& Mesh, FName Name);

	/** The extended PolyGroup layer called Name, added (every face 0) when the mesh has none. */
	PCGKITCHENDYNMESH_API UE::Geometry::FDynamicMeshPolygroupAttribute* FindOrAddLayer(UE::Geometry::FDynamicMesh3& Mesh, FName Name);

	/**
	 * The elements of one category in one domain (vertex, edge or triangle IDs), read from the layer called LayerName.
	 * Empty when the mesh has no such layer.
	 */
	/** One category of a node's layer-backed Selection Outputs. */
	struct FOutput
	{
		bool bEnabled = true;
		EPCGUtilsDynMeshRegionLayerCategory Category = EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline;
		/** Category tag on the emitted Selector; None adds none. */
		FName Tag = NAME_None;
		bool bIncludeAdjacentVertices = false;
		/** Select with Rule instead of Category (what the category means can depend on node options). */
		bool bUseRule = false;
		FPCGUtilsDynMeshLayerRule Rule;
	};

	/**
	 * After a node has emitted its meshes: one region-layer Selector per enabled category on SelectorPin, reading
	 * LayerName, tagged with its category and the union of the mesh outputs' tags, with every DynMesh, DynMesh Selection
	 * or Builder output kept for display (BoundTargets). With bOnlyBuilderTargets only Builder outputs count (a legacy
	 * snapshot node, whose concrete results have their own Selectors). Nothing is emitted when there is no such output.
	 */
	PCGKITCHENDYNMESH_API void EmitSelectors(FPCGContext* Context, FName SelectorPin, FName LayerName, bool bOnlyBuilderTargets,
		TConstArrayView<FOutput> Outputs);

	/**
	 * Named Selection Outputs, for any node (process or creation): one gold output pin per enabled declaration, in order.
	 * Removes any pin of those labels first, so it can run at the end of each OutputPinProperties override.
	 */
	PCGKITCHENDYNMESH_API void AppendNamedOutputPins(TArray<FPCGPinProperties>& Pins, TConstArrayView<FPCGUtilsDynMeshSelectorOutputDeclaration> Declared);

	/**
	 * After a node has emitted its meshes: one bound region-layer Selector per enabled declaration on its own pin, reading
	 * LayerName with the declaration's rule, bound to every DynMesh, DynMesh Selection or Builder output already in the
	 * context (display only), tagged with the declaration's tag alone. SourceNode names the node in the Summary.
	 */
	PCGKITCHENDYNMESH_API void EmitNamedOutputs(FPCGContext* Context, TConstArrayView<FPCGUtilsDynMeshSelectorOutputDeclaration> Enabled,
		FName LayerName, const FString& SourceNode);

	PCGKITCHENDYNMESH_API TSet<int32> EvaluateCategory(const UE::Geometry::FDynamicMesh3& Mesh, FName LayerName,
		EPCGUtilsDynMeshRegionLayerCategory Category, UE::Geometry::EGeometryElementType ElementType, bool bIncludeAdjacentVertices = false);
}

/**
 * A Selection Output backed by a region layer (Planar Cut's Cut and Fill, Boolean's Overlapping and Effected). The node
 * writes one named extended PolyGroup layer while it runs, on a realised mesh and in a Builder chain alike, and this
 * Selector reads it on whatever mesh it is evaluated on. So it works in Builders, survives moves and any later edit that
 * keeps PolyGroup layers, and picks the same elements in both modes. A mesh without the layer selects nothing.
 *
 * Edges and vertices are read from the face values, never converted from faces: Cut and Overlapping in the Edge domain
 * are the exact outline or rim. Limits: Remesh and other nodes that regenerate PolyGroup layers lose the region; an edge
 * left open by the cut is told apart only by the face it borders, so with the cut left open, an edge that was already
 * open on a face touching the cut is selected too.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Selections")
class PCGKITCHENDYNMESH_API UPCGDynMeshRegionLayerSelectionFactoryData : public UPCGDynMeshResultSelectionFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EPCGUtilsDynMeshRegionLayerCategory Category = EPCGUtilsDynMeshRegionLayerCategory::PlanarCutOutline;

	/** Boolean Overlapping only: in the Vertex domain also the other corners of the faces touching the rim. */
	UPROPERTY()
	bool bIncludeAdjacentVertices = false;

	/**
	 * A named Selection Output (2026-12-08): select with Rule instead of Category. Every node output on its own pin uses
	 * this; Category stays for the combined legacy Selector pin of Planar Cut and Boolean.
	 */
	UPROPERTY()
	bool bUseRule = false;

	UPROPERTY()
	FPCGUtilsDynMeshLayerRule Rule;

	/** Display only (inspection Summary), not part of the cache identity: the node and the output pin that emitted it. */
	UPROPERTY()
	FString SourceNode;

	UPROPERTY()
	FName OutputLabel = NAME_None;

	/** What this Selector natively selects: edges for an outline, rim or seam, faces otherwise. Used to draw it. */
	UE::Geometry::EGeometryElementType GetNaturalElementType() const;

protected:
	virtual UE::Geometry::EGeometryElementType GetNativeElementTypeForDomainInternal(
		const FPCGUtilsDynMeshSelectionDomain& RequestedDomain) const override;
	virtual bool SupportsNativeElementTypeInternal(UE::Geometry::EGeometryElementType ElementType) const override;
	virtual TSharedPtr<FPCGUtilsDynMeshSelectionOperation> CreateNativeOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};
