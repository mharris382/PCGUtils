// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"

#include "PCGUtilsDynMeshSelectionTypes.generated.h"

/** Public representation produced by a unified DynMesh selection element. */
UENUM()
enum class EPCGUtilsDynMeshSelectionRepresentation : uint8
{
	Selector UMETA(DisplayName="Selector (Deferred)"),
	Selection UMETA(DisplayName="Selection (Materialized)")
};

/**
 * Which element type a selector tests, independent of the element type that consumes it.
 * The selector tests that element type using that element's own data, then its result converts to the
 * consumer's element type with the usual conversion rules (Allow Partial Inclusion where the node has it, else
 * "any incident element").
 */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshSelectorDomain : uint8
{
	Auto UMETA(DisplayName="Auto",
		ToolTip="Test whatever element type consumes the selector: vertices for a vertex consumer, edges for Bevel Edges, triangles for Extrude. Selectors that only have a meaning on one element type test that type and convert."),
	Vertices UMETA(DisplayName="Vertices",
		ToolTip="Test vertices, then convert. Normal-based tests use the angle-weighted average of the vertex's face normals."),
	Edges UMETA(DisplayName="Edges",
		ToolTip="Test edges, then convert. Normal-based tests use the normalized average of the edge's face normals (the single face on a boundary edge); position tests use the edge midpoint."),
	Triangles UMETA(DisplayName="Triangles",
		ToolTip="Test triangles, then convert. Normal-based tests use the triangle normal; position tests use the centroid.")
};

/** A mesh element domain: the element type a selection holds, a Selector is evaluated in, or a node selects. */
UENUM(BlueprintType)
enum class EPCGUtilsDynMeshSelectionElementType : uint8
{
	Triangle,
	Vertex,
	Edge
};
