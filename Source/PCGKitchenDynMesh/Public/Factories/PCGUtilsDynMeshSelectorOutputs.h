// Copyright Max Harris

#pragma once

// Named Selector outputs (2026-12-08): a node declares the bound Selectors it can output; each one the user enables
// gets its own named output pin carrying one bound Selector. See Docs/PCGUtilsDynMesh.md, "Selection Outputs".
//
// Every output reads one region layer the node writes while it runs: an extended PolyGroup layer (int32 per face) whose
// values the node chooses. What an output selects is a rule over those face values (FPCGUtilsDynMeshLayerRule): faces with
// some values, or the edges where faces of two value sets meet (an interface), or the open edges of faces with some
// values. There are no edge or vertex layers in UE 5.8, so an edge output is always such a rule over face values.

#include "CoreMinimal.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Elements/Selections/PCGUtilsDynMeshSelectionTypes.h"
#include "Selections/GeometrySelection.h"

#include "PCGUtilsDynMeshSelectorOutputs.generated.h"

/**
 * The settings of one possible Selector output of a node, shared by every node that offers named Selection Outputs.
 * One row per output in the node's Selection Outputs group: a toggle and an optional tag. The pin label is fixed by the
 * node and cannot be renamed.
 */
USTRUCT(BlueprintType)
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectorOutputSettings
{
	GENERATED_BODY()

	/**
	 * Add this output's pin and emit its bound Selector on it. Changes the node's pins, so it is not overridable. Off by
	 * default: a node only shows the Selector pins you ask for.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selector Output")
	bool bEnabled = false;

	/**
	 * Optional tag added to the emitted Selector data, for advanced routing (Filter Data By Tag, merging several outputs on
	 * one wire). None (default) adds no tag. The pin itself is never renamed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selector Output", meta=(EditCondition="bEnabled"))
	FName Tag = NAME_None;

	/**
	 * The element type the emitted Selector is fixed to. Auto (default) is the type the output selects by itself: edges for
	 * a rim, loop or seam, triangles for a region of faces. The details panel shows that type as the selected one. Choosing
	 * another type makes the Selector test that type (a rim as its end vertices, a face region as its edges) whatever
	 * consumes it, and the consumer then converts the result to its own type. Not overridable: it describes the pin.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Selector Output", meta=(EditCondition="bEnabled", HideAutomaticDomainButton))
	EPCGUtilsDynMeshSelectorDomain Domain = EPCGUtilsDynMeshSelectorDomain::Auto;
};

/** What one term of a layer rule picks. */
UENUM()
enum class EPCGUtilsDynMeshLayerRuleTermKind : uint8
{
	/** Faces whose layer value is in Values. */
	Faces,
	/** Edges with a face whose value is in Values on one side and a face whose value is in OtherValues on the other. */
	Interface,
	/** Open edges (one face only) whose face has a value in Values. */
	OpenEdges
};

/** One term of a layer rule. A rule selects the union of its terms. */
USTRUCT()
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshLayerRuleTerm
{
	GENERATED_BODY()

	UPROPERTY()
	EPCGUtilsDynMeshLayerRuleTermKind Kind = EPCGUtilsDynMeshLayerRuleTermKind::Faces;

	/** Face values: the faces (Faces), one side (Interface), the face of the open edge (OpenEdges). */
	UPROPERTY()
	TArray<int32> Values;

	/** Interface only: the other side. Empty means any value not in Values (the border of the Values region). */
	UPROPERTY()
	TArray<int32> OtherValues;

	/**
	 * Edge terms (Interface, OpenEdges): in the Face domain, select the faces either side of the edge. Off: the term adds
	 * nothing in the Face domain (Boolean's Effected takes in the rim's edges and vertices but not the faces beyond it).
	 */
	UPROPERTY()
	bool bFacesInFaceDomain = true;

	bool IsEdgeTerm() const { return Kind != EPCGUtilsDynMeshLayerRuleTermKind::Faces; }
};

/**
 * What a named Selector output selects, as a rule over one region layer's face values. Read directly in every domain,
 * never converted from faces: a Faces term gives the faces, their edges or their corners; an edge term gives the edges,
 * their end vertices (plus the other corners of the faces either side with bAdjacentCornersInVertexDomain) or the faces
 * either side (see bFacesInFaceDomain).
 */
USTRUCT()
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshLayerRule
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FPCGUtilsDynMeshLayerRuleTerm> Terms;

	/** Edge terms, Vertex domain: also the other corners of the faces either side of each edge. */
	UPROPERTY()
	bool bAdjacentCornersInVertexDomain = false;

	/** Faces with any of Values. */
	FPCGUtilsDynMeshLayerRule& AddFaces(TArray<int32> Values);
	/** Edges between a face in Values and a face in OtherValues (empty: any value not in Values). */
	FPCGUtilsDynMeshLayerRule& AddInterface(TArray<int32> Values, TArray<int32> OtherValues, bool bFacesInFaceDomain = true);
	/** Open edges of faces with any of Values. */
	FPCGUtilsDynMeshLayerRule& AddOpenEdges(TArray<int32> Values, bool bFacesInFaceDomain = true);
	/** Every term of Other. */
	FPCGUtilsDynMeshLayerRule& Append(const FPCGUtilsDynMeshLayerRule& Other, bool bFacesInFaceDomain);

	/** Edge when every term is an edge term (an outline, a seam), else Face. What the output natively selects. */
	UE::Geometry::EGeometryElementType GetNaturalElementType() const;

	/** The selected element IDs of ElementType (vertex, edge or triangle IDs). Empty when Layer is null. */
	TSet<int32> Evaluate(const UE::Geometry::FDynamicMesh3& Mesh, const UE::Geometry::FDynamicMeshPolygroupAttribute* Layer,
		UE::Geometry::EGeometryElementType ElementType) const;

	/** Short text for the Summary and messages: "faces 1, 3 | edges 0 / 1 | open edges of 2". */
	FString Describe() const;

	void AddToCrc(FArchive& Ar) const;
};

/**
 * One Selector output a node is able to emit, as it declares it in UPCGUtilsDynMeshProcessBaseSettings::GetSelectorOutputs.
 * Not reflected: rebuilt from the node's settings whenever the base needs it (pins, execution, cache identity).
 */
struct PCGKITCHENDYNMESH_API FPCGUtilsDynMeshSelectorOutputDeclaration
{
	/** Stable identifier, never shown (tests, logs, the selector data). Usually the pin label without spaces. */
	FName Id = NAME_None;
	/** The pin label. Fixed by the node; saved graphs connect to it by this label. */
	FName PinLabel = NAME_None;
	/** The pin tooltip: exactly which elements the Selector picks and what invalidates it. */
	FText Tooltip;
	/** Where this output's toggle and tag live (normally a FPCGUtilsDynMeshSelectorOutputSettings member of the node). */
	const FPCGUtilsDynMeshSelectorOutputSettings* Settings = nullptr;
	/** False when the node's current configuration cannot produce this output (no pin is added even when enabled). */
	bool bAvailable = true;
	/** How it is computed: a rule over the node's region layer. */
	FPCGUtilsDynMeshLayerRule Rule;

	bool IsEnabled() const { return bAvailable && Settings && Settings->bEnabled; }
	FName GetTag() const { return Settings ? Settings->Tag : NAME_None; }
	UE::Geometry::EGeometryElementType GetElementType() const { return Rule.GetNaturalElementType(); }
};

/** Shared region-layer helpers used by the nodes that write layers and by Select | PolyGroup Edges. */
namespace PCGUtilsDynMeshLayerRules
{
	/**
	 * The values either side of an edge, read with GroupOf: true and both values for an edge with two faces, false (and
	 * OutSecond INDEX_NONE) for an open edge. Shared by Select | PolyGroup Edges and the layer rules so both read a border
	 * the same way.
	 */
	template<typename GroupOfFn>
	bool EdgeGroups(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID, GroupOfFn&& GroupOf, int32& OutFirst, int32& OutSecond);

	/** One side of the edge in A and the other in B (B empty: the other side is any value not in A). */
	PCGKITCHENDYNMESH_API bool IsBetween(int32 First, int32 Second, TConstArrayView<int32> A, TConstArrayView<int32> B);

	/**
	 * Writes a region layer: every face gets ValueOf(TriangleID) (0 for faces the node did not make). Adds the layer when the
	 * mesh has none of that name. Does nothing when LayerName is None.
	 */
	PCGKITCHENDYNMESH_API void StampLayer(UE::Geometry::FDynamicMesh3& Mesh, FName LayerName, TFunctionRef<int32(int32)> ValueOf);
}

template<typename GroupOfFn>
bool PCGUtilsDynMeshLayerRules::EdgeGroups(const UE::Geometry::FDynamicMesh3& Mesh, int32 EdgeID, GroupOfFn&& GroupOf, int32& OutFirst, int32& OutSecond)
{
	const UE::Geometry::FIndex2i Triangles = Mesh.GetEdgeT(EdgeID);
	OutFirst = GroupOf(Triangles.A);
	if (Triangles.B == UE::Geometry::FDynamicMesh3::InvalidID)
	{
		OutSecond = INDEX_NONE;
		return false;
	}
	OutSecond = GroupOf(Triangles.B);
	return true;
}
