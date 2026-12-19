# PCGUtilsDynMesh

`PCGUtilsDynMesh` is the PCG-native DynMesh processing layer in PCGUtils. It is intended to be more than a set of
Geometry Script wrappers: it provides a consistent graph contract for mesh ownership, selections, reusable
selectors, domains, coordinate spaces, and operations that Geometry Script only exposes for complete meshes.

## Goals

1. Make DynMesh workflows feel native to PCG, including flexible typed pins, overrides, graph composition, and
   consistent transitions between PCG world space and DynMesh local space.
2. Expose Geometry Script's mesh-processing surface comprehensively through PCG.
3. Offer useful procedural operations Blender has when no Geometry Script equivalent exists, written from their
   documented behaviour. Blender's source is GPL and is never translated or copied into this plugin.
4. Make practically every operation selection-aware unless applying it to only part of a mesh is semantically
   invalid.

## Unified process contract

`UPCGUtilsDynMeshProcessBaseSettings` is the settings contract for nodes that process or query an existing mesh.
Its primary input accepts either:

- `UPCGDynamicMeshData`, representing the whole DynMesh; or
- `UPCGDynamicMeshSelectionData`, representing a materialized selection tied to its source DynMesh.

It also accepts a **Builder** (see [What a Builder is](#what-a-builder-is)). Most nodes give a Builder back. A node whose
settings need a real mesh (an `@Data` value, a Painter, a pairing by input order) and every query node read the Builder
as its mesh, at its own size, and give DynMesh data or their usual output.

It also exposes one optional `Selector` input. For a whole-mesh input, the selector materializes the effective
selection. For an incoming materialized selection, the selector is evaluated in the effective domain
and intersected with that selection.

`FPCGUtilsDynMeshProcessFunctions::ResolveInput()` is the common resolver for specialized/query executors.
`FPCGUtilsDynMeshProcessBaseElement` provides the default deep-copy-and-`ProcessMesh()` mutation executor.

**DynMesh | Copy Builders** preserves the Seeds input's dataset-wide `@Data` metadata on every per-seed
output. `Single` and `Per Builder` outputs preserve it when all realized seeds come from one Seeds dataset; when
several datasets are combined there is no unambiguous `@Data` value to inherit. Seed element-domain attributes
are not copied onto DynMesh data because they describe source points rather than the realized mesh.

Which Builders apply to which seeds is a caller decision, not a setting. `Realize` takes an optional
`FSeedBuilderFilter`; with no filter every Builder is evaluated for every seed, which is what makes several
Builders on the pin compose one compound shape. A filter narrows that pairing, and outputs it empties - a seed
that selected no Builder, a Builder no seed selected - are dropped rather than emitted as empty meshes. The
sibling `PCGUtilsPCGExInterop` plugin uses this for `DynMeshEx | Copy Builders`, which drives the filter from
PCGEx match rules. PCGUtilsDynMesh does not depend on PCGEx.

### What a Builder is

**A Builder is a finished mesh that carries fitting settings** (2026-12-18). It has its own size, and that is what the
preview shows. Fitting happens only when it is placed on something: Copy Builders (the seed's bounds) and Extrude Along
Path (each segment). There the whole mesh is scaled and aligned by the Fitting of the shape the chain started from, with
whatever a Builder | Refit changed. So a bevel or an inset stretches with the fit, as it would on any mesh.

A Boolean fits InB to InA and then counts as one mesh with InA's fitting. A Builder made of several Builders another way (Merge, Mirror Object, Retarget) has no single fitting: each part is placed
by its own and the parts are then combined.

A node in the chain sees the Builder's own mesh, before it is placed. So a Selector that compares with the world (In
Bounds or By Distance with points, world Z) sees the Builder at its own origin, not at a seed. To select by where a
Builder ends up, place it with Copy Builders first and select on the result.

In code, `UPCGUtilsDynMeshBuilderFactoryData` still holds the whole chain. `CreatePlacementOperation()` builds the chain
once at its own size and fits copies of that mesh (`GetCarriedFitting()`); `CreateOperation()` runs the chain again for
every seed with the first shape fitted before the nodes after it, so a bevel keeps its width. Nothing offers the second
way on new nodes. Copy Builders and Extrude Along Path nodes saved before 2026-12-18 use it and show it as **Rerun
Builder Chain (Legacy)** under Deprecated, so existing graphs keep their result; untick it to switch. Tests:
`PCGUtils.DynMesh.BuilderFinishedMesh.*`.

### Required selections and domains

The process base exposes **Require Selection**. A derived operation can also enforce the requirement by
overriding `RequiresSelection()`. Either materialized Selection data or a connected Selector satisfies it.
A bare DynMesh without either produces a graph warning and is skipped. Builder requirements are checked when
the Builder is evaluated, because its child may supply an active selection (only a child with Output Selection
Data on, or a legacy node, does). An explicit empty selection is valid
and means no work, not the whole mesh.

An operation with a native vertex, edge, or face domain overrides `GetRequiredSelectionDomain()`. Incoming
selections and selectors are converted centrally using Geometry Script-compatible inclusive conversion. Override
`AllowPartialSelectionDomainInclusion()` only when full incident-element inclusion is required.

### Inline Selectors (for node authors, 2026-12-11)

Some nodes are better with a filter of their own in the details panel: Bevel Edges' Filter By Face Angle is the first.
Do not write that filter into the operation. Build it as an ordinary Selector and return it from
`UPCGUtilsDynMeshProcessBaseSettings::CreateInlineSelectors(Context, OutSelectors)`; the base applies it everywhere
the Selector pin applies, and the operation only ever sees the already-filtered selection.

```cpp
bool UMyNodeSettings::CreateInlineSelectors(FPCGContext* InContext,
	TArray<TObjectPtr<const UPCGUtilsDynMeshSelectionFactoryData>>& OutSelectors) const
{
	if (!bMyFilter) { return true; }
	auto* Filter = PCGUtilsAsyncObjects::NewObject<UPCGDynMeshFaceAngleSelectionFactoryData>(InContext);
	Filter->Comparison = MyComparison;
	Filter->Priority = 1; // removes most elements, so it goes first
	if (!Filter->Prepare(InContext)) { return false; }
	OutSelectors.Add(Filter);
	return true;
}
```

| Rule | What the base does |
|---|---|
| Combining | Each inline Selector is ANDed with the incoming Selection data and the Selector pin. The selection keeps the order of the incoming selection or pin result, so an operation that walks its elements in order sees the same order it would without the filter. |
| Domain | The same effective domain as the pin Selector: `GetRequiredSelectionDomain()`, else Selector Evaluation Domain. With neither a required domain nor a pin Selector, incoming Selection data keeps its own domain and the inline Selectors are evaluated in that. |
| Bare mesh, empty pin | Still a selection: the operation gets the inline result, not "no selection". An empty result means no work, never the whole mesh. |
| Require Selection | Not satisfied by inline Selectors; it still needs Selection data or a Selector on the pin. |
| Several | Highest Priority first, equal priorities in the order returned. Each is still tested on every element, so Priority only sets the order today; it never changes the result. |
| Paths | The default executor, the `ResolveInput(InputData, Settings, Context)` overload (own-loop executors), `FPCGUtilsMeshTargetFunctions::CreateTarget(..., Settings)`, and deferred Builders, which capture them on the decorator (`InlineSelectors`, kept alive, in the cache identity; nothing is added for a node with none). `CreateDeferredBuilder` gathers them itself unless the caller passes them. The explicit-Selector `ResolveInput` overload takes them as a last argument, empty by default, so callers that do not pass them (the operand base, its Builder, Paint Vertex Color) ignore them. |
| Outputs | The Selected output still binds only the pin Selector. Output Selection Data in Preserve mode hands on the filtered selection. |
| Errors | A Selector that cannot be evaluated logs its own error, then the base adds that one of the node's own filters skipped the input. `CreateInlineSelectors` returning false fails the whole execution. |

Called on the game thread, once per execution by the default executor and once per input by the `Settings` overload,
with the node's settings after PCG overrides. Coverage: `PCGUtils.DynMesh.BevelInlineSelector.*`.

## Geometry Script API shapes

| Geometry Script shape | PCGUtilsDynMesh execution |
|---|---|
| Whole-mesh and selection overloads | Dispatch to the appropriate overload using the resolved selection. |
| Optional selection/no-selection behavior | Pass the resolved selection and explicit no-selection policy. |
| Selection-only operation | Override `RequiresSelection()` and the required domain. |
| Whole-mesh-only operation | Operate through a Mesh Target handle and restore only the selected result domain. |

## Processes that produce topology

`UPCGUtilsDynMeshTopologyProcessBaseSettings` **inherits from the process base**. It adds a result-selection
contract; it does not implement a second mesh/Builder executor. Derived operations implement
`FPCGUtilsDynMeshTopologyOperation::Apply()` and report the result triangle IDs explicitly. The base then:

1. Replaces the active selection with those faces, bound to the processed mesh. That is what the node emits with
   `Output Selection Data` on, on a realised mesh and to the next node of a Builder chain alike; with it off neither
   mode hands a selection on (see "A Builder chain is wired exactly like the realised one" below).
2. Optionally records the result faces in a named PolyGroup layer with **Assign Result Polygroup** (below).
3. Optionally emits a reusable Selector on the **Result** pin, using the existing PolyGroup Selector and its
   domain adapter. **Output Result Selector** enables the layer while the Result pin is wired. Assign Result
   Polygroup defaults off. **Output Result Selector defaults on for new nodes whose result is a meaningful new region**
   (Extrude, Inset, Bevel, Extrude To Paths, Fill Holes) and **off on Subdivide** (2026-12-10), whose result is just the
   faces it was given. Nodes saved before 2026-12-09 load with it off unless they saved it on
   (`FPCGUtilsCustomVersion::SelectorOutputsOnByDefault`); nodes saved from then until `SelectorOutputsMeaningfulDefaults`
   load with it on unless they saved it off. No new node shows more than one bound Selector pin: the process base's
   **Selected** output is off by default too (`Docs/PCGUtilsSelectors.md`, "The Selected output").

**An unwired Result costs nothing (2026-12-09).** The result layer is written only while the Result pin is wired, or
when Result Polygroup Name is set (a name can be read by Select | By PolyGroup without a wire), or when Assign Result
Polygroup is on. That holds on deferred Builders too. Whether Result is wired is part of the node's cache identity
(`UPCGUtilsDynMeshProcessBaseSettings::GetOutputWiringCrc`, folded in by the element's `GetDependenciesCrc`), so wiring
it later re-runs the node. An unwired Result pin emits nothing, so inspecting it shows nothing: wire it first.
Coverage: `PCGUtils.DynMesh.SelectedOutput.UnwiredResultDoesNoWork`.

**Result faces keep their default PolyGroups (2026-12-07).** Recording the result writes only the named layer. The
default PolyGroups stay as the operation made them, so `Select | PolyGroup Edges` still finds every modelling edge
afterwards (an extrude's four side strips keep a group each, so their verticals stay borders). Before 2026-12-07
both options also merged every result face into one fresh default group. **Result Faces Share One PolyGroup**
(default off) brings that back; nodes saved before then with either option on load with it set, so they behave as
they did (`FPCGUtilsCustomVersion::ResultKeepsDefaultGroups`).

Measured on a 100 cm box (`PCGUtils.DynMesh.PolyGroupEdges.GroupLayoutSurvey` logs these):

| Node (on the box) | Groups of the new faces | PolyGroup Edges afterwards | Every crease a border? |
|---|---|---|---|
| Extrude Faces, top | cap a new group; each side strip its own | 20: 12 box + 4 new rim + 4 strip verticals (the 4 old rim edges stay, coplanar edge loop) | yes |
| Extrude, Border result, Result Faces Share One PolyGroup | strips merged into one | 16: the 4 strip verticals are lost | no (4 missed) |
| Inset Faces, top | inner face and each strip their own | 20: adds the inner outline and the 4 strip corners | yes |
| Bevel Edges [PolyGroup Edges] | each strip and corner its own | 48: every strip outline, no diagonal | yes |
| Planar Cut (defaults) | engine's groups; cut cap its own | 16 of 30 | yes |
| Boolean Subtract / Union (offset box) | each operand's groups, renumbered | 21 / 30 | yes |
| Mirror (defaults) | source's groups on both halves | 24 of 42 | yes |
| Array (Count 2) | each copy new groups | 24 (12 per copy) | yes |

The reusable Selector cannot capture a default numeric group ID: a deferred Builder has not allocated one yet,
and separate input meshes can allocate different IDs. The base therefore also records a named extended PolyGroup
layer, with `1` for result faces and `0` for other faces. **Result Polygroup Name** specifies this name; `None`
generates a name from the authoring node's object path, stable across PCG property overrides and saved-graph
reloads. A new or renamed/copied node has its own automatic name. Use an explicit name when referencing a region
from a separate **Select | By PolyGroup** node (set **Group Layer Name** to that name and **Group IDs** to `1`).

Reusing an explicit name replaces that region. Empty result regions clear the named layer and produce an empty
Selector result; there is no fallback to the highest group. The emitted Selector also selects nothing on
meshes that lack its named layer. One descriptor serves all outputs and all Builder seeds without owning a mesh.
The **Result** pin appears only while **Output Result Selector** is enabled (the default for new nodes). It keeps its Selector type
when `Out` becomes a Builder pin or an `@Data` distance disables Builder support. The toggle controls graph
layout and cannot be overridden during execution; enable it on the node before wiring its Result output.
It emits data only when a primary output was produced.

**Output pin type.** By default a process node's `Out` pin shows the type it will emit: purple Dynamic Mesh,
or DynMesh Selection when **Output Selection Data** is on, and a Builder pin when a Builder is wired in. This
applies even when nothing is connected and on nodes that cannot take Builders. Turn off **Show Concrete DynMesh
Output Pin Types** (Project Settings > Plugins > PCG Utils DynMesh) to get the old grey union pin back.

> **Output Selection Data is deprecated.** It is no longer offered on new nodes: the row sits under a
> `Deprecated` header and only shows on a node that already has it on. Existing graphs keep working. For new
> work use a node's Selection Outputs or a Selector.

This is a mesh-attribute region, not an arbitrary topology-history system. Surviving membership follows the
engine's attribute propagation through subsequent edits. Deleting faces removes them; operations that discard
or regenerate PolyGroup layers can lose the region. Automatic names change if the node/asset path changes.
Named regions are independent of default group IDs, so assigning a later default group does not erase an earlier
named region. Each retained region adds one extended integer PolyGroup layer.

### Extrude, Inset and Bevel

- **DynMesh | Extrude Faces** uses Geometry Script's underlying linear-extrude operation and options. Its result
  defaults to the extruded cap faces. Choose side faces or cap and border faces when needed. `Distance` is an
  input shorthand: a constant, or one value per input read from `@Data` (a path's `PathHeight`, say). In `@Data`
  mode Builder inputs are refused. See `PCGUtilsInputShorthands.md`.
  `Direction Mode` is `Fixed Direction` (default), `Average Face Normal` (one area-weighted normal per
  extruded area), or `Per Face Normal`: each face moves Distance along its own normal while the area stays
  connected, using the engine's shell offset (`SelectionTriNormalsAngleWeightedAdjusted`), so a box's top and
  side go up and out by the same amount and stay parallel. `Max Corner Stretch` (advanced, default 4) caps how far
  a vertex at a sharp fold may be pushed to keep that; past it those faces end up nearer than Distance. For
  separate prisms instead of a connected shell, use `Average Face Normal` with `Area Mode` Per Triangle or Per
  Polygroup. Direction Mode used to be Geometry Script's two-value enum; nodes saved before
  `FPCGUtilsCustomVersion::ExtrudePerFaceNormal` are migrated in PostLoad, under the same override-pin label.
  `Vertex Scale` (off by default) varies Distance per vertex from a vertex colour channel or a Painter on the
  optional `Painter` pin, in every Direction Mode; the cap then follows the per-vertex distances. With a Painter source
  a Builder is read as its mesh. See [Per-vertex amounts](PCGUtilsDynMesh/VertexValueModifier.md).
- **DynMesh | Inset Faces** uses the corresponding inset/outset operation, with inner faces as its default result.
  Border-only and combined results are also available. Negative distance outsets. UV Scale applies to the border.
  `Distance` is an input shorthand (default attribute `InsetDistance`); its old Geometry Script options struct is
  flattened into separate settings, as Extrude's was. `Vertex Scale` (off by default, 2026-12-10) varies Distance per
  vertex: the inset runs at the full distance and each inner vertex is moved back toward its source by the weight;
  weight 0 welds the ring shut there. See [Per-vertex amounts](PCGUtilsDynMesh/VertexValueModifier.md#inset-faces).
- **DynMesh | Extrude To Paths** separates the selected faces and joins them back with a strip, as the two nodes
  above do, but puts the separated rim on paths you supply instead of moving it along a direction or by a
  distance. Whether the result is an inset or an extrude depends only on where the paths are. `Matching` picks
  how rim and paths correspond:
  - **Rebuild** (default since 2026-12-11; nodes saved before load as By Shape) is the mode for path offsets. It
    does not fit a rim to one path. Each connected selected area takes every path that lies inside it (an inset) or
    around it (an outset), seen on the area's own plane; where several areas qualify (stacked areas), the one whose
    plane the path is nearest. The area's faces are removed and the area between its rim and the paths is filled
    by a constrained Delaunay triangulation of exactly the rim's vertices and the paths' points, with rim and path
    edges kept as edges. So every new edge joins two points that see each other across the gap, no edge crosses a
    path, short edges are preferred, no point is added, and one rim can end on any number of paths (an offset that
    pinches a neck gives two). Which side is filled is decided by crossing parity, so winding, point order and
    start do not matter and no attribute is needed to pair anything.
    `Iteration Attribute` (optional `@Data` int32 or int64, default `Iteration`, which is what PCGEx Clipper2
    Offset writes; a `Name:Value` tag is read when the attribute is missing) gives each path a level. The lowest
    level is joined to the rim, each higher level to the one below it, so an iterated offset becomes rings one
    inside the next. A path without it is level 0. `Fill Inside` (on) fills the area inside the last level (for
    an outset, the selected area itself); off leaves it open. An outset with Fill Inside on needs an open rim: where rim edges are joined to faces outside the selection each would get a third face, so that area is left untouched with a warning giving the count. Each ring is its own PolyGroup; the fill keeps the
    group the faces had. New faces take the area's majority material, normals of their own and UVs projected on
    the area's plane. Nothing inside the selected faces survives. Paths that cross the rim, each other or
    themselves on the plane cannot be filled: that area is left untouched and the log names it and the ring that
    failed. The area should be flat or nearly so, since it is triangulated on its average plane; the points keep
    their own heights, so levels may step up or down.
  - **By Shape** treats each path input as one closed outline: any point count, start, order or
    winding, and no attributes. Each rim loop of the selection (an area with a hole has two) takes the outline
    nearest it in shape (mean distance both ways), closest pairs first; `Max Match Distance` (0 = any) bounds
    that. Rim and outline are then walked round together: each rim vertex pairs with an outline corner, never
    going backwards, minimising total distance, with a cost of one average outline edge for two rim vertices
    sharing a corner. A few start corners are tried, because the corner nearest the rim's first vertex is not
    always its partner. The strip joins each rim edge to the run of corners between its ends, each corner
    fanning from the nearer rim vertex. Every outline corner becomes a vertex, so the result has exactly the
    outline's shape; this is what makes Clipper2 offsets and booleans usable as targets.
    `Inner Faces` decides what the selected faces become. **Keep Faces** keeps them: their rim vertices move onto
    the outline (vertices sharing a corner are spread along the outline beside it) and the other corners are
    split into the rim edges, so interior vertices, UVs and a shaped surface survive. **Refill From Path** cuts
    them out and fills the outlines flat (constrained Delaunay, even-odd so holes stay open); clean for a flat
    top, but there are no interior vertices. If the outlines cannot be triangulated (they cross), that area falls
    back to Keep Faces with a warning. Unmatched rim loops stay where they are; unused paths are logged.
    The geometry is in `Geometry/PCGUtilsDynMeshRimToPath.h` (no PCG dependency), covered by
    `PCGUtils.DynMesh.ExtrudeToPaths.ByShape.*`.
  - **By Vertex ID** is the original one-for-one mode: points are matched to rim vertices by vertex ID
    (`Vertex Index Attribute`), so the round trip is `DynMesh | Selection To Paths` with `Output Vertex Index`
    on, any path nodes, then this node. A rim vertex no point names stays in place; points that name no rim
    vertex are ignored. Both are logged with counts. Nodes saved before By Shape existed
    (`FPCGUtilsCustomVersion::ExtrudeToPathsByShape`) load in this mode.

  `Interior Vertices` (Keep Faces and By Vertex ID) chooses whether vertices inside the rim stay (inset) or follow
  the rim's average move (extrude).
- **DynMesh | Bevel Edges** now reports the newly created bevel faces through the same base, replacing invalidated edge IDs.
  On a bare mesh it bevels every edge that passes Filter By Face Angle (every edge with the filter off, as nodes saved
  before 2026-12-11 load). It now supports result Selection data and a
  reusable Selector on its **Result** pin. `Bevel Distance` is a non-negative input shorthand (default attribute
  `BevelDistance`); a negative `@Data` value is an error, not clamped. `Vertex Scale` (off by default, 2026-12-10)
  gives each edge endpoint its own distance through the amount-clamp library; an endpoint at weight 0 has its edges
  omitted with a warning. See [Per-vertex amounts](PCGUtilsDynMesh/VertexValueModifier.md#bevel-edges).
- **Clamp Overlap** defaults on, including for existing Bevel nodes. Its **Clamp Mode** appears only while
  enabled. **Per Vertex** (default, replacing the old Regional behavior without changing its saved enum value)
  reduces only endpoints involved in a geometric conflict. It has no region radius or distance-based propagation;
  one end of an edge can keep the requested offset while the other is reduced. The solver first tries the smallest
  single-endpoint reduction that resolves each conflict, then tries to restore reduced amounts against the complete
  result. This is a local solve, not a proof of a globally optimal offset assignment.
  **Selection Island** uses one amount per connected selected-edge island; connections through unselected
  edges do not merge islands. **Whole Mesh** applies the smallest limit
  to the complete selection. Selection and face-angle filtering happen before islands are formed.
  The resolver measures the engine operation's offset motion, limits amounts before the first retained face/edge
  collapse with 1% clearance, and reduces offsets when the candidate introduces folds, degenerate generated faces or
  non-adjacent intersections. Chamfers, rounded profiles, per-mesh `@Data` distances and deferred Builders are
  supported. **Minimum Bevel Distance** (default `0.001` mesh units) sets the smallest positive offset to retain.
  In Per Vertex mode, an endpoint requiring less than this distance, or one unable to form valid positive-width
  geometry, causes only its incident selected edges to be omitted. The bevel is rebuilt from the original mesh
  with the remaining selection, avoiding coincident vertices or zero-area faces. A warning reports the omitted
  edge count. The minimum is a constant or a required non-negative numeric `@Data.MinimumBevelDistance` value;
  attribute mode requires realized meshes while clamping is enabled. It is ignored with Clamp Overlap disabled.
  If every edge is unusable, or the native operation cannot be resolved, the input passes through with an empty
  result selection and an explanatory warning. Disable **Clamp Overlap** to apply the requested distance directly.
  This is conservative geometric limiting, not a guarantee against every possible self-intersection (pairs
  sharing a vertex are excluded from the intersection query). Existing unrelated intersections are tolerated,
  including original shared point/edge contacts whose vertex IDs were separated by the engine's bowtie repair.
  New crossings beyond those original contacts are still rejected.
  The geometry-only `PCGUtilsDynMeshAmountClamp` library owns island resolution, endpoint limits and validation;
  `PCGUtilsDynMeshBevelClamp` adapts the native bevel, rebuilds after omissions, and refreshes non-uniform
  normals/UVs. A real native Inset regression exercises the shared library.
  **Inset Faces does not yet expose Clamp Overlap**; its future adapter
  must honor the library's stable-topology/affine-motion contract, especially when projection or relaxation is on.
- **Filter By Face Angle** on Bevel Edges narrows its incoming edges using the geometric normals of
  each edge's two adjacent faces. **Face Normal Comparison** and its visual preview appear only when enabled.
  It uses the same normal-agreement control as **Select | By Normal**: the default **Degrees / Less or Equal /
  45 / Unsigned Comparison** keeps unsigned normal differences of at least 45 degrees (raw face turns from
  45 to 135 degrees). Opposite normals count as aligned. Flat triangulation edges
  are excluded. Boundary edges and edges incident to a degenerate face have no usable face pair and are excluded.
  An explicit selection that the comparison empties does no work; the filter never selects other edges instead.
  **On by default since 2026-12-11.** A new Bevel node no longer bevels the flat diagonals that split each quad: a
  default Bevel on a box still bevels its 12 edges (they turn 90 degrees), but on a 12-sided cylinder it now bevels
  only the two cap rims, because the 30 degree turns between side faces fail the 45 degree comparison. Lower the
  threshold or turn the filter off to bevel those too. **Old graphs do not change:** a node saved before then loads
  with the filter off, as it was saved (`FPCGUtilsCustomVersion::BevelFaceAngleFilterOnByDefault`); a node that had
  it ticked keeps it ticked. Constant thresholds also work in deferred Builder chains.
  Attribute mode reads a required numeric `@Data` threshold per realized mesh (default `@Data.FaceAngleThreshold`);
  missing or invalid values are errors, with no constant fallback. Copy Builders first for attribute thresholds.
  **Select | By Face Angle** exposes the same predicate independently in Selector and materialized Selection modes,
  with normal automatic conversion from native edges to vertex or face domains.
  **The filter is that Selector (2026-12-11).** Bevel builds a By Face Angle Selector from Face Normal Comparison
  (Fold Any) and hands it to the process base as an inline Selector (see "Inline Selectors" under Unified process
  contract), which ANDs it with the incoming selection and the Selector pin before the bevel runs. The bevel
  operation has no filter code of its own any more. Every result is the same as before, element for element
  (`PCGUtils.DynMesh.BevelInlineSelector.*` compares the two). One thing reads differently: a missing or invalid
  `@Data` threshold now reports the Selector's error (`Select By Face Angle: Face Normal Comparison threshold ...`)
  followed by "one of the node's own filters ... could not be evaluated", without the input number the old
  `Bevel Edges input N:` prefix gave. The input is still skipped and the other inputs still run.
- **Filter By Edge Length** (2026-12-10, off by default) removes selected edges too short to take the requested bevel,
  before Clamp Overlap runs. Without it, a few short edges in the selection make the clamp shrink the bevel at their
  corners in Per Vertex mode, and across their whole island or mesh in Selection Island / Whole Mesh mode. Length is
  measured along each **run** of selected edges, the span `FMeshBevel` turns into one strip: a run continues through a
  vertex where exactly two selected edges meet, unless that vertex is a PolyGroup corner (the bevel's own corner rule),
  and stops everywhere else. A tessellated rim or an edge split into pieces is one long run, and a closed loop without a
  corner is never removed. A run is kept when its length is at least **Minimum Length Factor** (default 2) times the
  mean bevel distance at its two ends: Bevel Distance, or each end's own Vertex Scale distance. The default 2 is the
  length a bevel inset from both ends needs; raise it for acute corners, where the bevel reaches further along the edge.
  The filter runs after Filter By Face Angle and after Vertex Scale's zero-weight omissions. It reports nothing when it
  removes some runs (that is its purpose) and warns when it removes every selected edge. The factor is a constant or a
  required non-negative numeric `@Data.MinimumEdgeLengthFactor`; attribute mode reads a Builder as its mesh. There is no absolute
  length mode: the threshold is about whether an edge can hold this bevel, so it follows the distance (and @Data or
  Vertex Scale changes to it), where a fixed length would go stale whenever the distance changes.

Extrude and Inset enable **Require Selection** by default; Bevel leaves it off for compatibility (its Filter By Face
Angle does not count as a selection for Require Selection). All three accept
DynMesh, Selection and Builder inputs and the optional Selector. The shared resolver converts input selection
domains and intersects incoming Selection data with an explicit Selector. Empty effective selections are no-ops.
Geometry Script group options remain available on Extrude/Inset; shared result grouping takes precedence for the
chosen result faces when enabled. Directions and distances use the mesh's coordinate space.

To author **Select Up Face → Extrude → Inset → Extrude** with concrete meshes:

1. Connect an upward normal Selector to the first Extrude's `Selector` input, and the mesh to `In`.
2. Enable **Output Result Selector** on the first Extrude and Inset. Keep `Out` as DynMesh if downstream nodes
   require full mesh data.
3. Connect each node's `Out` to the next node's `In`, and its `Result` pin to the next node's `Selector`.

Alternatively, enable **Output Selection Data** and chain those results directly. In Builder mode the same
operation settings and Selector wiring work, while `Out` remains a Builder.

**A Builder chain is wired exactly like the realised one (fixed 2026-12-05).** Realising at the end gives the same
mesh as realising first and running the same nodes on the mesh: same triangles, PolyGroups and Result selections.
Inside a chain each node hands the next one only what it would emit on a realised mesh: the whole mesh, or its
selection when **Output Selection Data** is on. So the next node's Selector picks from the whole mesh, and to work on
the previous node's result faces you wire its **Result** pin into the next node's Selector, as in step 3. A topology
node that requires a selection (Extrude, Inset) and gets neither skips the seed with the usual warning, in both
modes. `PCGUtils.DynMesh.BuilderParity.*` runs every Builder-capable node both ways, singly and after each node
that reports result faces (`Tests/PCGUtilsDynMeshBuilderParity.h` is the reusable harness). One documented
exception: `Builder Local` space (Mirror, Array) is the Builder's own frame on a Builder but falls back to DynMesh
Local on concrete data, which has no Builder frame, so use DynMesh Local or Actor Local where both must agree. Copy Builders in Per Seed mode emits an empty mesh for a seed whose chain failed, where the
realised node emits nothing.

Before the fix the chain handed on the result faces (and a node's Selector-restricted selection) whatever Output
Selection Data said, and the next Selector intersected them: `Bevel Edges [By Normal] -> Delete Selection [By
Normal]` deleted only the matching bevel faces instead of every matching face. Nodes saved before
`FPCGUtilsCustomVersion::BuilderSelectionParity` keep that behaviour so existing graphs do not change: they load
with **Pass Selection On In Builders (Legacy)** ticked (a Deprecated row that shows only while ticked). Untick it to
get the realised-mesh result.

### Iterations (2026-12-08)

**Inset** and **Extrude** can run their operation several times in one node (Settings > Iterations). Pass 1 works on
the Selector's faces (or the input selection); every later pass works on the faces the previous pass made, named by the
node's **fed-back output**: Inset feeds back **Inner**, Extrude feeds back **Cap**. So Inset with **Iterations** 4 is the
same mesh as four Inset nodes chained Result to Selector (same faces and PolyGroups), without four nodes. The passes run
in place on one mesh inside the shared topology executor, so the realised node and a Builder chain run the same code.
**Iterations** 1 (the default) is the node as it always was. Bevel does not iterate and hides these settings.

| Setting | Meaning |
|---|---|
| Iterations | Passes to run (at least 1). |
| Amount Is | **Per Iteration** (default): each pass uses the node's amount (Inset Distance, Extrude Distance) times that pass's weight. **Total**: pass i uses `Amount * w_i / (w_1 + ... + w_N)`, so the passes together move exactly the amount. Weights summing to 0 with Total fail the node with an error naming the sum. |
| Variation | The weight `w_i` of each pass. **Constant** 1; **Multiplier** 1, M, M², ...; **Curve** the curve read at `i / (N - 1)` (first pass at 0, last at 1, one pass at 0; an empty curve is the flat line at 1). With Per Iteration the curve value is the pass's multiplier of the amount; with Total only its shape matters. |
| Multiplier / Curve | The Variation's value. **Curve** (2026-12-09) is drawn on the node by default (**Use Local Curve** on, a flat line at 1). Turn Use Local Curve off to read a **Curve Asset** instead; its override pin, `IterationCurve`, takes a Soft Object Path or String attribute, so a graph parameter, or a node that makes curve assets (transient ones included: they are found in memory before any load), can supply the curve. A reference that finds no Curve Float fails the node with an error naming the path; there is no fallback to the drawn curve. The values are read once, when the node runs, and travel with Builder chains. Older nodes load unchanged: drawn keys stay drawn, and a set External Curve becomes the Curve Asset. |
| Pass Transform | An inline transform (below) applied after every pass to the faces fed into the next one, at strength `w_i` (not divided by the sum, even with Total). |
| Write Pass Layer, Pass Layer Name | Optional output: an extended PolyGroup layer, int32 per face, None = `PCGUtils.Pass.<node path>`. 1 for faces the first pass made or moved, 2 for the second, ...; 0 for faces no pass touched. `Select \| By PolyGroup` on it picks one pass; `Select \| PolyGroup Edges` (Between Two Groups) the border between two passes. |
| Outputs Cover All Passes | See the named outputs table under Selection Outputs. |

The amount input shorthand still works: an `@Data` Distance is read per input first, then scaled per pass. The Result
pin, the result layer and every named output give the **last** pass. New faces get fresh default PolyGroups on every
pass, so each pass's sides stay distinct (`Select | PolyGroup Edges` finds every step).

**Stopping early.** Before each later pass the node checks there is something to work on. If the previous pass left no
fed-back faces, or an inset would collapse the inner faces (its distance reaches the shortest distance from the inner
faces' border centroid to their border, exact for squares, regular polygons and discs, an estimate for other shapes), it
stops, keeps the mesh of the last good pass and warns: `DynMesh | Inset Faces: stopped before pass 3 of 5: ... Kept the
mesh from pass 2.` The node does not fail.

**Extrude Vertex Scale with Iterations.** Each pass uses the same per-vertex values: a new cap vertex keeps the value of
the vertex it was split from, so a later pass gives the moved cap the same profile.

Which other topology nodes could iterate later (not enabled): **Extrude To Paths** (feed back the path caps), **Bevel**
(feed back Bevel Faces for nested bevels; the designer left it out). Fill Holes has nothing to feed back. Boolean, Planar
Cut and Array are not on the topology base (Array is already a repeat).

### Inline Transform (2026-12-08)

`FPCGUtilsDynMeshInlineTransform` (`Types/PCGUtilsDynMeshInlineTransform.h`) is a reusable offset / rotation / scale, not
an FTransform: **Offset**, **Rotation** and **Scale** each have **axis flags** (X, Y, Z of the Orientation frame; all three,
the default, is no constraint; a value on an axis that is off is ignored), plus a **Pivot**, a **Pivot Anchor** and an
**Orientation** (with a **Tangent Reference** for normal frames). It is off by default and costs nothing when off or when
its masked values change nothing. One shared function, `PCGUtilsDynMeshInlineTransforms::Apply`, moves the target
vertices (a face target moves the faces' corners, an edge target its edges' ends) one transform at a time, exactly, with
no FTransform composition, then recomputes the normals of every touched triangle as `DynMesh | Transform` does for a
partial transform.

| Pivot | Point rotation and scale act about | Blender |
|---|---|---|
| Median Point (default) | average of the selected vertices | Median Point |
| Selection Bounds | the anchor point in the selection's box, measured along the Orientation axes (0.5 = centre) | Bounding Box Center |
| Individual Origins | each connected island about the anchor in its own box | Individual Origins |
| DynMesh Bounds | the anchor in the whole mesh's box (with Actor Local, 0.5 is `DynMesh \| Transform`'s DynMesh Local pivot) | |
| Actor Local Origin | the mesh's own origin (the target actor's origin) | 3D Cursor at origin |
| World Origin | the world origin, through the target actor's transform | |
| Builder Local Origin | the Builder frame's origin; on realised data the mesh's bounds centre (DynMesh Local) | |

| Orientation | X, Y, Z | Blender |
|---|---|---|
| Actor Local (default) | the mesh's own axes | Global (mesh at the origin) |
| World | world axes, through the target actor's transform | Global |
| Builder Local | the Builder frame; on realised data Actor Local axes | |
| Normal | Z = area-weighted average normal of the whole selection; X = Tangent Reference flattened onto the face plane | Normal |
| Individual Normals | as Normal, per connected island | Local / Individual |

**Tangent Reference**: **Up** (mesh +Z; falls back to Forward on a face that faces up or down), **Forward** (mesh +X; falls
back to +Y), **Radial** (from the mesh's bounds centre to the selection's or island's centre). The brain dump's
`From Attribute` / `FromInput` pivots and `Active Selection` are not built. The Space terms are the plugin's
(`EPCGUtilsDynMeshTransformSpace`), and Builder Local means what it means for Mirror and Array; it is the one place the
two modes may differ (the documented Builder exception).

**Where it appears.**
- **Inline Transform** on Extrude, Inset and Bevel (Settings > Inline Transform, one expandable row, with Inline Transform Target below it while it is on): applied once after the operation (after
  the last pass). **Target** picks what it moves: **Result** (default, the Result pin's faces) or one of the node's
  Selection Outputs by pin name (Cap, Sides, Cap Rim, ... ). The output does not need to be enabled: the node writes the
  region layer for the transform and removes it again unless an output is enabled. One transform with a target dropdown
  keeps the panel small; use a second node for a second target. An unknown target fails the node with an error listing
  the choices. Boolean and Planar Cut are not on the topology base, so they do not have it yet.
- **Pass Transform** on iterating nodes (above).

- **DynMesh | Transform** (below) has the same Pivot, Pivot Anchor, Orientation and Tangent Reference as its own
  settings, resolved by the same function (`PCGUtilsDynMeshInlineTransforms::ResolveGroups`, which `Apply` also uses).

#### DynMesh | Transform (2026-12-14)

Moves, turns and scales a mesh, or only the vertices of a Selection or Selector.

| Setting | Default | Meaning |
| --- | --- | --- |
| Offset | (0, 0, 0) | Movement along the Orientation axes. Input shorthand: constant, or `@Data` Vector or number (default attribute `TransformOffset`). |
| Rotation | (0, 0, 0) | Roll about X, Pitch about Y, Yaw about Z of the Orientation frame, about the Pivot. Input shorthand: constant, or `@Data` Rotator (default `TransformRotation`). |
| Scale | (1, 1, 1) | Scale about the Pivot along the Orientation axes. Input shorthand: constant, or `@Data` Vector or number (default `TransformScale`). |
| Pivot | Actor Local Origin | Where Rotation and Scale are centred. The Pivot table above. Without a selection, Median Point, Selection Bounds and Individual Origins use the whole mesh (Individual Origins: each connected island). |
| Pivot Anchor | (0.5, 0.5, 0.5) | Shown for the three bounds pivots. |
| Orientation | Actor Local | Which way X, Y and Z point. The Orientation table above. |
| Tangent Reference | Up | Shown for Normal and Individual Normals. |
| Fix Orientation For Negative Scale (advanced) | on | Whole mesh only: flips the triangles when Scale mirrors the mesh. |
| Recompute Selection Normals (advanced) | on | Partial transforms: recomputes the normals of triangles touching a moved vertex. |

Scale is applied first, then Rotation, then Offset, all in the frame Pivot and Orientation give. A whole-mesh
transform also moves the Builder frame; a partial or per-island one does not.

- **`@Data` reads are strict.** In `@Data` mode the attribute must be on every input: a missing attribute or a wrong
  type fails that input with an error naming the setting, the attribute and the input
  (`Scale (input 1): attribute 'TransformScale' was not found in the input's @Data domain`). The constant is never used
  instead. Each of the three settings is checked and reported on its own. A value that is not a finite number fails
  the same way.
- **Builders.** With all three on Constant the node defers on a Builder input as before. With any of the
  three on `@Data` it reads a Builder as its mesh, which has no such attribute until a node writes one.
- **Exact scale in a turned frame.** A non-uniform Scale along turned axes (Orientation Normal, World on a rotated
  actor, Builder Local on a rotated seed) is applied vertex by vertex, as the Inline Transform does, and normals are
  recomputed. Every other case is one transform through Geometry Script, as before.
- **Normal orientation without faces.** On a closed mesh with no selection the face normals cancel out. The node
  warns and uses Actor Local axes.

**Saved graphs.** The node used to have one `Transform` and a `Space`. Nodes saved before
`FPCGUtilsCustomVersion::TransformDynMeshShorthands` are converted on load: the Transform becomes the three constants
and Space becomes the Pivot and Orientation that give the same result.

| Old Space | Pivot | Orientation | Notes |
| --- | --- | --- | --- |
| Actor Local | Actor Local Origin | Actor Local | Same result. |
| DynMesh Local | DynMesh Bounds, anchor 0.5 | Actor Local | Same result. |
| World | World Origin | World | **Single Transform (Legacy)** is switched on. |
| Builder Local | Builder Local Origin | Builder Local | **Single Transform (Legacy)** is switched on. On realised data both fall back as before: bounds centre, Actor Local axes. |

**Single Transform (Legacy)** (header Deprecated, only shown while on) keeps what the old node did in a turned frame:
it folded everything into one transform, so a non-uniform Scale acted along the mesh's own axes, not the frame's.
Untick it for the exact result. With a uniform Scale, or an actor or seed that is not turned, it changes nothing.
One case is not kept: World on an actor that is both rotated and non-uniformly scaled now pivots on the true world
origin, where the old node was slightly off.

Two override wires cannot be converted and are dropped with a log warning: a wire into the old `Transform` pin
(connect `Offset`, `Rotation` and `Scale` instead) and one into `Space` (connect `Pivot` and `Orientation`).
The override pins are `Offset`, `OffsetAttribute`, `Rotation`, `RotationAttribute`, `Scale`, `ScaleAttribute`,
`Pivot`, `PivotAnchor`, `Orientation` and `TangentReference`.

Coverage: `PCGUtils.DynMesh.Transform.*`.

#### Recipe: stepped dome with one Inset

1. Select the top face (`Select | By Normal`, Up) into **DynMesh | Inset Faces**, Distance 10.
2. **Iterations** 4, **Variation** Multiplier 0.75 (each ring narrower), or Curve for a hand-drawn profile.
3. **Pass Transform**: Enabled, Offset Z 10, Orientation **Normal**, Pivot Median Point, Scale 0.95 for a curved shoulder.
4. Optional: **Write Pass Layer** to pick each step later (`Select | By PolyGroup` on `PCGUtils.Pass.<node>`, ID 2).

The lift shrinks with the same weights (10, 7.5, 5.6, 4.2 cm), so the dome flattens towards the top.

### Mirror and Array modifiers

**One implementation each (2026-12-18).** The mesh work of Array and of Mirror lives once, in `PCGKitchenDynMeshCore`:
`PCGUtilsDynMeshArrayOp` (the copy placement maths for Count, Fit Length, Fit Bounds, Circle, Points and Spline, and
`AppendCopies` / `AppendSteppedCopies`, which append the copies, weld them and write the copy index) and
`PCGUtilsDynMeshMirrorOp` (the plane maths and `Apply`, which cuts and mirrors across one to three planes). Both are
plain functions on an `FDynamicMesh3` with no UObject, safe on worker threads. DynMesh | Array and DynMesh | Mirror
are the nodes for meshes in a graph, with an override pin on every setting; Modifier | Array and Modifier | Mirror are
the same operations as stackable modifiers (see `PCGUtilsComponentModifiers.md`), which also work on points and
splines. All four call the shared code, so a fix to either operation is made once. The Mirror Object pin is declared,
checked and read once too (`FPCGUtilsDynMeshMirrorObject`), and the Bounds Relative anchor rule is shared with
DynMesh | Plane Slice (`PCGUtilsDynMeshSpaceHelpers::BoundsAnchorCoordinate`). Parity is tested by
`PCGUtils.Modifiers.Parity.*`.

- **DynMesh | Mirror** mirrors across a plane expressed in Actor Local, World, DynMesh Local, or Builder Local
  space. It exposes Geometry Script's cut-side and seam-weld options. A selected triangle region is extracted,
  mirrored, and welded back; a Builder defers the same operation per seed.
  `Plane Placement` (the `EPCGUtilsPlaneTransformMode` enum Planar Cut uses) picks how the plane is given:
  **Explicit Transform** (default, the behaviour before 2026-12-03: `Mirror Plane` in `Space`) or **Bounds Relative**.
  In Bounds Relative the plane's normal is `Plane Axis` (X, Y, Z or their negatives, the enum Project Points uses),
  and it passes through the bounds box at `Plane Anchor` along that axis (Min, Center, Max, Custom fraction in
  `Plane Anchor Value`, or Pivot = the Space origin; the Justification enum), moved by `Plane Offset` along the
  normal. The box is measured in `Space` coordinates, axis-aligned in that frame: in Builder Local it is the
  Builder's own placed frame, so a rotated Builder mirrors about its own bottom, not the world's. `Bounds Source`
  picks what is measured when a selection is given: **Mirrored Region** (default, the selected triangles) or **Whole
  Mesh**. The cut removes the side the normal points to; to keep the side above a Z Min plane turn Flip Cut Side on
  (or use -Z with it off). A non-finite Plane Offset or Custom anchor value is an error naming the value, and the input
  is passed on unchanged. Coverage: `PCGUtils.DynMesh.Mirror.*`.
  - **Mirror Across X / Y / Z** (2026-12-18; Z on, X and Y off by default, which is the one plane the node always had).
    X and Y add the planes whose normals are the mirror plane's local X and Y axes, through the plane's origin. The
    planes are applied X, then Y, then Z, each to everything made so far and each with the cut and weld options, so two
    axes give four copies and three give eight. In Bounds Relative the plane's X and Y are the two axes of the bounds
    frame other than Plane Axis, through the bounds centre. With all three off the mesh is passed on unchanged.
  - **Auto Cut Side** (2026-12-18, off by default): with the plane cut on, each plane keeps the side that holds the
    centre of the mesh's bounds, whichever way its normal points (the Mirror modifier's Clip). Flip Cut Side is not
    read while it is on.
  - The node no longer calls Geometry Script's `ApplyMeshMirror`; `PCGUtilsDynMeshMirrorOp::Apply` does the same plane
    cut and `FMeshMirror` with the same tolerance, so one plane gives the same mesh as before.
- **Mirror Object** (Blender's Mirror modifier "Mirror Object"). Connect one data to the optional `Mirror Object` pin
  (after `In` and `Selector`) and the mesh is mirrored about that object. There is no setting for it (the Bounds
  Reference setting was removed 2026-12-12): whatever is connected is used, and with nothing connected the mesh is
  mirrored about itself, as above. The object is the space and the bounds for both placements:
  - **Explicit Transform**: Mirror Plane is typed in the object's frame (its rotation and origin; its scale only sizes
    its bounds).
  - **Bounds Relative**: Plane Axis, Plane Anchor, Plane Anchor Value and Plane Offset place the plane on the object's
    bounds, measured in its frame. Bounds Source is not used.
  One reference serves every input on `In`. Frame per reference:
  - **DynMesh** (DynMesh inputs): a DynMesh has no frame of its own, so `Space` gives the axes. Bounds Relative
    measures its vertices along `Space`, exactly as the mesh itself is measured (DynMesh data is target-actor-local, so
    both meshes are already in one space). Explicit puts the frame's origin at its bounds centre.
  - **Point** (DynMesh inputs): exactly one point. Its transform is the frame and its Bounds Min/Max the box, so its axes
    define the plane and `Space` is not used; a zero-size point is a plane through its position, like a Blender empty.
    It is brought from world to the mesh's space through the target actor transform
    (`PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform`, as the point selectors do), the normal by inverse
    transpose so scaled frames stay exact.
  - **Builder** (Builder or DynMesh inputs): the frame is the Builder's own placed frame, so its local axes define the
    plane and `Space` is not used (a Builder that reports no frame is measured along `Space`, like a DynMesh). For a
    **Builder input** the node stays deferred: nothing is realised when it runs, and the reference Builder is realised
    beside the mirrored Builder for each seed in Copy Builders (one extra build per seed). The reference is part of
    the Builder's CRC (role included, so swapping the two Builders changes it). For a **DynMesh input** (2026-12-12)
    the reference Builder is realised once when the node runs, as authored in Actor Local space, the way Realize
    Builders' No Seeds mode places it.
  Allowed pairs: DynMesh input with a DynMesh, point or Builder reference; Builder input with a Builder reference. A
  Builder input with a DynMesh or point reference is an error naming the pin and the data class, as are: more than one
  data on the pin, a point data without exactly one point, a Builder reference that cannot be realised, and a target
  actor whose zero scale leaves the point's plane no normal in the mesh's space (a zero scale on the point itself is
  fine: a flat point is still a plane along that axis; a negative scale flips the normal). On any of them every input
  is passed on unchanged. A Selection or Selector still narrows what is mirrored. With the cut and weld on, the result
  is closed with and without a Mirror Object (tested with a box and a 24-sided cylinder).
  *Graphs saved before 2026-12-12:* a node with something wired to Mirror Object that did not select it (Explicit, or
  Bounds Reference Self) now uses it; disconnect the wire to get the old result. With a Builder reference, Bounds
  Relative now always uses the Builder's own frame, where it used to need Space Builder Local.
  *Example: ears on a head.* Head Builder: `Builder | Sphere` (or Box) centred in the seed. Ear Builder: a small
  `Builder | Cylinder` justified to the seed's +X side, its Radius the ear size. `DynMesh | Mirror` with the ear on `In`
  and the head on `Mirror Object`, Plane Placement Bounds Relative, Plane Axis X, Plane Anchor Center, Apply Plane Cut
  off: the ear is copied to the head's -X side, and stays there as the head or ear size changes. Put both on one Realize
  Builders node to get the head and both ears per seed.
- **DynMesh | Array** supports five placement modes. **Circle** (2026-12-18) turns Count copies about `Circle Axis`
  through `Circle Center`, both in Space, spanning `Circle Total Angle`: at 360 the copies divide the ring evenly with
  no duplicate at the seam, and a smaller angle spreads them from the source to the last copy inclusive. **Count** combines Blender-style **Relative Offset** with a
  cumulative **Copy Transform**; **Points** places copies at point transforms; **Spline** samples tangent-oriented
  frames along a PCG spline; and **Fit Bounds** fills one oriented point bound. **Fit Bounds Perfectly** retains the
  copy count that fits at the requested step, then expands that step so the last copy reaches the opposite usable bound
  exactly. Point, spline, and bound inputs are snapshotted by value, so deferred Builders do not retain PCG data objects.
  - **Copy Transform** (2026-12-11) is the shared [Inline Transform](#inline-transform-2026-12-08) (Offset, Rotation,
    Scale with axis flags, Pivot, Orientation) and replaces the old absolute Constant Offset. It is applied once per
    copy, **cumulatively**: copy k (copy 0 is the unchanged source) is copy k - 1 scaled, then turned, about Pivot along
    Orientation, then moved by Offset along Orientation, then moved by Relative Offset. Translation, rotation and scale
    all compound: with Scale 0.8 the second copy is 0.8 of the first, which is 0.8 of the source; Rotation Yaw 15 turns
    each copy 15 degrees more than the one before.
  - **Pivot default: Selection Bounds, anchor 0.5**, the centre of each copy's own bounding box. The transform runs on
    the copy being made alone, so Median Point, Selection Bounds, DynMesh Bounds and Individual Origins all measure that
    copy, never the whole result. An upward Offset with Scale below 1 therefore gives
    concentric, shrinking copies stacked along the axis, evenly spaced (Relative Offset Z 1 stacks them end to end
    instead, see below); anchor (0.5, 0.5, 0) scales each copy about its
    own bottom instead. A fixed pivot (Builder Local Origin, Actor Local Origin, World Origin) gives Blender's Object
    Offset: the spacing shrinks and turns too, so a turning array spirals. **Orientation default: Builder Local**, the
    same frame as Space, so Offset turns with the seed as Relative Offset does. Copy Transform is on by default with
    identity values, and an identity transform gives exactly the mesh the node gave before.
  - **Relative Offset** follows the copies' size (2026-12-12). While Copy Transform does not scale, the step is Relative
    Offset x the source's bounds size in Space, the same for every copy. While it scales, each step is measured on the
    copy before it: on every axis with a Relative Offset, the new copy's bounds corner (Min for a positive offset, Max
    for a negative one, along Space's axes) lands Relative Offset x the previous copy's size from the previous copy's
    corner. So (0, 0, 1) with Scale 0.9 keeps every copy sitting on the one below, whatever the Pivot. An axis with no
    Relative Offset is left where Copy Transform put it. Copy Transform's Offset is added on top (a gap between copies),
    as Constant Offset was. Before this, a scaling array stepped by the source's size for every copy, so shrinking copies
    drifted apart; such graphs now give the end-to-end result.
  - A copy that turns or scales is built from the previous copy by `PCGUtilsDynMeshInlineTransforms::Apply` (exact for
    non-uniform scale in a turned frame), so its normals are recomputed; tangents are not updated. A negative Scale
    product mirrors the copy and its faces are flipped to keep pointing outward. A copy that only moves is placed with
    one transform per copy, as before.
  - **Fit Bounds** steps by Offset plus Relative Offset only; Rotation and Scale are ignored there with a graph warning.
  - **Fit Length** (2026-12-18, Count mode, off by default) makes as many copies as fit in `Fit Length` instead of
    Count: the source plus one copy for every whole step that fits, the step being the first copy's move measured in
    Space. A zero step keeps only the source, with a warning. More copies than Max Copies is an error and the input
    is passed on unchanged.
  - **Merge** (2026-12-18, off by default, every mode) welds open edges of the result that lie within `Merge Distance`
    of each other, so copies that touch become one shell.
  - **Write Copy Index** (2026-12-18, off by default) writes each triangle's copy number to the PolyGroup layer named
    by `Copy Index Layer Name` (default `ArrayIndex`, int32 per triangle; 0 is the first copy). The layer is added when
    the mesh has none of that name. With a selection, triangles outside the arrayed region hold 0 in a layer the node
    added.
  - Since 2026-12-18 the copies are appended by `PCGUtilsDynMeshArrayOp`, the code the Array modifier uses.
  - A non-finite Offset, Rotation, Scale or Pivot Anchor is an error naming the field.
  - **Example: a stack of rings.** `Builder | Torus` into DynMesh | Array, Count 4, Relative Offset (0, 0, 1), Copy
    Transform Scale 0.8 (and Rotation Yaw 20 to turn each ring). Each ring is 0.8 of the one below, centred on the
    same axis and resting on it.
  - **Saved graphs.** Nodes saved before `FPCGUtilsCustomVersion::ArrayInlineTransform` have their Constant Offset
    moved into Copy Transform's Offset on load, with the Orientation that matches their Space (World to World, Builder
    Local to Builder Local, Actor Local and DynMesh Local to Actor Local), and the mesh is unchanged. Constant Offset
    stays as an advanced, still-working property, **Constant Offset (Legacy)**, in Space, added to the step. A node
    whose `ConstantOffset` or `Space` override pin is wired is not moved (an override replaced the saved value), so the
    old override keeps feeding the same value.
  - Copy Transform's fields are overridable (`PCG_Overridable` on the struct gives each field its own pin: Offset,
    Rotation, Scale, Pivot, ...). They are captured into the deferred Builder operation and are part of its CRC.
  - Builder parity holds for unrotated seeds (tested with Space DynMesh Local and Orientation Actor Local). With a turned
    seed, a Builder Local Space, Orientation or Pivot differs on realised data by design (it has no Builder frame), as
    for Mirror.
  - Coverage: `PCGUtils.DynMesh.Array.CopyTransform.*`.

Both operations preserve mesh overlays, PolyGroups, material IDs, weight layers, and the DynMesh material list.
Their topology changes invalidate an incoming active selection. Builder Local falls back to the DynMesh bounds
center for immediate DynMesh inputs, as **DynMesh | Transform**'s Builder Local Origin pivot does.

### Plane Slice (2026-12-18)

**DynMesh | Plane Slice** cuts a mesh along one or more planes and keeps both sides. It is Geometry Script's
`ApplyMeshPlaneSlice`, and works like Blender's Bisect. **DynMesh | Planar Cut** removes one side of one plane; use
Plane Slice to keep both sides, to cut many planes in one node, or to cut at points.

`Plane Source` picks where the planes come from:

- **Single Plane** (default). `Plane Placement` is the enum Planar Cut and Mirror use: **Explicit Transform**
  (`Slice Plane` typed in `Space`, normal = its Z axis) or **Bounds Relative** (`Plane Axis`, `Plane Anchor`
  Min / Center / Max / Pivot / Custom with `Plane Anchor Value` 0..1 across the bounds, and `Plane Offset` along the
  normal), so the plane follows the mesh as its size changes.
- **Evenly Spaced**. Parallel planes along `Plane Axis`, starting from the bounds face the axis points away from
  (Z: the bottom, -Z: the top). `Distribution` is **Count** (`Slice Count` planes) or **Spacing** (one plane every
  `Spacing`). With **Fit Bounds** on (default), Count divides the extent into Slice Count + 1 equal slabs, and
  Spacing is adjusted to the nearest value that divides the extent exactly. With it off, planes sit one Spacing
  apart, the first one Spacing in from the start, and the last slab is what is left. `Start Offset` and `End Offset`
  move the two ends of the sliced extent in from the bounds (negative: beyond them).
- **Points**. Adds the required `Slice Points` pin (after `In`, before `Selector`). Each point is one plane: its
  position is the origin and `Point Normal Axis` of its rotation (default Z) is the normal. Points are in world
  space and are brought into the mesh's space through its target actor; turn `Convert To Local Space` off for points
  already in mesh space. `Point Matching` pairs point data with mesh inputs:
  - **N to N** (default): point data i slices mesh input i. A point data with no points leaves its mesh unsliced,
    selection included. A different number of point data and mesh inputs is an error naming both counts. Builder
    inputs are refused in this mode, as a Builder chain has no input order.
  - **N to 1**: exactly one point data slices every mesh. Any other number of point data is an error naming it.

`Space` (Actor Local, World, DynMesh Local, Builder Local) is the frame of typed planes and the axes the bounds are
measured along, as on Mirror and Array. Bounds are those of the geometry being sliced: the selected region when a
Selection or Selector narrows the node, the whole mesh otherwise.

What each plane does:

- `Keep` **Both** (default): Geometry Script's slice. The two sides are separated. `Gap Width` removes the mesh
  within that distance on each side of the plane (the gap is twice Gap Width, in mesh units; default 0.01),
  `Fill Holes` caps both cuts, `Hole Fill Material ID` sets the caps' material, `Fill Spans` also caps cuts that do
  not close into loops, and `UV World Dimension` scales cap UVs. These are every field of
  `FGeometryScriptMeshPlaneSliceOptions`, under their engine names.
- `Edges Only` (Keep Both): only inserts edges along the plane (`FMeshPlaneCut::SplitEdgesOnly`). The mesh stays
  connected; no gap, no fill.
- `Keep` **Positive Side** / **Negative Side**: removes the other side with `ApplyMeshPlaneCut`, the call Planar Cut
  makes (the positive side is the one the normal points to). Fill options apply; Gap Width does not. With several
  planes the result is what lies on that side of all of them, so a point data of planes clips a mesh to a convex
  region.

Planes are applied in a fixed order: evenly spaced planes from the start of the axis, point planes in point order.
`Max Slices` (advanced, 1000) caps the planes per mesh; going over is an error and the input is left unchanged.

**Selections.** The engine's plane cut cannot be limited to chosen triangles, so a Selection or Selector is
handled as Planar Cut handles it: the selected triangles are extracted, sliced and welded back into the untouched
mesh. Only the selected region is sliced.

**Slab PolyGroups.** `Write Slab PolyGroups` (off by default) writes, to the PolyGroup layer named by
`Slab PolyGroup Layer Name` (default `Slab`), the number of planes each face's centre is on the positive side of.
Parallel planes number the slabs 0, 1, 2... along the normal; `Select | By PolyGroup` with that layer picks one.

The output is the input mesh, changed: tags, metadata and the target actor are kept. The node runs in a Builder
chain (except Points with N to N) and its inputs run in parallel. It has no Cut / Fill selection outputs yet, and
`ApplyMeshIsoCurves` is not exposed. Coverage: `PCGUtils.DynMesh.PlaneSlice.*`.

### Fill Holes

**DynMesh | Fill Holes** closes open boundary loops with the engine operator behind Modeling Mode's
Mesh > Fill Holes tool (`FHoleFillOp`, ModelingOperators), so its five fill types (Triangle Fan, Polygon Ear
Clipping, Planar, Minimal, Smooth), *Remove Isolated Triangles*, *Quick Fill Small Holes* and the Smooth options
behave as they do in the tool. Loops are traced the way the tool traces them, including boundary spans that
bowtie vertices stop from forming simple loops. Fill UVs are projected at the tool's scale (one unit per largest
bounds dimension) and normals follow each hole's best-fit plane.

It is a topology node with an edge selection domain. With no selection it fills every hole, so it does not
require a selection like the other topology nodes. With a Selection or Selector, a hole is filled when any of its
boundary edges is selected; face and vertex selections are converted to edges first, so selecting the faces
around a hole selects that hole. The fill triangles are the result selection (Output Selection Data, Result
Selector, result PolyGroup). *Max Hole Edges* (0 = no limit) is not in the tool: it skips large loops, such as the
outer rim of an open surface. Holes the operator cannot fill stay open, with one warning per input giving the
count and the fill type. Builder inputs are supported. Coverage: `PCGUtils.DynMesh.FillHoles`.

### Voxel Wrap

**DynMesh | Voxel Wrap** (2026-12-11) replaces a mesh with a closed, watertight voxel approximation: Geometry Script's
*Apply Mesh Solidify (Voxel Wrap)*, the operation behind Modeling Mode's Voxel Wrap tool. Space whose generalized
winding number exceeds *Winding Threshold* counts as inside, so overlapping parts, small holes and
self-intersections melt into one solid. Its settings are Geometry Script's `FGeometryScriptSolidifyOptions`, shown
inline: grid sizing (cell size, or resolution along the longest bounds axis), *Custom Bounds* (mesh-local, like the
vertices; invalid means the wrapped faces' bounds), *Solid At Boundaries*, *Extend Mesh Bounds*, *Surface Search
Steps*, and *Thicken Shells* / *Shell Thickness* for open surfaces, which otherwise enclose no volume. The grid is
clamped to 256 cells per axis, as Geometry Script clamps it, unless
`geometry.GeometryScript.AllowUnclampedGridDimensions` is on; a clamp, a zero-size Custom Bounds and an empty
wrap each give their own warning, and the last two leave the mesh unchanged.

The node runs the same engine solver (`TImplicitSolidify`) on the operation's own `FDynamicMesh3` rather than calling
the Blueprint function, so no `UDynamicMesh` is allocated on a worker thread. It is a topology node with a face
domain and does not require a selection. With none, the whole mesh is wrapped and compacted. With a Selection or
Selector, only the selected faces are wrapped: they are removed and replaced by the closed wrap of themselves, and the
rest of the mesh keeps its triangles and IDs. The wrap is not welded to the rest (a closed solid has no border to
weld). Either way the mesh keeps its attribute layout (UV layers, material IDs, PolyGroup and weight layers) for
downstream nodes, but the wrap faces carry only per-vertex normals and the layers' defaults. The wrap faces are the
result selection. Builder inputs are supported. Coverage: `PCGUtils.DynMesh.VoxelWrap`.

**DynMesh | Voxel Morphology** (2026-12-18) is the same node with `Mode` on **Voxel Offset (Morphology)**: Geometry
Script's *Apply Mesh Morphology (Voxel Offset)*. `Morphology Options` is `FGeometryScriptMorphologyOptions`, every
field: `Operation` (**Dilate** grows the shape, **Contract** shrinks it, **Close** dilates then contracts, removing
small holes and sharp inner corners, **Open** contracts then dilates, removing small pieces and sharp outer corners),
`Distance` (mesh-local), `SDF Grid Parameters` (the distance field's grid), `Use Separate Mesh Grid` with `Mesh Grid
Parameters` (the output surface's own grid) and `Custom Bounds` (mesh-local). A Distance of 0 only rebuilds the
surface, as in Geometry Script; a negative Distance is an error naming the value (use Contract to shrink). The mode
runs `TImplicitMorphology` on the operation's own mesh and shares everything else with Voxel Wrap: the 256-cell
clamp and its warning, the selection rule (only the selected faces are replaced), the kept attribute layout, the
result selection and Builder support. The Solidify `Options` are not read in this mode, and `Morphology Options` is
hidden in Voxel Wrap mode. A node saved before this stays in Voxel Wrap mode. Coverage:
`PCGUtils.DynMesh.Morphology`.

### Hull (2026-12-18)

One node, four palette entries, for Geometry Script's containment library (`ContainmentFunctions.h`). Each replaces a
mesh with a hull of itself, and shows Geometry Script's own options struct for its function, with the same names.

| Palette entry | Geometry Script | Result |
| --- | --- | --- |
| **DynMesh \| Convex Hull** | `ComputeMeshConvexHull`, *Convex Hull Options* | The smallest convex solid that holds the vertices. |
| **DynMesh \| Swept Hull** | `ComputeMeshSweptHull`, *Swept Hull Options*, *Projection Frame* | The 2D convex outline of the vertices on the frame's XY plane, swept along its Z axis over the extent of the mesh. |
| **DynMesh \| Convex Decomposition** | `ComputeMeshConvexDecomposition`, *Convex Decomposition Options* | *Num Hulls* convex hulls that together approximate the mesh, as separate islands of one mesh (DynMesh \| Separate Islands splits them). Can be slow; the engine marks it experimental. |
| **DynMesh \| Oriented Box** | `ComputeMeshOrientedBox`, *Fit Oriented Box Options* | The fitted oriented bounding box as a box mesh: 8 vertices, 12 triangles, with normals and UVs. |

*Mode* on the placed node switches between them. *Projection Frame* and every position are in the mesh's own
coordinate space. *Append To Input* (off by default) adds the hull to the input as a separate island and keeps the
input's triangles and IDs; off, the output mesh is the hull alone, as Geometry Script's Hull Mesh is. The data keeps
its metadata, tags and materials either way; hull triangles read material ID 0 and have one normal per triangle
corner.

Selections follow Geometry Script where it has them. Convex Hull and Oriented Box hold the selected vertices (a
triangle or edge selection is converted to vertices), and Convex Hull's *Prefilter Vertices* is not used with a
selection. Swept Hull and Convex Decomposition take no selection in Geometry Script; here they run on the selected
triangles alone. A selection that selects nothing leaves the mesh as it is.

Where it differs from Geometry Script: a hull that cannot be computed (no vertices, or points all on one line or in
one plane) is an error naming the input and the element count, and that input is skipped; Geometry Script returns a
unit cube. *Num Hulls* below 1 is an error. The swept hull gets normals, which Geometry Script leaves out. An oriented
box that cannot be fitted falls back to the axis-aligned bounds of the vertices with a warning, as in Geometry Script.

The node runs the engine operators behind the functions (`FMeshConvexHull`, `FMeshProjectionHull`,
`FMeshSimpleShapeApproximation`, `FMinVolumeBox3d`) on the operation's own `FDynamicMesh3`, so inputs run in parallel
and no `UDynamicMesh` is allocated on a worker thread. Builder inputs are supported. Coverage: `PCGUtils.DynMesh.Hull`.

### Subdivide

**DynMesh | Subdivide** makes a mesh denser, flat (Uniform), curved (PN Triangles), only where selected (Selective), or
smooth (Catmull-Clark on the PolyGroup cage, Loop on the triangles; both through OpenSubdiv, editor only). Selective
fans the neighbouring faces so a partial selection never cracks; the other methods take the whole mesh or whole parts
and refuse a selection that cuts through a surface. See [Subdivide](PCGUtilsDynMesh/Subdivide.md).

## Whole-mesh processes with an operand

`UPCGUtilsDynMeshOperandProcessBaseSettings` extends the process base for two-input whole-mesh operations.
Its `InA`, optional `InB`, and `Out` pins share a single type: all DynMesh or all DynMesh Builder. Connecting
either input or the output constrains all three pins, including connected operand-process nodes. Mixed data
types are rejected at execution as well. This is an explicit selection exception: these solid operations do not
support partial mesh application, so there is no Selection input, Selector pin, or selection setting/override.

The base owns pairing, tag inheritance, validation, mesh duplication, and deferred Builder composition. Derived
nodes implement `CreateProcessOperation()` and read `Invocation.OperandMeshData`; operations never capture
the authoring context. The primary Builder is built first and the operand Builder is fitted to its bounds, with the primary Builder frame
retained. Active selections in child Builders do not scope the operation and are cleared after processing.

### DynMesh Merge

**DynMesh | Merge** turns everything on its `In` pin into one, as separate geometry in one mesh. Nothing is unioned,
cut or welded: overlapping parts stay overlapping. Use Boolean when the parts must become one solid.

- **DynMesh data in, one DynMesh out.** The result is a copy of the first input (its attributes and tags) with every
  other mesh appended. Materials are combined into one list, a shared material is listed once, and every triangle keeps
  its material.
- **Builders in, one Builder out.** The merged Builder holds the connected Builders in order. For each seed, every one
  of them is built against that seed with its own fitting, exactly as it would be alone, and the results are appended.
  Copy Builders and every other Builder consumer need no knowledge of it. The merged Builder's frame is the first
  Builder's frame, and no selection is passed on.
- **One kind at a time.** DynMesh data and Builders together are an error that states both counts. Realize the Builders
  first to merge them as meshes.
- One input is passed through unchanged.

A Refit after a Merge fits the merged result as a whole. To fit the parts separately, Refit them before the Merge.

### DynMesh Boolean

**In a Builder chain, InA is the frame and InB is fitted to it (2026-12-18).** InA's mesh, as it is, gives the bounding box;
InB is placed in that box by its own fitting settings (Scale To Fit, Justification, Padding, Orientation), and then the two
are combined. So a detail Builder with Scale To Fit Fill covers InA whatever size it was authored at. Every InB of a
sequence fits InA's original box, not the result so far. The result is one finished mesh that carries InA's fitting.
`Builder | To DynMesh`, the Builder preview and Copy Builders with Rerun Builder Chain (Legacy) on do the same. Before this,
InA and InB were each fitted to the seed. Planar Boolean works the same way; DynMesh inputs are never moved.
Test: `PCGUtils.DynMesh.BuilderFinishedMesh.BooleanFitsBToA`.

**DynMesh Boolean** mirrors the engine Boolean Operation's Geometry Script operations/options and A/B/Both tag
inheritance. Both meshes must already be in the same coordinate space (normally target-actor-local).

#### Which InB applies to which InA (2026-12-09)

**The node emits exactly one result per InA mesh**, and each result is its InA, mutated: InA's `@Data` attributes,
other metadata and target actor stay, and its tags stay (plus InB's tags, by Tag Inheritance Mode). An InA that no
InB applies to passes through by reference.

- **Every operation except Union** (Subtract, Intersection, Trim Inside/Outside, New PolyGroup Inside/Outside):
  each InA is combined with **every** InB, one after another in InB's input order. Subtract gives `A - B1 - B2`;
  **Intersection gives `A ∩ B1 ∩ B2`** (what is inside A and inside every InB), the reading of the engine's
  "Each A With Each B Sequentially" and of an n-ary intersection. For `A ∩ (B1 ∪ B2)` (what is inside any InB),
  union the InB meshes first (a Union with B1 on InA and the rest on InB) and intersect with the result. For
  **Subtract, Trim Inside and New PolyGroup Inside**, an InB whose bounding box misses an InA's is skipped for that
  InA: nothing of InA can be inside it, so it cannot change InA, and running the boolean anyway re-triangulates InA
  (FMeshBoolean does that even for a disjoint cutter). Both sides must be realised meshes; Builders are never skipped.
  For Intersection, Trim Outside and New PolyGroup Outside a disjoint InB is not skipped: it empties or regroups the
  whole of InA. One InA with three InB equals three chained single booleans; several InA with one InB is "each InA
  with that InB".
- **Union** adds InB's geometry, so each InB goes into **at most one** InA and the same geometry never appears in two
  results. With **one InA**, every InB is unioned into it, overlapping or not (a union with a disjoint mesh is a
  valid append). With two or more, **Union Matching** decides:
  - **First Overlapping** (default): each InB goes to the first InA, in InA's input order, whose axis-aligned
    bounding box overlaps the InB's (touching counts; empty meshes overlap nothing). An InB that overlaps no InA is
    not used, and one warning gives the count and the InB indices. Overlap is the bounds test only, not an exact
    surface test: a false positive only decides which InA an InB is appended to (still a valid union), an exact
    test costs a mesh/mesh query per pair, and an InB wholly inside an InA has no surface intersection to find.
    Builder inputs have no bounds before they are realised, so First Overlapping with two or more InA Builders is
    an error naming the count; use By Index or realise first.
  - **By Index**: InA[i] takes InB[i]. The counts must match; otherwise an error names both counts. (One InA still
    takes every InB.)
  - **Union Into Every Overlapping InA** (advanced, off, First Overlapping only): each InB goes into every InA its
    bounds overlap, the old add-to-everything behaviour for overlapping meshes. An InB that overlaps no InA is still
    unused.
- **Selection Outputs** keep working per result: the layer is written on each result an InB applied to; a
  passthrough InA has no layer, so its Selectors select nothing there. The legacy snapshot pin gives a passthrough
  InA empty Selectors, routed with the others.
- **Saved graphs.** Nodes saved before this change (`FPCGUtilsCustomVersion::BooleanOperandMatching`) load with
  **Pairing Mode (Legacy)** on, which shows the old `Mode` setting (and its override pin) and keeps its pairing where it
  made something other than a duplicate: Each A With Each B with equal counts of two or more (InA[i] with InB[i], every
  operation), Each A With Each B Sequentially (Union adds every InB to every InA), and Each A With Every B (one result
  per pair, N x M). The duplicate cases take the new rules even there: Each A With Each B with one InA and several InB
  (it emitted InA once per InB) and Union with several InA and one InB (it added that InB to every InA); a count
  mismatch, which was an error, now follows the new rules too. Untick Pairing Mode (Legacy) to use the new rules; new
  nodes hide Mode. Planar Boolean shares the operand base and still pairs by Mode.

| Inputs | Before (default Each A With Each B) | Now: non-Union | Now: Union |
| --- | --- | --- | --- |
| 1 InA : 1 InB | 1 result, A op B | same | same |
| 1 InA : N InB | **N results, A duplicated once per B** (the bug) | 1 result, A folded with B1..BN | 1 result, every B unioned into A |
| N InA : 1 InB | N results, each A op B | same | N results, B into the first A it overlaps (By Index errors: counts differ) |
| N InA : N InB | N results, A[i] op B[i] | N results, each A folded with every B | N results, each B into one A (First Overlapping or By Index) |
| N InA : M InB (N, M > 1, N != M) | error | N results, each A folded with every B | N results, First Overlapping; By Index errors |

- When `InB` supplies **no data**, every primary is passed through by reference with its original tags, including
  in B-only tag mode. No geometry work or Builder wrapper is created. This applies to every operation and pairing
  mode, so optional subtraction cutters do not require a graph branch.
- A **present empty mesh** still runs the selected Geometry Script operation. `Allow Empty Result` retains the
  engine default of false; enable it if a boolean should be allowed to erase the primary mesh. Invalid data or a
  failed Builder evaluation is an error/failure, not a missing operand to silently ignore.
- **Assign Operand Polygroup** (off by default, Union and Subtract only) assigns surviving operand faces to one
  fresh default-layer PolyGroup per operand application. For subtraction this identifies operand-derived cut
  faces. Polygroups label triangles, not individual vertices; downstream selections can convert domains. Existing
  primary groups are retained. No group is created if no operand faces survive. Automatic hole-repair faces use
  Geometry Script's normal repair behavior and are not guaranteed to be part of the operand group.
- **Self Union Operand** (off by default) applies Geometry Script self-union to each operand before the boolean,
  with overrideable self-union options. Group assignment runs afterward, including any self-union repair faces.
  Both conveniences prepare a private operand copy and never change shared upstream data.
- **Separate Operand Contributions** (off by default) is a structural switch: it replaces the single `Out` pin
  with `Out A` and `Out B`, and the node stops accepting Builder inputs (it reproduces the boolean directly, so
  it cannot defer). It is not a runtime override. One boolean still runs per pairing; its result is then
  partitioned by which operand each triangle came from. `Out A` is the InA-derived surface (for Subtract, the
  surviving InA shell); `Out B` is the InB-derived surface, including generated cut and cavity walls. Provenance
  is read from the boolean itself (`FMeshBoolean::TrackPerTriangleSourceMesh`), never from PolyGroups, so
  pre-existing groups on either operand have no effect on the split. Post-boolean hole-fill triangles are
  attributed to whichever operand owns the majority of their boundary loop's rim (ties go to InA); no result
  triangle is dropped. Every final triangle lands on exactly one of `Out A` / `Out B`. Single-mesh operations
  (`Trim*`, `New PolyGroup*`) and a missing InB put the whole result on `Out A` and leave `Out B` empty; an
  empty result with **Allow Empty Result** disabled passes InA through on `Out A`. Sequential folds report the
  partition for the last operand only. **Assign Operand Polygroup** is hidden in this mode — the split supersedes
  it. This mode runs immediately on concrete DynMesh data; the auxiliary `Out B` result travels the generic
  `FPCGUtilsDynMeshProcessOutcome::AuxiliaryMeshOutputs` channel, so it is a reusable secondary-output mechanism
  rather than a Boolean-specific one.

#### Selection Outputs: named Selector pins (2026-12-08)

A node that can say which elements it made offers **named Selection Outputs** (the **Selections** header, straight after Settings). Each
possible output is one row: a toggle beside its name, the element domain buttons (vertices, edges, triangles), and an
optional **Tag** inside the row's expander. The domain starts on the type the output selects by itself (edges for a rim,
triangles for a face region); choosing another fixes the emitted Selector to that type. Every enabled output adds **its own gold pin** (the bound
Selector type, `DynMesh Selector (Bound)`) carrying **one bound Selector** for all of the node's results, DynMesh or
Builder. Nothing is enabled by default, so a node that can output nine Selectors shows none until you ask, the way a
Houdini Bevel offers its output groups. The pin label is fixed by the node (saved graphs connect by it); the Tag is
for advanced routing (merging several outputs on one wire, Filter Data By Tag). A named output's Selector carries
only its own tag, never the mesh's tags.

Every output reads **one region layer** the node writes on its result while any output is enabled: an extended
PolyGroup layer, an int32 per face, named by **Selection Layer Name** (None: an automatic per-node name). What an
output selects is a rule over those face values (`FPCGUtilsDynMeshLayerRule`): faces with some values, the edges where
faces of two value sets meet (an interface), or the open edges of faces with some values. UE 5.8 has no edge or vertex
layers, so edge outputs are always rules over face values. Each output is read directly in every domain, never
converted from faces: a face output gives its faces, their edges or their corners; an edge output gives its edges,
their ends, or the faces either side. Because the layer travels with the mesh, the Selectors work in Builder chains
(realised later) and after a Transform. Limits: **Remesh** and other nodes that regenerate PolyGroup layers drop the
layer (the Selectors then select nothing); a **weld** that merges faces keeps one face's value; a mesh the node did not
run on (a passthrough) has no layer and selects nothing.

Inspect a named output with **A**: it is drawn on the node's result in its own element type (edges for an outline or
seam), and the Summary names the **Node**, **Output**, **Layer**, the **Layer Rule**, and the count per domain.

**DynMesh | Boolean** outputs (all exact; the layer values are listed below):

| Pin | Selects | Native | Notes |
|---|---|---|---|
| Overlapping | the intersection rim: edges between faces of different origin (InA, InB, hole fill, new group) plus edges left open | edges | The old Overlapping selector. **Include Adjacent Vertices** adds the off-rim corners of faces touching the rim (Vertex domain only). |
| Effected | faces from InB, hole fills, new-group faces, plus the rim's edges and vertices (not the faces beyond it) | faces | The old Effected selector. **Include Split Faces** adds InA's re-triangulated faces. Not offered for a Trim without Fill Holes. |
| InA Faces | every face from InA (untouched, split, or with an open cut edge) | faces | |
| InB Faces | every face from InB (Subtract: cavity walls) | faces | Not offered for Trim / New PolyGroup. |
| Hole Fill | faces filling holes the Boolean opened | faces | Empty when nothing was filled. |
| New Groups | faces of the groups a New PolyGroup operation made | faces | Only for New PolyGroup Inside / Outside. |
| Split Faces | InA faces the Boolean cut and re-triangulated | faces | Enabling it writes value 5 whatever Include Split Faces says; Effected still takes them only with Include Split Faces. |
| Open Cut Edges | edges the Boolean left open as a cut boundary | edges | |
| Seam | edges between InA faces and InB faces only | edges | The rim minus edges touching fills or new groups. Not offered for Trim / New PolyGroup. Same border reading as `Select \| PolyGroup Edges` (Between Groups). |

Boolean layer values (`PCGUtils.Boolean.<node path>` by default): 0 untouched InA face, **1 face from InB** (so
`Select | By PolyGroup` with this name and Group ID 1 selects InB's faces), 2 InA face with an edge the Boolean left
open, 3 hole-fill face, 4 new-group face, 5 InA face that was cut (Include Split Faces or the Split Faces output). A
sequential fold adds each operand's regions to the layer. An open cut edge on an InB face or a split face is not told
apart from an ordinary open edge, so it is missed from Overlapping and Open Cut Edges. Not possible from the layer:
deleted geometry (it is gone), and per-operand rims in a sequential fold (all operands share one layer).

**DynMesh | Planar Cut** outputs (all exact): **Cut** (edges: the cross-section outline, both ends on the plane, a cap
face on exactly one side or open; ready for Selection To Paths), **Fill** (faces: the cap; only offered with Fill
Holes on) and **Kept Faces** (faces: every face that is not cap, the side the cut kept, including faces a Selector kept
out of the cut). The removed side cannot be selected: it no longer exists. Layer values
(`PCGUtils.PlanarCut.<node path>`): 1 cap face, 2 kept face with an edge the cut left open, 0 otherwise. Geometry
Script's plane cut reports nothing about what it made, so the regions are read back from the result: a mesh face that
already lay in the cut plane before the cut is counted as cap, and with the cut left open an edge that was already open
on a face touching the cut is selected too. When the cut is applied to a selected region, the outputs describe the
finished mesh after the region is put back.

**The Result pin** of Extrude, Inset, Bevel and the other topology nodes is unchanged: Output Result Selector still
adds one gold `Result` pin (value 1 of the Result layer = the result faces). It is not folded into the named outputs,
because its saved wires rely on its PolyGroup-rule behaviour in the edge and vertex domains.

**Legacy combined pin.** Nodes made before 2026-12-08 with **Output Selectors** on keep it, now shown as **Combined
Selector Pin (Legacy)** in the Deprecated header (the row only shows while it is on): one `Selector` pin carrying one
tagged Selector per enabled region (Boolean: Overlapping, Effected; Planar Cut: Cut, Fill), which inherit the meshes'
tags, as before. Its options moved to the Deprecated header too (**Combined Pin: ... (Legacy)**). Nodes saved before
2026-12-07 also have **Snapshot Selection Outputs (Legacy)**: their combined pin is the plain (not gold) Selector type
and holds snapshot Selectors (element IDs of one result, routed by mesh identity) on DynMesh inputs, layer-backed ones
on Builders. That is why such a node shows no gold Selector. To move a legacy node to the named outputs, **untick
Combined Selector Pin (Legacy)**: the regions it had enabled are turned on as named outputs with the same tags, and the
snapshot flag is cleared. Then reconnect the wires that used `Selector` (filtered by tag) to the matching named pin;
the old pin is removed, so those wires drop. Unticking only Snapshot Selection Outputs keeps the combined pin but makes
it gold and layer-backed. Nothing changes on load: existing assets behave exactly as before until you untick.

##### Adding selector outputs to a node

1. The node derives from `UPCGUtilsDynMeshProcessBaseSettings` (or the operand or topology base). Add one
   `FPCGUtilsDynMeshSelectorOutputSettings` UPROPERTY per possible output in `Selections`, with a
   `DisplayName` equal to the pin label and a tooltip saying exactly what it selects, its native element type, and
   whether it is exact. Not `PCG_Overridable`: toggles change pins. Use an `EditCondition` UFUNCTION for outputs only
   some configurations can make.
2. Override `GetSelectorOutputs` and add one `FPCGUtilsDynMeshSelectorOutputDeclaration` per output: a stable `Id`,
   the fixed `PinLabel`, the pin `Tooltip`, `Settings` pointing at the struct member, `bAvailable` for the current
   configuration, and the `Rule` (`FPCGUtilsDynMeshLayerRule().AddFaces({...})`, `AddInterface({...}, {...})`,
   `AddOpenEdges({...})`).
3. Override `GetSelectorOutputLayerName` (an exposed `FName` Selection Layer Name, None = an automatic per-node name
   from `OriginalSettings ? OriginalSettings : this`).
4. In the operation, when `HasEnabledSelectorOutputs()` (captured into the operation at `CreateProcessOperation`),
   write the layer on the result, in the realised and the deferred path alike (`PCGUtilsDynMeshLayerRules::StampLayer`
   or `PCGUtilsDynMeshRegionLayers::FindOrAddLayer`). Use new values for new regions and document them in the layer
   name's tooltip.
5. Any `OutputPinProperties` override that does not return `Super`'s pins calls `AppendSelectorOutputPins(Pins)` last.
   The base does everything else: pins (refreshed on every settings change, since the base reports dynamic pins
   whenever outputs are declared), their gold type in `GetCurrentPinTypesID`, emission after `EmitAdditionalOutputs` in
   both the process and operand executors (bound to every main result), and the cache identity (toggles and tags by
   reflection; layer name, IDs, tags and rules in `AddSelectorOutputsToCrc`, added by the default
   `AddProcessOperationToCrc` only when an output is enabled, so other nodes keep their keys).
6. Test: pins only for enabled outputs, what each output selects on a realised mesh, Builder parity per output
   including after a Transform (`FOptions::SelectorOutputPin` names the pin), and the cache identity per toggle, tag and
   layer name. See `PCGUtils.DynMesh.SelectorOutputs.*` and `PCGUtils.DynMesh.BuilderParity.SelectionOutputs.Named*`.

**Extrude, Inset and Bevel** (2026-12-08) declare named outputs through the topology base, which writes one region
layer (**Region Layer Name**, None: `PCGUtils.Regions.<node path>`) while an output is enabled: **1** the primary
faces, **2** the secondary faces, **0** every other face. All exact.

| Node | Pin | Selects | Native | Rule |
|---|---|---|---|---|
| Extrude | Cap | the selected faces moved to their new place | faces | faces 1 |
| Extrude | Sides | the new faces joining the cap to where it was | faces | faces 2 |
| Extrude | Cap Rim | edges between the cap and the sides | edges | 1 / 2 |
| Extrude | Base Rim | edges where the sides meet the rest of the mesh, plus the sides' open edges | edges | 2 / 0, open edges of 2 |
| Inset | Inner | the selected faces after their border moved in | faces | faces 1 |
| Inset | Ring | the new faces between the old border and the inset one | faces | faces 2 |
| Inset | Inner Loop | the inset border: edges between the inner faces and the ring | edges | 1 / 2 |
| Inset | Outer Loop | the original border: edges between the ring and the faces round it, plus the ring's open edges | edges | 2 / 0, open edges of 2 |
| Bevel | Bevel Faces | the new faces the bevel made (strips and corner patches) | faces | faces 1, 2 |
| Bevel | Bevel Border | the edges between the new faces and the rest, plus their open edges (Houdini's offset group) | edges | 1, 2 / any other, open edges of 1, 2 |
| Bevel | Point Fillet | the corner patches filling each vertex where three or more beveled edges meet (Houdini's point fillet group) | faces | faces 2 |
| Bevel | Edge Fillet | the strips along the beveled edges, with the faces closing a strip that ends at a vertex with no other beveled edge (Houdini's edge fillet group) | faces | faces 1 |

Bevel's region values come from what `FMeshBevel` tracks (2026-12-10): the polygons it adds at junction vertices (three
or more incoming bevel edges, `FBevelVertex::NewTriangles` of a `JunctionVertex`) are **2**; every other new face (the
edge and loop quad strips, and the triangle or quad that closes a strip at a terminator vertex) is **1**. Both the native
and the Clamp Overlap path report the split. A box with all 12 edges beveled gives 8 Point Fillet faces and 24 Edge
Fillet faces. Before 2026-12-10 every bevel face was 1; Bevel Faces and Bevel Border select exactly what they did.
Bevel's two rails cannot be told apart from a face layer (both border the same value-0 faces), so Bevel Border is both
rails together. With **Iterations**, every output gives the last pass, unless **Outputs Cover All Passes** keeps earlier
passes' secondary faces (Sides, Ring of every pass; Base Rim and Outer Loop are then the outermost loop). The Result pin
is unchanged. Mirror has no output worth adding. Fill Holes declares none yet. **Extrude To Paths** (2026-12-11) offers Inner (the inner faces; in Rebuild the fill inside the last level), Strip (the new faces between rim and paths; in Rebuild every ring), Inner Loop (the edges between the two) and Outer Loop (the original rim).

##### Legacy combined pin: details kept from the 2026-11-24 to 2026-12-07 documentation

- **Overlapping Selector** (on by default when output is enabled) selects the intersection rim: the edges where
  the two operands meet, the vertices on those edges, or incident faces, according to the consuming node's domain.
  An edge is on the rim when the faces either side of it come from different places (InA, InB, or a hole fill), or
  when it is a cut boundary the Boolean left open. The edges the Boolean inserts only to re-triangulate a cut face
  (from a new rim vertex back to the face's old corners) are **not** on the rim: they lie flat inside an unchanged
  surface. Until 2026-11-24 they were selected, because the rim was taken from the engine's list of every edge the
  Boolean created. For `Trim*`, the rim is the new cut boundary; for `New PolyGroup*`, it is the interface between
  newly assigned groups and retained groups. Existing mesh/group boundaries are excluded.
- **Include Adjacent Vertices** (off by default) also selects off-rim corner vertices of triangles touching the
  intersection rim. Enable it when the surrounding triangulation should participate in smoothing or painting.
  It changes only the Overlapping selector's vertex domain: exact rim edges used by beveling and the Effected
  category are unchanged. For a point preview, set **Realize Selection > Element Type** to **Vertex** before
  **Selection To Points**. Realizing as triangles selects whole faces; converting those faces to vertices
  includes their other corners regardless of this Boolean option.
- **Effected Selector** (on by default) selects the geometry the operation added: faces that came from InB (for
  Subtract, the cavity walls), hole-fill faces, the faces of a `New PolyGroup*` operation's new groups, and the
  intersection rim. The vertex and edge domains include the vertices and edges of those faces. Deleted geometry
  has no membership in the result. Use `Effected AND NOT Overlapping` in vertex-domain Selection Logic to exclude
  the rim from a cavity-coloring selection.
- **Include Split Faces** (off by default) also puts InA's faces that were cut and re-triangulated in the
  Effected selector, which was the behaviour until 2026-11-24. Their surface is unchanged, only their triangles
  are, so they are left out unless asked for.
- **Only relevant categories are offered.** Effected is hidden, and not output, when the operation adds no
  geometry: a `Trim*` with Fill Holes off, where it would only repeat Overlapping. With Fill Holes on, a Trim's
  Effected is the fill. Overlapping applies to all seven operations.
- **Overlapping Selector Tag** and **Effected Selector Tag** are editable (defaults `Overlapping` and `Effected`).
  Each enabled category emits **one selector datum across the complete result batch**. For multiple meshes,
  that selector contains an internal switchboard selecting the matching result's membership. Filter the output
  by category before connecting to a process's single-Selector input; the mesh batch can remain on one wire.
  Bundles carry the union of their results' inherited A/B/Both tags. Tags filter categories/batches; routing is
  determined by mesh identity, independently of tags, input order or identical geometry. Missing routes select
  nothing. With one result, the category uses its ordinary result selector directly.
- Sequential operands combine surviving regions from all applications into each final category. With **Separate
  Operand Contributions**, each emitted partition gets its own route, remapped after compaction. As with the
  existing geometry outputs, only the final operand's B partition is emitted.
- Missing operands, unchanged geometry, or an empty result rejected by **Allow Empty Result** produce empty
  categories (a mesh the Boolean did not run on has no layer, so its Selector selects nothing). In a sequential fold, rejecting a later result retains the earlier regions. An operand entirely
  inside the primary can produce cavity faces without any intersection rim.

The rest of this paragraph describes the legacy snapshot Selectors. Result selectors capture element membership on
their corresponding Boolean output and unchanged descendant copies. Routing uses native PCG metadata inheritance through `InitializeFromData` / `DuplicateData`, so it needs
no extra `@Data` identifier or authored attribute. An unrelated identical mesh or a sibling branch is an empty
match. Copies that discard metadata inheritance also lose the route. Bevel/Extrude/Inset result selectors already
use one named-region selector for the complete batch, including deferred Builders; they retain that contract.
Selectors are intended for immediate downstream postprocessing. After
changing topology or positions, regenerate the selectors from a Boolean result. Membership tracking does not
write PCG attributes, recolor the mesh, or replace existing PolyGroups. With output disabled, the ordinary
Geometry Script execution and deferred Builder support are unchanged.

**Builder inputs with a selection.** Boolean and Planar Boolean refuse DynMesh Selection data on either input. Since
2026-12-07 a Builder that would realise with an active selection (after Realize Selection, or a node with Output
Selection Data) is refused at realisation with the same error, instead of the selection being silently ignored. With
nothing on the operand pin a Builder still passes through untouched (same object), so it is not checked there. A selection handed on only by a legacy node (Pass Selection On In Builders) is still
ignored, as before.


For a hole-rim bevel: enable the Boolean's **Overlapping** output and connect its pin to **DynMesh | Bevel Edges**'
`Selector` input (on a legacy node: filter `Selector` by `Overlapping` first).

Material handling follows the vanilla element: primary material slots are retained, and this node does not merge
or remap separate operand material-slot tables. Operand material IDs should already use the primary's slot layout.

### DynMesh Planar Boolean

**DynMesh | Planar Boolean** (`UPCGDynMeshPlanarBooleanSettings`, RS-77) booleans *surface* meshes in 2D, without
building solids. It uses the operand base above (InA, InB, the engine pairing **Mode**, tag inheritance, missing-InB
passthrough) and runs on engine GeometryAlgorithms code: `FArrangement2d` to split the cut area along the other
mesh's outline, then `TConstrainedDelaunay2` to triangulate it. It adds no library. The core is
`PCGUtilsPlanarBoolean::Compute` in `Geometry/PCGUtilsDynMeshPlanarBoolean.h`, callable from C++ without PCG.

**Space Planar.** The areas the two surfaces cover on one plane are booleaned, seen along its normal. The surfaces
are open (no sides) but need not be flat: every output vertex keeps the height of the source surface it lies on,
so a ramp with flat ends unions straight onto flat greens with no flatten and re-project steps around the node.
Where the two surfaces disagree in height on the seam, the welded vertices follow **Weld Position** and one warning
per seam run gives the largest move. When A is not flat, Best Fit (A) follows its mean slope; use XY Plane or
Explicit to boolean straight down. **Require Flat** (off by default) brings back the strict check below. **Plane Source** is Best Fit (A) (A's area centroid and mean
normal), XY Plane through A's centroid, or Explicit (**Plane Origin** / **Plane Normal**, each a constant or a
Vector read from InA's `@Data`, default names `PlaneOrigin` / `PlaneNormal`). With Require Flat, a vertex of A or B farther than
**Plane Tolerance** from the plane fails that pairing, with an error naming the input, the farthest vertex and its
distance. **Operation** is Union, Intersection, Difference (A − B) or Exclusive. **Overlap Source** picks whose
triangles, attributes and surface fill the overlap for Union and Intersection.

**Space Projected.** The meshes need not be coplanar. Both are seen along **Projection Direction** (default
straight down). With **Trim Mode** Remove Inside, the part of A inside B's footprint is removed; with Keep Inside,
only that part is kept. The cut follows A's own surface: every new vertex is interpolated in the A triangle it
lies in, so the result never leaves A's surface. **Stitch** (Remove Inside only) adds B's top surface whole and
uncut and joins its open boundary to A's cut boundary as one mesh. Walls or a skirt hanging from B's outline are
left out, never refused: faces at least **Operand Wall Angle** steep (default 80 degrees from the plane) that reach
B's outline through other such faces. A log note (no graph warning) says how many. Steep faces inside B, such as a
step in a ramp, are kept, and 90 keeps every face. Seam vertices within **Seam Tolerance** (height along the
projection) are welded and shared. A wider gap gets one message per gap run, giving where and how wide: a warning
when **Fill Seam Gaps** (on by default) fills it with vertical wall triangles, an error when it is left open.
**Weld Position** (Keep B by default, so the ramp stays exactly as authored) picks which input's position a welded
vertex takes. The vertex keeps A's id either way. When Keep B moves A's (the green's) seam vertices, one short
warning per connected stretch of welded seam gives the largest move; it is never an error and never lists every vertex.

**What is kept exactly.** Only triangles that touch the other mesh's outline (within **Snap Tolerance**) are
rebuilt. Every other triangle is copied unchanged, with its vertices, attributes and orientation. **Triangulation**
Delaunay rebuilds the cut area keeping only edges that carry information: outlines, PolyGroup, material and
group-layer boundaries, UV/normal/colour seams, and creases (a crease is never merged, so the surface keeps its
shape). Interior source vertices of the cut area stay as points. Keep Source Edges keeps every cut triangle's
edges, so each output triangle lies inside exactly one source triangle.

**Data preservation.** The output is InA, mutated: PCG metadata on every domain, tags, and A's material slots are
kept. Each output triangle takes its default PolyGroup, every PolyGroup layer and its material ID from the source
triangle it lies in. **Offset Operand PolyGroups** moves B's IDs past A's. **Merge Operand Materials** appends
B's slots (a material A already has is shared) and remaps B's IDs. UV layers, normal layers, vertex colours,
per-vertex normals/colours/UVs and weight layers follow **Vertex Attribute Inheritance**:
- **Interpolate** (the default) gives barycentric values in the source triangle. Overlay elements are shared where the
  sources shared them, so continuous attributes stay continuous and seams stay split.
- **Nearest** copies the nearest source corner.
- **None** keeps the layers and inherits no values.

Generic attached attributes, skin weights and morph targets are not carried; each one present produces a warning.

**Errors.** Each check reports the exact invariant that failed, one message per failure:
- Off the plane: names the input, the vertex, its distance and the tolerance.
- A **fold**: a triangle facing the opposite way to the rest of the surface along the projection (an overhang, a fold or a flipped triangle).
  Names the input, the first such triangle, its centre and projected area, and the count. A is checked only near
  B's footprint in Projected mode; B is checked everywhere.
- A zero normal or direction, a missing or mistyped `@Data` shorthand (the shorthand's own message).
- A seam gap run: where, how wide, and how many vertices.
- Warnings, not errors: a stretch of seam where green vertices moved to meet B (the largest move); attributes not carried.
- A triangle that could not be added: names its source triangle and why, capped at ten.

A failed input check drops that pairing's output. Seam gaps and triangulation failures keep the result.

**Builders and shorthands.** A Builder input works while every shorthand the current mode reads is Constant. In
`@Data` mode the pins take DynMesh only, and a Builder wired there is converted to its mesh. Shorthands read InA's
`@Data` and are required there: a missing attribute is an error, never a fallback to the constant.

A hole in B is not part of its footprint, so A stays inside it, and under Stitch the hole rim is a seam like
the outer outline.

**Not in scope.** Solid 3D booleans (use DynMesh Boolean) and Selection/Selector scoping (whole-mesh node).

## Mesh Target handles

`FPCGUtilsMeshTargetHandle` separates selection resolution from working-mesh preparation and restoration.
Handle-based elements still derive from the process settings base and pass their settings to
`FPCGUtilsMeshTargetFunctions::CreateTarget(..., Settings)`, ensuring that Selector inputs are honored.

A Region target keeps the base mesh's PolyGroup IDs (2026-12-07). The engine's submesh renumbers the region's groups
from 0 and its reinsert writes those numbers back unchanged, so before then a region operation (Array, Decimate,
Mirror, Planar Cut, Simplify, Remesh, Clear PolyGroups on a selection) could merge the region's faces into an
unrelated group outside it, differently on a Builder chain and on the realised mesh. The submesh now carries the base
IDs and starts allocating after the base mesh's highest group, so new groups are new in the base mesh as well.
Geometry is unchanged; only group IDs and the partition can differ from earlier results.

## PolyGroup attribute processes

All three derive from `UPCGUtilsDynMeshProcessBaseSettings`, override `GetRequiredSelectionDomain()` to `Face`
(the base converts any incoming selection to triangles), are topology-preserving, and support deferred Builder
processing.

- **Set DynMesh PolyGroup** — assigns one `Polygroup ID` (or a freshly allocated one) to the selected
  triangles via Geometry Script `SetPolygroupForMeshSelection`. With no selection the whole mesh is used
  (`CreateSelectAllMeshSelection`). The default PolyGroup layer is enabled if absent; an extended layer at
  the configured index is grown into existence.
- **Clear DynMesh PolyGroups** — resets the selected triangles' PolyGroup IDs to `Clear Value`. Geometry
  Script `ClearPolygroups` has no selection option and clears a whole layer, so this node extracts the
  selection into a region (`FPCGUtilsMeshTargetFunctions::CreateTargetInPlace(Invocation, Region)`), clears
  it, and welds it back with `RestoreRegion` — unselected triangles keep their groups. With no selection the
  whole layer is cleared.

### Generating PolyGroups (2026-12-18)

One node, five palette entries, for Geometry Script's PolyGroup generation functions (`MeshPolygroupFunctions.h`).
*Group Layer* is the same setting as on Set PolyGroup and Clear PolyGroups, and *Mode* on the placed node switches
between the entries.

| Palette entry | Geometry Script | Settings |
| --- | --- | --- |
| **DynMesh \| PolyGroups From Angle Threshold** | `ComputePolygroupsFromAngleThreshold` | *Crease Angle* (degrees), *Min Group Size* |
| **DynMesh \| PolyGroups From Polygon Detection** | `ComputePolygroupsFromPolygonDetection` | *Respect UV Seams*, *Respect Hard Normals*, *Quad Adjacency Weight*, *Quad Metric Clamp*, *Max Search Rounds* |
| **DynMesh \| UV Islands To PolyGroups** | `ConvertUVIslandsToPolygroups` | *UV Layer* |
| **DynMesh \| Connected Islands To PolyGroups** | `ConvertComponentsToPolygroups` | none |
| **DynMesh \| Copy PolyGroups Layer** | `CopyPolygroupsLayer` | *From Group Layer* (*Group Layer* is the layer copied to) |

The Geometry Script functions do nothing when the layer they write is missing. The node creates it instead, as Set
PolyGroup does: the default layer is enabled, and extended layers are added up to *Extended Layer Index*. That covers
`EnablePolygroups` and `SetNumExtendedPolygroupLayers`, so an imported mesh with no groups needs no other node.

Without a selection the result is exactly the Geometry Script function's: every triangle is regrouped, and groups
are numbered from 1. The functions take no selection. With a Selection or Selector (converted to triangles), the
node groups the selected triangles as if they were the whole mesh, so a group never crosses out of the selection,
and gives each new group an ID above every ID already in the layer, so it never joins a group of the unselected
triangles, which keep theirs. Copy Layer copies only the selected triangles. A selection that selects nothing
changes nothing and creates no layer.

Each of these is its own error, naming the input and the value, and skips that input before anything is written: an
*Extended Layer Index* below 0 (either layer), a *UV Layer* the mesh does not have (with the mesh's UV layer count),
a *From Group Layer* the mesh does not have, and a layer copied to itself. Only the PolyGroup attribute changes, so
selections stay valid and Builder inputs are supported. Coverage: `PCGUtils.DynMesh.PolyGroup.Generate`.

## Materials by selection

**DynMesh | Set Material** assigns a material to a whole mesh, or to a selection of it (a Selection input or a
connected Selector).

With no selection the whole mesh is assigned. Two advanced settings, taken over from the removed `Assign Material`
node (saved nodes of that class load as this one), apply only then: **Material Slot** (default 0) is the slot the
material goes in, and **Assign To All Triangles** (default on) moves every triangle to that slot; turned off, triangles
keep their slots and only the material held in Material Slot is replaced. With the defaults the mesh is left with the
one material.

With a selection, only the selected triangles change:

- They move to the slot that already holds the material. A slot is added, at the end of the list, only when no
  slot holds it. Running the node again with the same material never grows the list.
- Every other triangle keeps its slot and every existing material stays where it is.
- A mesh that arrives with no material list is given **Default Material** for the triangles outside the
  selection, not the selection's material.
- A mesh whose triangles use slots its material list does not have is not an error. The list is extended to
  cover them, with empty slots.

With no selection the whole mesh is set to the one material.

## Shared geometry utilities

`Geometry/PCGUtilsDynMeshSurfaceCorrespondence.h` is a standalone GeometryCore-only helper (no PCG element,
Painter, or Static Mesh Component dependency) for closest-point surface correspondence between two Dynamic
Meshes: `ProjectPoints` / `ProjectMeshVertices` return, per destination sample, the nearest source triangle,
its barycentric coordinates, and the squared distance, and `SampleColorOverlay` / `TransferColorChannels`
resample a source colour overlay through that correspondence. The source AABB tree defines the reference
space; `FProjectionOptions::DestinationToSource` (default identity) maps destination points into it. Used by
the Painter Static Mesh target for LOD0 → lower-LOD colour transfer; intended for reuse by any future
attribute-transfer system.

## Surface pathing

Two conversion nodes bridge PCG paths/points and DynMesh surface topology using Unreal's geodesic solvers. Both
derive from `UPCGUtilsDynMeshProcessBaseSettings`, override `GetRequiredSelectionDomain()` to `Face`, and accept
a Selection or Selector that restricts pathing to the selected triangle region (extracted as a submesh). Both
are read-only with respect to the mesh and emit ordered `UPCGPointArrayData` paths on a `Paths` pin, matching
what **DynMesh Selection To Paths** produces — same closed-loop `@Data` Bool contract, first point never repeated
at the end — with one addition: points carry a real frame (X = path tangent, Z = surface normal, the Sample
DynMesh convention), because a surface path is normally fed straight into spline conversion or mesh spawning.

- **Route Path On DynMesh** takes a sparse guide path on its `Path` pin — first, ahead of `Mesh`, because the
  output is that path mutated onto the surface — projects every guide point onto the mesh once, and joins each
  consecutive pair with the shortest surface path, concatenated into one path. It routes the closing segment too
  when the input reports itself closed through **Is Closed Attribute Name**. **Max Projection Distance**
  (`0` = unlimited) bounds how far a guide point may float off the geometry.

  The routed path keeps the guide path's identity: it is initialized from the guide path, so its attributes in
  every metadata domain (`@Data` included), its tags and its target actor survive. Routing inserts a point at
  every triangle crossing, so most output points fall between two guide points; each one records which pair
  brackets it and how far along by arc length. **Metadata Inheritance** decides what those in-between points get
  — `Interpolate` (default) weights attributes that allow interpolation between the bracketing pair and takes
  everything else from the nearer guide point, `Nearest` (named `Nearest Source Point` before 2026-12-10; saved values load as `Nearest`) copies wholesale from the nearer one, and
  `None` emits a standalone path that inherits nothing. Transform, Steepness and Seed are always the node's own
  regardless of mode.
- **Trace Surface Path** takes seed points on its `Seeds` pin and traces a straight surface path from each, in
  the seed's own direction, until **Max Path Length** or a mesh/selection boundary. Direction comes from a
  transform axis by default, or from a Vector attribute selector. Each seed produces its own output path;
  optional `@Data` attributes record the seed index and whether the trace ended on a boundary.

  A traced path belongs to the seed that produced it, so **Inherit Seed Attributes** (on by default) initializes
  it from the seed data — the dataset's attributes in every metadata domain, its tags and its target actor — and
  gives every traced point that one seed point's own attributes, along with its Density, Color and Bounds. Those
  per-point attributes stay on the **element domain** rather than being hoisted to `@Data`: `@Data` already holds
  the seed dataset's own attributes plus Seed Index and Reached Boundary, so hoisting would collide by name.
  Nothing is interpolated — every point of one path shares a single seed — and Transform, Steepness and Seed are
  the node's own, as with Route Path On DynMesh.

**Bowties in Route Path (2026-12-18).** A vertex where separate triangle fans meet is split into one vertex per fan in
the working copy, because the engine's geodesic solver crashes on it. So a route never crosses between parts that only
touch at a point. A guide point that lands on an edge splits that edge.

**Route Path additions (2026-12-17).**

- **Normal Offset** (constant, or read from each guide path's `@Data`): moves every on-surface point of the routed
  path along its sampled surface normal by this distance, after routing. Negative sinks it. `0` (default) leaves the
  path on the surface.
- **Mode**, with two palette entries. **On Mesh** (`DynMesh | Route Path`): as above, the whole path lies on the
  surface. **Around Mesh** (`DynMesh | Route Path Around`): the guide path is kept where it is and only the stretches
  that would cut through the mesh are replaced by a surface route from the point the path enters the mesh to the
  point it leaves. A guide point inside the mesh is dropped in favour of the route. Needs a closed mesh to tell inside
  from outside (winding number).
- **Is Inside output**, Around Mesh only (`Output Is Inside`, off by default; name `Is Inside Attribute Name`, default
  `IsInside`; Boolean, per point): true on the points put on the surface because the path was inside the mesh there
  (where it goes in, where it comes out, and everything between), false on the points left as drawn. A None name with
  the output on writes nothing and warns.
- **Speed.** One working copy of the mesh is made per mesh input, with every guide point of every path inserted
  once; each segment is then solved on its own worker (`ParallelFor` over all segments of all paths), gated by
  `pcgutils.ParallelInputs` and the node's Disable Parallel setting. Before this every segment was solved in turn.
  Results are joined in path order, so the output does not depend on the worker count. Trace Surface Path traces its
  seeds the same way, and `DynMesh | Sample` samples its inputs in parallel.

**Use Bound Selector (2026-12-17).** The four nodes that read a mesh and put out something else (`DynMesh | Sample`,
`DynMesh | Selection To Paths`, `DynMesh | Route Path`, `DynMesh | Trace Surface Path`) have a `Use Bound Selector`
setting. On: the mesh pin and the `Selector` pin are replaced by one required `Bound Selector` pin, and the node
reads the mesh the Selector is bound to, with that Selector applied. A Selector that is not bound, or is bound to a
Builder, is an error naming the input. Nodes that change a mesh never offer this: changing a mesh always means
having the mesh on a pin. `DynMesh | Bound Selector To Paths` is Selection To Paths with the setting on, so it shows
when dragging from a bound Selector. `DynMesh | From Bound Selector` (compact conversion node) gives the bound
meshes themselves as DynMesh data, unchanged, one per bound mesh, with the Selector input's tags.

**DynMesh | Bound Selector To Points (2026-12-18)** gives what a bound Selector selects as points, one output per bound mesh
with the Selector input's tags. Wiring a bound Selector onto a Point pin inserts it. `Point Per` Auto follows the
Selector: its own Selection Domain, else what its rule is about (triangles for By Normal, edges for By Face Angle), else
triangles. AND / OR / NOT take it from their inputs, triangles first. A triangle's point is at its centroid, an edge's at
its middle with X along the edge; Z is the normal. The element ID is written to `TriangleId`, `EdgeId` or `VertexIndex`
(names are settings). A Selector bound to a Builder builds it, as DynMesh | To Points does. Coverage:
`PCGUtils.DynMesh.BoundSelectorToPoints`.

Neither node competes with PCGEx's cluster pathfinding: there are no heuristics, costs, obstacles or flood
fills. The value is solving directly on the real triangle surface with no cluster conversion step.

`Geometry/PCGUtilsDynMeshSurfacePathing.h` holds the geometry half — a standalone GeometryCore/DynamicMesh-only
helper with no PCG dependency, like `PCGUtilsDynMeshSurfaceCorrespondence.h`, which it uses for projection.
`FSurfaceRouter` runs the same algorithm as `GetShortestSurfacePath()` (Dijkstra seed path, then
`FDeformableEdgePath::Minimize`) but makes **one** working mesh copy per guide path instead of one per segment,
by poking every anchor into that copy up front; the Geometry Script wrapper deep-copies the whole mesh on every
call. `TraceSurfacePath()` drives `FMeshGeodesicSurfaceTracer` against a const mesh and copies nothing.

## Projecting points

**DynMesh | Project Points** (Query) casts a ray from every point and moves it onto the first DynMesh surface hit.
It is the directional counterpart of the closest-point projection the surface-pathing nodes use. Pins follow the
mutation rule: `In` (the points, emitted mutated on `Out`) first, then `Mesh`, then the optional `Selector`.

- **Direction** is a constant or a per-point Vector selector (`$Rotation.Up` by default). **Direction In Point
  Space** rotates it by each point's rotation, and **Invert Direction** flips it. **Max Distance** is `0` for
  unlimited and is measured in the points' space. **Bidirectional** also casts backwards and keeps the nearer hit,
  reporting it with a negative distance. **Ignore Back Faces** skips triangles reached from behind.
- **Several mesh inputs act as one scene**: each ray keeps the nearest hit across all of them. A Selection or
  Selector limits the surface to the selected triangles. Reported triangle IDs are always the source mesh's, and
  per-corner data (normals, UVs, colors) is read from the source mesh too.
- **Apply.** **Project Position** writes the hit back on the axes in **Position Axes** (X, Y and Z by default;
  clear X and Y to only drop points vertically), lifted by **Surface Offset** along the normal. **Project
  Rotation** turns **Align Axis** onto the hit normal by the smallest rotation, so heading around the normal
  survives. **Prune Misses** removes points that hit nothing; otherwise they pass through unmoved.
- **Attributes.** Each is opt-in with its own name: hit flag, signed distance, hit location, hit normal
  (interpolated shading normal or face normal, per **Normal Source**), back face, triangle ID, barycentrics, UV
  (per channel), vertex color, PolyGroup ID (default groups or a named layer), material ID, material, and which
  mesh input was hit.

The output is the input point data, mutated: it is initialized from the input, so every attribute in every domain,
every tag and the target actor survive, and pruning keeps each surviving point's own metadata entry.

## Structured surface generation

`DynMesh | Loft Paths` builds a quad grid between two paths: one column per path point and a set number of rows
across, with each row's height following a profile (`Linear`, `Smooth`, `Level at A`, `Level at B`, or a custom
curve). The second rail is either an offset of Path A or a path supplied on the `Path B` pin.

It exists because Remesh is the wrong tool for a slope. Remesh is isotropic, so its edges point in arbitrary
directions; on a curved or creased surface that shows up as faceting. A loft's edges follow the rails and the
profile by construction.

Path points are used exactly as given. That is the seam contract: a loft whose path was read off a mesh boundary
(`DynMesh | Selection To Paths`) lands its edge vertices on that boundary's vertices, so the two meshes can be
appended and welded with no boolean. Only `Path B` under `Arc Length` correspondence is resampled; use `Index`
correspondence when both edges must weld.

The geometry lives in `Geometry/PCGUtilsDynMeshLoft.h` with no PCG dependency (`BuildLoft`, `OffsetRail`,
`AlignRail`, `ResampleByArcLength`) and is covered by `PCGUtils.DynMesh.Loft.*`. The node is a creation node with
no DynMesh input, so it derives from `UPCGSettings` directly and has no Selector pin.

Per-path settings: Offset Distance, Offset Height and Rows can each be read from a `@Data` attribute on Path A
(one flag and one exposed attribute name each), so a single node lofts many paths with different shapes.

`Cap Rail B` fills a closed loft's far rail with a flat polygon that reuses the loft's own vertices, in its own
PolyGroup. An inward loft plus a cap is a plateau or bowl with one seam instead of two.

`Offset Smoothing` averages each point's offset direction along the path, over that multiple of the offset
distance. A rail read off a remeshed boundary is dense, and a mitered offset reverses any segment shorter than the
corner beside it can absorb; smoothing is what stops that. 0 restores mitered corners, which only suits sparse
paths. If segments still fold, the node warns with the path index, segment count and first point.

`DynMesh | Match Loops To Paths` is the companion node. A path that cut a hole no longer shares its points with the
hole, so the loop has to be read back off the mesh and then identified among every other loop. For each Target
path it emits the closest Loop; both outputs are ordered by Target, so an N:N Copy Attributes downstream carries
each path's data attributes onto its loop. A target with no loop within `Max Average Distance` goes to
`Unmatched Targets` with a warning naming the target and the distance.

When welding a loft to its mesh, keep the merge distance far below the loft's own vertex spacing (0.01, not 1).
The seam vertices are coincident, but the loft's inner rail is dense and a loose weld collapses it.

## Sweeping along paths

`DynMesh | Extrude Along Path` is a Blender-style curve to mesh with two sources. Profile sweeps a 2D profile (point
data in the YZ plane) along each path. Mesh lays one copy of a mesh (the Builder pin, or a Static Mesh shorthand) over
every segment, stretches its forward bounds to the segment, bends its middle vertices with the tangents, removes the
faces between copies and welds them; rings that do not match collapse by nearest position with a warning. Width and
Height are shorthands, multiplied by point scale. The geometry is in `Geometry/PCGUtilsDynMeshPathSweep.h` with no PCG
dependency. Corners are mitred by default (`Corner Mode` Mitre, `Mitre Limit` 4, `Sharp Angle Threshold` 60), so a
thick profile keeps its width round a turn; nodes saved before 2026-12-03 load as Legacy and do not change. The
advanced `Suppress Warnings` setting silences the clamped-mitre, mismatched-seam and open-profile-caps warnings
(errors still log). `Orientation` Minimum Twist (2026-12-15) carries the frame from point to point by the smallest
turn, for paths that run close to the points' up axis, where Follow Path twists. The Caps, Sides, Cap Rim and Seams
outputs are named Selection Outputs (bound Selectors), not DynMesh Selection data (2026-12-15). Profile
+Y is the right of travel. Full page: `Docs/PCGUtilsDynMesh/ExtrudeAlongPath.md`. Coverage:
`PCGUtils.DynMesh.ExtrudeAlongPath.*`. For flat offsets of the path itself use `Path | Offset`
(`Docs/PCGUtils/PathOffset.md`).

## Revolving profiles

`DynMesh | Revolve Path` and `DynMesh | Revolve Spline` (one class, two palette entries, 2026-12-16) turn each profile
round an axis into a DynMesh, like a lathe: glasses, vases, balusters, columns, springs. They are Modeling Mode's Revolve
Path and Revolve Spline tools as a node and run the same engine code (`FCurveSweepOp`, set up as
`URevolveProperties::ApplyToCurveSweepOp` does). An open profile with `Close Path To Axis` on is closed top and bottom.
The axis is the actor's Z (default), the spline's up axis, the line between the profile's ends, or explicit (constant or
`@Data`). `Path At Midpoint` with 4 or 8 steps gives square or octagonal sections; `Height Offset Per Degree` gives
springs. Full page: `Docs/PCGUtilsDynMesh/Revolve.md`. Coverage: `PCGUtils.DynMesh.Revolve.*`.

## More Builders

Besides the eleven Geometry Script primitives, `Builder | Star` (a star prism with fanned caps) and `Builder | Static
Mesh` (any Static Mesh asset at one LOD, fitted by its own bounds, materials kept, warns when open) are leaf Builders
with the same Fitting block. Both are described in `Docs/PCGUtilsDynMesh/PrimitiveBuilder.md`.

**PolyGroup layouts, PolyGroup Mode Per Face, default settings** (measured 2026-12-07; what `Select | PolyGroup
Edges` can find):

| Builder | Groups | PolyGroup edges | Verdict |
|---|---|---|---|
| Box | 6 | 12 of 18 | right |
| Linear / Curved Stairs | 20 | 82 of 312 | right: every tread and riser edge |
| Sphere (Box topology) | 6 | 60 of 450 | right: the six cube patches |
| Torus | 128 | 256 of 384 | one group per quad: every edge but the diagonals |
| Star | 12 (was 3) | 30 (was 20) | fixed 2026-12-07: one group per wall column |
| Cone | 7 | 72 of 216 | side split into 6 groups; borders run through flat faceting |
| Cylinder | 3 | 24 of 72 | side is one group: 6 facet creases are not borders (engine layout) |
| Capsule | 1 | 0 | one group for the whole capsule (engine layout) |
| Sphere (LatLong) | 1 | 0 | one group; smooth, so acceptable |
| Rectangle, Rounded Rectangle, Disc | 1 | only the open boundary | flat; use Per Quad for inner edges |

Cylinder, Cone and Capsule are Geometry Script's own layouts and were left as they are; Per Quad, or By Face Angle,
covers them.

## Filling paths

`DynMesh | Path To Mesh` fills each path with a triangulated mesh, optionally extruded into a solid. It
replaces the chain `PCGEx | Create Spline` -> engine `Spline To Mesh` -> `Copy Attributes` (from the path with
`IsClosed` deleted). `DynMesh | Spline To Mesh` is the same class with `Input Splines` on: the `In` pin takes
splines and 2D polygons exactly like the engine node, so it can replace that node too. The pin label is `In` in
both, matching the engine node.

- **No input requirements beyond the engine node's.** The `@Data` Boolean `Closed Attribute Name` (default
  `IsClosed`) is optional: a path without it counts as closed, and one with it false is open. An open path or spline
  follows `Open Curves`, as in the engine node: `Treat As Closed` (default) joins its ends and fills it; `Offset`
  makes a band of `Distance` (Offset) width along it with `End Shapes`, and needs a Flatten Method and a Curve Offset.
  Filling needs at least 3 points; a band needs 2. 2D polygons are always closed.
- **@Data carries over.** `Copy Data Attributes` (on) copies the input's whole `@Data` domain onto the mesh, value
  by value. Inherited `@Data` (an input made from other data by an upstream node) copies the same as its own; the
  engine's domain copy refused it with "Invalid parenting on the domain 'Data'", which this replaced.
  `Copy Closed Attribute` (off) decides whether `IsClosed` comes along.
- **Frame.** Vertices are stored relative to a frame that is written, in world space, to `@Data.MeshTransform`
  (name exposed), as the engine node does. The frame is the first of: the input's `@Data` Transform
  `Transform Attribute Name` (default `RelativeTransform`, as written by Get Component Data) when present; the
  path centroid (`Use Centroid`, on); the spline/polygon's own transform, or the world origin for a path.
- **Facing.** The triangulation faces the way the path winds. `Face Up Direction` (on) turns each mesh so its
  area-weighted normal points toward `Up Direction` - a Vector shorthand, constant `(0,0,1)` or `@Data.Normal`.
  `Flip Result` then reverses the result. Facing is settled before extrusion, so `Thickness` (a DoubleAbs
  shorthand) always grows the solid toward the faces.

- **Ignore Open Paths** (off). On: an open path or spline is skipped with no message and makes no mesh. Off:
  `Open Curves` decides, as above.
- **Local space.** `Convert To Local Space` (top of the panel, Space header) (on since 2026-12-11; nodes saved before keep it off) stores the mesh in the PCG target actor's
  local space, the space the other DynMesh nodes expect. The frame is then the actor's transform and the three
  frame options above are not used. With it on the node runs on the game thread.

Added 2026-12-02 (all off by default except vertex data):

- **Holes** (`Has Hole Paths`, `Hole Path Tag`, default `Hole`). An input on the `In` pin that carries the tag is
  a hole, not a shape: it is cut out of every shape it overlaps and makes no mesh. Overlap is tested in the shape's
  own plane, looking along its normal, so a hole path above or below the shape still cuts it. A hole that crosses
  the outline bites a notch out of it. A hole path that overlaps no shape warns. The tag is matched whole and case
  sensitive. Cutting needs a flat outline: with `Flatten Method` on Do Not Flatten the shape is cut on its best-fit
  plane and each vertex is then put back at the height of the nearest place on its outline or hole path, so a
  shape that is not flat stays that way. A hole path needs 3 points.
- **Inset** (`Inset Surface`, `Inset Amount`, a DoubleAbs shorthand, constant 10 or `@Data.InsetAmount`). The
  surface's faces shrink inward from the outline and outward from every hole, and a band of new faces fills the
  gap. On a solid only the side the faces point toward is inset. It is the engine's `FInsetMeshRegion`, the same
  operation as `DynMesh | Inset Faces`. An amount wider than half the narrowest part of the shape pushes the faces
  through each other; the node still outputs the mesh and warns with the count of faces affected.
- **Vertex data** (`Forward Point Attributes To Vertices`, on; paths only). `Write Vertex Color` (on) writes the
  mesh's vertex colors from `Vertex Color Source` (default the point color). `Vertex Weight Attributes` (empty)
  names numeric point attributes to write as vertex weight maps of the same name. A vertex at a path point takes
  that point's value; any other vertex (a hole crossing, an inset or offset vertex) takes the value at the nearest
  place on the outline or hole path, interpolated between the two points either side. Both sides of a solid get
  the same values. A hole path that lacks a value leaves its vertices to the shape's own path. Splines and 2D
  polygons have no points, so nothing is written for them. A DynMesh has no general per-vertex attribute store:
  colors and weight maps are what it can carry.
- **Selection Outputs.** Any of the three adds one `Selections` pin of DynMesh Selection data. Each selection
  carries its mesh's tags plus its own tag, so they can be told apart with a tag filter:
  - `Output Inset Selector` (tag `Inset`, domain Triangle): the faces inside the band. Only for a mesh that was
    inset.
  - `Output Hole Selector` (tag `Hole`, domain Edge): the edges that run along a hole path, on both sides of a
    solid. Only for a mesh that had a hole cut. Empty when `Distance` (Offset) moved the rims off the hole paths.
  - `Output Path Vert Selector` (tag `PathVerts`): the vertices at the shape's own path points, on the side of a
    solid the path lies on.
  The two domains convert the selection to vertices, edges or faces (inclusive).

The triangulation is the engine's `FTriangulateCurvesOp`, with the engine node's settings (flatten, offset,
extrusion vector, open curves). Holes use its Difference combine. Coverage:
`PCGUtils.DynMesh.PathToMesh.*`.

## Separating meshes

**DynMesh | Separate Islands** splits each mesh into its connected islands and emits each island as its own DynMesh
on **Islands**, like Blender's Separate by Loose Parts. Islands are numbered by their lowest triangle ID.

| Setting | Meaning |
|---------|---------|
| Connectivity | Shared Vertices (default, as Blender) joins triangles that share a vertex. Shared Edges needs a shared edge, so a bowtie becomes two islands. Proximity also joins vertices within Connect Distance, for parts that touch but were never welded. Intersecting also joins parts whose triangles cross each other (leaves pushed into a trunk), plus vertices within Connect Distance when it is above 0; parts that only overlap flat (coplanar) or sit wholly inside another without crossing its surface stay apart |
| Island Index Attribute | Optional, on by default. `@Data` int32 named `IslandIndex` that receives the island's number, counted per input mesh |
| Island Count Attribute | Optional, off by default. `@Data` int32 named `IslandCount` that receives the input mesh's island count |
| Mesh Stats (group) | The DynMesh &#124; Properties outputs, written to each island |

Every island keeps the input's metadata (`@Data` included), tags and target actor, plus every per-element value:
UVs, normals, colors, material IDs, polygroup IDs (not renumbered) and weight layers.

With a selection or a Selector, only the selected triangles are split, and they connect only through each other:
two selected patches joined by unselected faces are two islands. The rest of the mesh comes out whole on
**Unselected**, which is empty without a selection. **DynMesh | Separate Selection** is the two-way split by
selection. Coverage: `PCGUtils.DynMesh.SeparateIslands`.

## Baking meshes to assets

Three nodes take a set of meshes from assets, through processing, back to assets in one graph, with no loop
subgraph. The engine's Mesh To Dynamic Mesh reads one mesh from a setting, and its Save Dynamic Mesh To Asset
saves only the first mesh it is given.

```
asset list -> DynMesh | From Static Mesh -> (processing) -> Get Asset Save Parameters (Input Data) -> DynMesh | Save Static Mesh
```

**DynMesh | From Static Mesh** makes one DynMesh per mesh its input names. `Mesh Attribute` (a selector,
default `@Last`) is a soft object path or string to a static or skeletal mesh, read on every element of the domain
it selects: each attribute set entry or point gives one DynMesh, and `@Data.<Name>` gives one per input. Each
DynMesh keeps its input's tags and `@Data` (`Copy Data Attributes`), and with `Copy Element Attributes` (on) the
attributes of the entry that named it become `@Data`, Mesh Attribute included, so a mesh still knows which asset
it came from. The read settings (materials, override materials, LOD, synchronous load) are the engine node's, and
the meshes read are dynamically tracked so the graph regenerates when one changes. An empty entry warns and is
skipped; a missing attribute, an asset that will not load or is not a mesh, and an override-material count
mismatch are errors naming the input and element. **DynMesh | From Points** remains the way to place
meshes by point transforms and append them.

**DynMesh | From Points** (titled From Static Mesh Points before 2026-11-05; the class is still
`UPCGDynMeshFromStaticMeshPointsSettings`) sets the DynMesh's vertex colors by `Vertex Color Source`:
`From Mesh` (default) keeps each static mesh's own vertex colors, white where a mesh has none; `From Points` paints
each placed mesh one solid color read by `Point Color Attribute` (default `$Color`, a Vector4); `Blended`
multiplies the mesh's colors by `Blend Attribute` (default `$Density`), where a scalar scales RGB and keeps alpha
and a Vector4 multiplies channel by channel; `None` gives the DynMesh no color layer. Before this setting existed
the node dropped vertex colors entirely: the append only copies colors into a mesh that already has a color layer.

**Get Asset Save Parameters**, in `Input Data` mode, runs once per input instead of once per node. `Asset
Attribute` (a selector, default `@Last`) must hold exactly one soft object path or string per input, normally a
`@Data` attribute. Each input comes out as a copy with the save name and folder written to its `@Data`; the output
pin takes the input's type. `Asset Name Attribute Name` and `Asset Path Attribute Name` (defaults `AssetName`,
`AssetPath`) name the attributes written, in every mode.

**DynMesh | Save Static Mesh** saves every DynMesh on `In`, with the engine node's options (materials from the
DynMesh, Copy Mesh To Asset Options, Mesh Write LOD, save on export). `Asset Name` and `Asset Path` are String
shorthands, constant or `@Data` (defaults `@Data.AssetName`, `@Data.AssetPath`), so either can come from each
mesh. A constant `Asset Name` given more than one mesh appends the mesh's index on the pin: `Rock_0`, `Rock_1`; a
single mesh is saved under the name as given, as the engine node does. Names are all checked before anything is
written: an empty name or folder, a missing `@Data` value, and two meshes that would be saved as the same asset
are each an error naming the input. `Open Save Dialog` is off by default and is ignored, with a warning, for more
than one mesh. `OutAssetPath` gives one attribute set per saved mesh, in input order, with the asset in
`Output Asset Attribute Name` (default `AssetPath`, the engine's) and the mesh's tags and `@Data`. Editor only.

**Generate Simple Collision** (2026-12-18, `Settings|Collision`, off by default) gives each saved asset simple
collision made from its mesh, with Geometry Script's *Set Static Mesh Collision From Mesh*. `Collision Options` is
`FGeometryScriptCollisionFromMeshOptions`: `Method` (Aligned Boxes, Oriented Boxes, Minimal Spheres, Capsules, Convex
Hulls, Swept Hulls, Min Volume Shapes, Level Sets; one shape per connected part of the mesh), the Auto Detect
switches and `Min Thickness` for Min Volume Shapes, `Simplify Hulls`, `Convex Hull Target Face Count`, `Max Convex
Hulls Per Mesh` and the Convex Decomposition values for Convex Hulls, `Swept Hull Simplify Tolerance` and `Swept Hull
Axis` for Swept Hulls, `Remove Fully Contained Shapes` and `Max Shape Count`. Its `Emit Transaction` is not used: the
node opens no undo transaction. `Mark Collision As Customized` (on) keeps a reimport from regenerating the
collision. The shapes replace any simple collision the asset had and are made from the mesh written to LOD 0, after
every LOD is written and the asset rebuilt; the engine function rebuilds the body setup's physics meshes and nav
collision and marks the package dirty. It runs on the game thread, where the node writes the asset. A method that
makes no shapes is a warning naming the input and asset. With the switch off the asset's collision is not touched,
as before. `DynMesh | Write LODs` and `DynMesh | Spawn` build their assets and components on other paths and do not
have the option. Coverage: `PCGUtils.DynMesh.SaveStaticMesh.Collision`.

### LODs

The chain carries a whole LOD chain when asked:

```
asset list -> From Static Mesh (All LODs) -> Paint Vertex Color (Paint LODs From Highest Detail)
           -> Get Asset Save Parameters (Input Data, Asset Attribute @Data.SourceMesh) -> Save Static Mesh (Save LODs From Attribute)
```

- **From Static Mesh** writes `@Data.LOD` (int32, the LOD read, 0 the most detailed) and `@Data.SourceMesh` (soft
  object path, the asset read) on every DynMesh, by default; both names are settings with toggles. With `All
  LODs` each mesh gives one DynMesh per LOD, LOD 0 first, and `Requested LOD Index` is unused. Source Model reads
  every stored source LOD, Render Data every render LOD, and Max Available a source LOD where the asset stores one
  and the render LOD where the LOD is auto-generated (it has no source mesh). Hi-Res Source Model has one LOD. A
  LOD that cannot be read is an error naming its LOD; the others are still made.
- **Paint Vertex Color**'s `Paint LODs From Highest Detail` paints each mesh's LOD 0 only and copies its colors
  onto the other LODs. See `PCGUtilsPainter.md`, "LOD groups".
- **Save Static Mesh**'s `Save LODs From Attribute` turns meshes that would save to the same asset into its LODs,
  each written to the LOD its `LOD Attribute` (default `LOD`, int32 or int64) names, instead of an error. A
  constant Asset Name is then not numbered. One asset's LODs must run 0, 1, 2... : a gap, two meshes for one
  LOD, a missing or non-integer LOD attribute, and a negative LOD are each an error naming the inputs, and that
  asset is not saved. LOD 0 sets the material slots; the asset is rebuilt once after every LOD is written, and
  LODs an existing asset had past the last one written are removed. `Mesh Write LOD` is unused in this mode.
  Outputs stay one per mesh, in input order. Coverage: `PCGUtils.DynMesh.SaveStaticMesh.LODsRoundTrip`.
  **Save High Quality Source From Attribute** (on by default, inside Save LODs From Attribute): a mesh whose
  `High Quality Source Attribute` (default `IsHighQualitySource`, bool, optional per mesh) is true is written to its
  asset's Hi-Res Source Model, the high-detail mesh Nanite builds from, and its LOD attribute is not read. A mesh
  without the attribute is a LOD; one with another type is an error. Each asset takes one source (two is an error
  naming both inputs) and still needs a LOD 0 (a source alone is an error). It is written after the LODs without
  replacing materials, which the engine refuses for the Hi-Res Source, so it indexes LOD 0's slots. An asset given
  no source keeps the Hi-Res Source it had. Engine Save Dynamic Mesh To Asset writes one mesh to one LOD or the
  source per call. Coverage: `PCGUtils.DynMesh.SaveStaticMesh.HighQualitySource`.
- **Generate LODs** makes the chain from one high-detail mesh instead of reading it from an asset:

  ```
  high-detail DynMesh -> Generate LODs -> Paint Vertex Color (Paint LODs From Highest Detail) -> Save Static Mesh (Save LODs From Attribute)
  ```

  Each input gives one decimated copy per LOD, LOD 0 first, each the input reduced (tags, `@Data`, materials and
  target actor kept), with `@Data.LOD` (int32) written. Every LOD is decimated from the source with Geometry
  Script's quadric simplifier (`Simplify Options`, advanced), never from the LOD before, so each value means what
  it says; LOD 0 may be reduced too. **List** mode has one entry per LOD, read as a `Metric`: Decimation Ratio
  (fraction of triangles *removed*, 0 to 1: the inverse of Decimate's `Ratio`, which is the fraction kept), Max
  Triangle Count, or Tolerance (cm, Geometry Script's Simplify To Tolerance). Defaults: three entries, 0 / 0.5 /
  0.8, `@Data` attributes `LOD0Ratio` / `LOD1Ratio` / `LOD2Ratio`; an entry added in the Details panel names
  `LOD<n>Ratio`. **Automatic** mode takes `LOD Count`, LOD 0's reduction as a decimation ratio or a max triangle
  count (the ratio then worked out from each source's triangle count), and `Reduction Per LOD`: each later LOD
  removes that fraction of the previous LOD's triangles. All of these are input shorthands. `Group Attribute`
  (default `SourceMesh`, optional) groups each input's LODs for Paint Vertex Color: an input that already has it
  keeps its value, otherwise it gets its index on In. `Output High Quality Source Mesh` adds the unchanged input
  before its LODs with `@Data.LOD` -1 and `@Data.IsHighQualitySource` true (false on every LOD). Save Static
  Mesh writes it to the asset's Hi-Res Source Model in the same call (below), so the whole set needs no branching. Settings are checked one by one (empty or equal
  attribute names, empty list); a bad per-input value is an error naming the input and entry, and that input
  gives no outputs. A LOD with more triangles than the one before is a warning. Every LOD of every input
  decimates in parallel (`Disable Parallel`, advanced, and `pcgutils.ParallelInputs` force serial). Coverage:
  `PCGUtils.DynMesh.GenerateLODs`.

All three copy `@Data` value by value through `PCGUtilsDataDomain` (PCGUtilsCore), as Path To Mesh does, so inputs
whose `@Data` is inherited from upstream data work. **From Points** uses it too; it used the engine's
domain copy before, which can fail the same way. Coverage: `PCGUtils.DynMesh.FromStaticMesh`,
`PCGUtils.AssetManagement.GetAssetSaveParameters`, `PCGUtils.DynMesh.SaveStaticMesh`.

## Simplification

**DynMesh | Simplify** is the one node that reduces triangles, with every method in its Mode (2026-12-18). Geometry Script's:
Planar (the default), Polygroup Topology, Triangle Count, Vertex Count, Tolerance, Edge Length and Cluster Edge Length.
Blender's Decimate modifier's: Ratio (Collapse), Un-Subdivide and Planar (Angle Limit). The palette has two entries,
`DynMesh | Simplify` and `DynMesh | Decimate`, which is the same node set to Ratio. Simplify is also found by the words of
the Geometry Script functions it runs ("apply simplify to tolerance"). The separate Decimate node is hidden from the
palette; saved ones still load and run. It uses the standard unified DynMesh/Selection input plus optional Selector, and the same immutable operation supports
deferred Builder chains. Selection regions are restored before optional ID compaction.

**DynMesh | Merge** welds vertices, like Blender's Merge menu. It is one node with four palette entries, set by
`Mode`:

- **DynMesh | Merge by Distance** welds vertices closer than `Merge Distance` (chained: A near B and B near C welds
  all three). `Average Position` puts the welded vertex at the average; off, at the lowest-ID vertex.
- **DynMesh | Merge at First**, **at Last** and **at Center** weld groups of vertices, however far apart. These modes
  add a required **Groups** pin between `In` and `Selector`. Each point data on it is one group; each point names a
  mesh vertex through `Vertex Index Attribute` (default `VertexIndex`, what To Points and Selection To Points write);
  point order is selection order, so sort the points to choose which vertex is first or last. The welded vertex
  ends up at the group's first vertex, its last vertex, or the average of its vertices.

A DynMesh Selection or Selector limits which vertices may be welded in every mode. `Average Colors` gives a welded
vertex the average vertex color of its group.

**Matching groups to meshes.** With one mesh on `In`, groups without a mesh ID apply to it. With several, each
group's `@Data` mesh ID (see [Mesh identity](#mesh-identity)) says which mesh it belongs to; a group with no ID is
an error naming the group, and a group whose ID matches no mesh is a warning. A group read off its mesh before a
topology-changing node has a different operation count from the mesh: the weld is still done and a warning says so
(`Warn On Stale Groups`). Vertex IDs that are not vertices of the mesh are skipped and counted in a warning. Group
modes read a Builder as its mesh.

**How the weld works.** The shared core is `PCGUtilsMeshWeld` (`PCGUtils/Public/DynamicMesh/PCGUtilsMeshWeld.h`):
every vertex of a group is moved to the group's position, then welded to the kept vertex with
`FDynamicMesh3::MergeVertices`, which carries UVs, normals, colors, material IDs and PolyGroups along. A weld the
mesh cannot hold (three triangles on one edge, or two triangles on the same three vertices) is refused by the mesh
and leaves those vertices separate at the same position, reported in a warning in group modes. No triangle is
removed and re-added, which is what used to open triangular holes and strip UV layers. Coverage:
`PCGUtils.DynMesh.Merge`.

The three **Decimate modes** of Simplify work on faces and can read their settings from @Data:

- **Ratio (Collapse)** reduces to a fraction (`Ratio`) of the triangles with Geometry Script's quadric simplifier. The
  optional `WeightMapName` names a vertex weight map that steers where detail is kept, like Blender's vertex group,
  scaled by `WeightFactor` (negative inverts it). A missing map is an error naming the map. A selection
  is decimated in place (see below). Blender's Symmetry and Triangulate options are not implemented.
- **Un-Subdivide** reverses grid subdivision: each pass merges every 2x2 block of quads into one quad. It pairs
  triangles into quads, labels each vertex as an original vertex, an edge midpoint or a face center, and removes
  the face centers and edge midpoints. Labels are vertex classes, not grid directions, because the two grid
  directions swap around a pole such as a cube corner. Each connected patch tries all four labelings and keeps the
  one that puts poles on original vertices. A face center needs four nearly coplanar quads, so creases survive.
- **Planar (Angle Limit)** merges faces whose normals differ by less than `AngleLimit` into regions, removes every vertex inside a
  region and every outline vertex whose bend is under the limit, then flips edges toward a Delaunay triangulation.
  Delimit by Material (on), Polygroup, UV Seams (on) and Normal Seams. `bAllBoundaries` drops all removable outline
  vertices regardless of angle.

Un-Subdivide and Planar live in `PCGUtilsDynMeshDecimate` (`Geometry/PCGUtilsDynMeshDecimate.h`). They are written
from Blender's documented behaviour, not translated from its GPL source, so they ship under the plugin's MIT
license. Every change goes through `FDynamicMesh3` collapses and flips, so UVs, normals, colors, material IDs and
polygroups stay consistent. Unselected triangles are locked. When a straight-outline vertex cannot collapse
because its triangle fan reaches other vertices on the same line, flips inside the region reduce its fan first.

On the test meshes, Planar (Angle Limit) at 5 degrees gives the same triangle count and smallest angle as Geometry
Script's Planar (box 432 to 12, grid 288 to 2, capped cylinder 384 to 92). The differences are the extras: delimits,
selections, `bAllBoundaries`, and an angle limit that also merges curved surfaces at large angles. Coverage:
`PCGUtils.DynMesh.Decimate`.

**Simplifying a selection (2026-12-17).** Simplify's Ratio, Planar, Triangle Count, Vertex Count,
Tolerance and Edge Length modes run the engine simplifier through `PCGUtilsDynMeshSimplify::ApplySimplify`, on the
whole mesh with every vertex of an unselected triangle pinned. Unselected triangles keep their positions and
attributes, and a closed mesh stays closed. Before this, the selection was cut out, simplified and welded back; the
simplifier moved the cut-out border, so the weld left holes. With a selection, a target count means the selected
triangles (or the vertices they use).

Simplify's Polygroup Topology and Cluster Edge Length modes rebuild and renumber the mesh they are given, so a selection is
still cut out there. Its border vertices are kept, and the result is joined back by matching border edges by position,
not by ID. Cluster Edge Length also keeps any open edges of the mesh that the selection touches. If a rebuilt selection
does not fit its border, the node warns and leaves the mesh unchanged.

Do not call Geometry Script's `ApplySimplifyToTriangleCount`, `...VertexCount`, `...Tolerance` or `...EdgeLength`
directly. In UE 5.8 they never set `TMeshSimplification`'s `MeshBoundaryConstraint`, `GroupBoundaryConstraint` and
`MaterialBoundaryConstraint`, which have no default value and are read after every collapse, so the same input could
give a different mesh on each run. `ApplySimplify` sets them. Coverage: `PCGUtils.DynMesh.Decimate.SelectionBorder`.

**Dark triangles after Simplify** usually come from earlier in the chain. In the tidepool Builder
(`Builder_Box_Tidepool`: Box with 2/2/6 steps, then Bevel 21, Taubin Smooth, Simplify Planar), the Bevel is wider
than half the step spacing. Neighbouring bevels overlap and fold, giving about 110 triangles that face inward
before Simplify runs. Simplify adds none. Keep a bevel under half the smallest step spacing, or simplify before
bevelling. The Properties node's inverted-normal count shows the fold.

The simplification itself lives in `FPCGDynMeshSimplifyParameters` / `PCGUtilsDynMeshSimplify::ApplySimplify()`
(`Geometry/PCGUtilsDynMeshSimplifyParameters.h`), so code outside a graph, such as the Static Mesh Brush cache,
runs exactly the same simplifier as the node.

## UVs

Every UV node derives from `UPCGDynamicMeshUVProcessBaseSettings`: standard DynMesh/Selection input and Selector,
a `UV Layer` to write (created if missing, other layers untouched), and the selection preserved, since only the
overlay changes. A selection limits a node to its triangles. The shared helpers in `Geometry/PCGUtilsDynMeshUVRegion.h`
make that safe: `Gather` copies a region's UVs out keeping which corners share a UV, the node edits them, and
`WriteBack` puts them in again. A whole-mesh region rebuilds the overlay; a partial one gets new elements, so a UV
shared with an unselected triangle is split rather than dragged along. `RunOnRegion` runs a whole-mesh Geometry Script
function on a submesh of the region (or a copy of the mesh) and writes its UVs back, which is how whole-mesh-only
methods honour a selection.

| Node | What it does |
| --- | --- |
| **Auto UV** | One node for Geometry Script's automatic unwraps; `Method` is first and shows under the title: Patch Builder, XAtlas, or per-island Conformal / Spectral Conformal / Exponential Map (Recompute UVs, islands from polygroups or existing UV islands, packed afterwards with the Blender-style packer unless Pack Islands is off). A selection is unwrapped on its own, into its own unit square. |
| **Project UVs From Bounds** | Maps a box exactly onto UV 0 to 1, Planar along X, Y or Z, or Box (each triangle along its dominant normal axis, the three mappings overlapping). The box: Each Input, All Inputs (one shared texture), the optional Bounds pin (bounds of any spatial data: sample a box placed in the level), or Custom; then Padding (cm) and Square (short side grown about the centre). World space by default (target actor transform applied). The box used is written to `@Data.UVProjectionMin` / `UVProjectionMax` (Vector, names are settings), so `Position = Min + UV * (Max - Min)` on the projected axes: the texture-to-world mapping a render target, distance-field bake or compute pass needs. |
| **Project UVs** | (Existing) planar projection from projector points, scale in UV per cm; with several projectors each triangle picks the one it faces most. |
| **Pack UV Islands** | After Blender's Pack Islands, Bounding Box shape method (`Geometry/PCGUtilsDynMeshUVPack.h`): Average Island Scale, Scale (fill the square or keep size), Rotation (None, Cardinal, Axis Aligned = turn to the smallest-area box, Any = both), Margin Method Scaled / Add / Fraction as Blender defines them, half a margin at the square's edges. Packing is bottom-left skyline, largest first, with the largest fitting scale found by bisection. Or Geometry Script Repack. Concave/Convex shapes are not implemented. |
| **Transform UVs** | Scale, rotate (degrees, counter-clockwise), then translate about the UV origin, the region centre, each island's centre or a custom pivot. All three are input shorthands (`UVTranslation`, `UVRotation`, `UVScale`). |
| **UV Channels** | Copy From Layer (follows the selection), Clear (follows the selection), Set Layer Count (whole mesh, 1 to 8). Settings are checked before the target layer is created, so an error leaves the mesh untouched. |
| **Texel Density** | Scales islands so Texture Resolution pixels give Texel Density px/m (both shorthands): Each Island about its centre, or Whole Region by one factor keeping the layout. Area is in mesh units (cm), ignoring actor scale. |

Lightmap channel: UV Channels (Copy UV0 to UV1) or Auto UV on layer 1, then Pack UV Islands on layer 1 with
Fraction margin about 2 / lightmap resolution. Coverage: `PCGUtils.DynMesh.UV`.

## Tangents

**DynMesh | Compute Tangents** (`Elements/Attributes/PCGDynMeshComputeTangents.h`) computes the tangent and bitangent
overlays of the whole mesh from its normals and `UV Layer` (default 0), with Geometry Script `ComputeTangents`.
`Tangent Type` is Fast MikkT (default, close to a static mesh build), Standard MikkT, or Per Triangle. A missing normal
overlay or an out-of-range UV layer is a warning, and the mesh passes through unchanged.

Run it after the last boolean, append or merge and before Spawn Dynamic Mesh. A spawned Dynamic Mesh Component
defaults to Externally Provided tangents. If any piece of a merged mesh brought tangents, triangles from a piece that
didn't (a mesh built in code, the cut faces of a boolean) have none. Without any tangents, the component makes a frame
from the normal alone. Either way a normal-mapped material lights those triangles differently: a seam that shows when
lit but not in Unlit. A Difference boolean also negates any tangents the cut mesh had, along with its normals.

Whole mesh only: tangents are averaged across neighbouring triangles, so a partial recompute would leave a seam at
the selection's edge. A selection or Selector is ignored, with a warning. Coverage: `PCGUtils.DynMesh.ComputeTangents`.

## Sharp edges and UV seams

**DynMesh | Set Sharp Edges**, **Clear Sharp Edges**, **Set UV Seams** and **Clear UV Seams** are one node
(`Elements/Attributes/PCGDynMeshEdgeSeams.h`) over the engine's `FDynamicMeshEditor::CreateSeamsAtEdges` /
`RemoveSeamsAtEdges`. The normal variants recompute the normals at the changed edges. With no Selector it works on
every edge. Faces convert to edges as Blender's Shade Flat / Smooth does: Set uses every edge of the faces, Clear only
the inner edges. An optional Angle Threshold keeps flat edges for Clear and creases for Set. Builder parity included.
Full page, with the Disc -> Extrude to Cylinder recipe: `Docs/PCGUtilsDynMesh/SharpEdgesAndUVSeams.md`. Coverage:
`PCGUtils.DynMesh.EdgeSeams`.

**Normals (2026-12-18).** The same node has a third `Target`, **Normals**, which runs one of Geometry Script's
`MeshNormalsFunctions` chosen by `Normals Mode`. Each mode is its own palette entry, found by the Geometry Script
function name:

| Palette entry | Geometry Script function | Selection | Options |
| --- | --- | --- | --- |
| `DynMesh \| Recompute Normals` | Recompute Normals / Recompute Normals For Mesh Selection | followed | `Calculate Options` (Angle Weighted, Area Weighted) |
| `DynMesh \| Flip Normals` | Flip Normals / Flip Triangle Selection Normals | followed | `Flip Triangle Orientation`, `Flip Normal Direction` (both on) |
| `DynMesh \| Auto Repair Normals` | Auto Repair Normals | whole mesh | none |
| `DynMesh \| Set Per Vertex Normals` | Set Mesh To Per Vertex Normals (Computed) | whole mesh | none |
| `DynMesh \| Set Per Face Normals` | Set Mesh To Facet Normals | whole mesh | none |
| `DynMesh \| Compute Split Normals` | Compute Split Normals | whole mesh | `Split Options` (Split By Opening Angle, Opening Angle Deg, Split By Face Group, Group Layer), `Calculate Options` |
| `DynMesh \| Discard Tangents` | Discard Tangents | whole mesh | none |

Recompute keeps the sharp edges the mesh has; on a mesh with no normals it makes per-vertex normals, and with a
selection on such a mesh it warns and passes the mesh through. A whole-mesh mode given a Selection or Selector warns
and ignores it; for part of a mesh use Set / Clear Sharp Edges (a face selection is Shade Flat / Shade Smooth) or
Recompute. An Opening Angle Deg outside 0 to 180, and an extended Group Layer the mesh does not have, are each an
error naming the value. The entries set the Selector Domain to Triangle; Angle Threshold belongs to Sharp Edges and
UV Seams and is not read. Computing tangents stays on `DynMesh | Compute Tangents`. Not exposed: the per-triangle
and per-vertex list setters and getters (Set Mesh Triangle Normals, Set Mesh Per Vertex Normals / Tangents, Update
Vertex Normal), which `DynMesh | Apply Points By Vertex ID` and `DynMesh | To Points` cover. Coverage:
`PCGUtils.DynMesh.NormalsModes`.

## Smoothing

**DynMesh | Smooth** runs Uniform Laplacian or Taubin No-Shrink as one native, weighted Jacobi pass (the same
one-ring maths as Geometry Script's `ApplyIterativeSmoothingToMesh`). Each vertex's share of a move combines the
selection, Preserve Boundaries, Preserve Sharp Edges and the weight map, and applies **inside every pass**: a locked
vertex never moves and its free neighbours relax against it. Until 2026-11-18 the whole working copy was smoothed and
locked vertices were snapped back afterwards, which folded triangles along a selection's edge.

**Prevent Degenerate Triangles** (on) undoes any move that would turn a triangle over against its original facing, or
shrink it below **Minimum Triangle Area Ratio** (0.1) of its original area. Uniform Laplacian pulls a vertex toward the
plain average of its neighbours, which on a boolean's uneven triangles can lie outside them. Coverage:
`PCGUtils.DynMesh.Smooth.NoDegenerateTriangles`.

## Mesh properties

**DynMesh | Properties** writes facts about each mesh to its `@Data` domain and passes the mesh through. The
properties are split by cost, and each has its own `bOutput<Thing>` flag and `<Thing>AttributeName`:

- **Mesh Stats** (`FPCGUtilsDynMeshFreeProperties`, constant time; the Mesh Stats header, below Debug; never overridable): triangle, vertex and edge counts, Euler
  characteristic (V − E + T; 2 per closed piece without handles), whether IDs are compact, material slot count and
  slot materials, UV channel count, whether normals / vertex colors / default PolyGroups exist, and the extended
  PolyGroup layer count. Triangle and vertex count are on by default on this node.
- **Measurements** (`FPCGUtilsDynMeshComputedProperties`, one pass; groups Settings > Measurements and Settings >
  Quality): bounds min/max, surface area, volume, closed,
  open edge count, connected pieces, distinct PolyGroup count, and quality checks: degenerate triangles (area at
  or below a threshold), smallest triangle angle, triangles whose winding disagrees with their stored normals
  (*inverted normal* triangles — the dark facets left by a fold-over or stale normals), hard (normal seam) edges,
  and bowtie vertices. Only enabled properties are computed, and properties sharing a pass share it.

Properties always describe the whole mesh; a selection input passes through and does not narrow them.

**Is Closed as tags.** `Is Closed Output Mode` picks where closedness goes: `Data Attribute` (default, a Boolean in
`@Data`) or `Tag`. In Tag mode a closed mesh gets `Tag Is Closed` (default `IsClosed`) and an open one gets
`Tag Is Open` (default `IsOpen`); each has its own on/off switch, and the opposite tag is removed so a stale tag
from upstream never survives. Filter By Tag can then route open and closed meshes. A mesh with no triangles counts
as open. The other Boolean properties are attribute-only for now.

**Inline writes.** The reading and writing live in `PCGUtilsDynMeshProperties` (`Geometry/PCGUtilsDynMeshProperties.h`),
not on the node. A process node exposes a `FPCGUtilsDynMeshFreeProperties` UPROPERTY and returns it from
`GetInlineFreeProperties()`; the process base validates the names once and writes after each successful input.
Simplify, Remesh, Self Union, Merge by Distance, Delete, Planar Cut, Mirror, Array, Separate (both outputs) and
every topology-base node (Extrude, Extrude to Paths, Inset, Bevel, Fill Holes) offer this under the *Mesh Stats* header, all off by
default. Default names match the Properties node, so a renamed write before an operation (`PrevTriCount`) and a
default-named write after it can be subtracted. Builder results are the exception: realizing a Builder keeps the
mesh but not intermediate `@Data`, so a node given a Builder with inline writes on logs a note instead. Boolean
uses its own operand executor and does not offer inline writes yet. Coverage: `PCGUtils.DynMesh.Properties`.

## Offset Surface and Displace

**DynMesh | Offset Surface** grows or shrinks a mesh along its faces, with per-direction flags like the voxel node: see [Offset Surface](PCGUtilsDynMesh/OffsetSurface.md). **DynMesh | Displace** moves vertices by a texture, with mesh-UV, triplanar or planar mapping, a per-axis scale and a per-vertex Magnitude from vertex color or a Painter: see [Displace](PCGUtilsDynMesh/Displace.md) Its second palette entry, **DynMesh | Randomize**, moves each vertex by a random offset between a Min and a Max (per axis, or along the normal or a fixed direction), seeded like GC | Transform Bones so seams stay closed, with an optional Limit To Triangle Size that stops faces folding.

**Per-vertex amounts.** Displace (Magnitude), Extrude Faces and Inset Faces (Distance), Bevel Edges (Bevel Distance,
per edge endpoint) and Transform (how much of the transform each vertex gets) can vary their amount per vertex with
the shared Vertex Scale modifier: a value from a vertex colour channel or from a Painter on the node's own `Painter`
pin (evaluated only for the affected vertices, never written to the mesh), remapped through a curve and combined by
Multiply, Add, Subtract, Max or Min. The Painter pin is typed to `UPCGUtilsDynMeshVertexValueFactoryData`, an
abstract base the Painter data derives from, so this module needs no Painter dependency. A node opts in by returning
its modifier from `UPCGUtilsDynMeshProcessBaseSettings::GetVertexScaleModifier()`; the process base then adds the pin,
reports the structural change, reads a Builder as its mesh while a Painter is used, and resolves the modifier once on the game
thread; the operation calls `EvaluateVertexScale`. Displace can also take its value from a Painter (Source Painter)
in place of the texture. Details and per-node semantics: [Per-vertex amounts](PCGUtilsDynMesh/VertexValueModifier.md).

## Mesh identity

Every DynMesh has an **ID** and an **operation count**, kept in two `@Data` attributes (`DynMeshID`, int64, and
`DynMeshOpCount`, int32; both names are settings, under *Identity* on every process node).

- The ID of a mesh is its `DynMeshID` attribute when it has one, otherwise the UID of its PCG data object. So a
  mesh has an ID before any node has written one, and data read off it at any point can refer to it.
- A process node stamps its output with its input's ID: the output of Extrude answers to the ID its input had.
  `Write Mesh ID` (Advanced, on by default) turns the stamp off.
- A node that adds, removes or reconnects vertices or triangles (`ChangesMeshTopology()`: the Topology nodes) also
  raises the operation count by one. Moving vertices, UV edits and attribute edits do not. Vertex and triangle
  IDs read off a mesh are only good for a mesh at the same count.
- **DynMesh | To Points** and **Selection To Points** stamp their points with the ID and count of the mesh they read.

It exists so point data can be paired with the mesh it was read from when several meshes share a pin; the Groups
pin of DynMesh | Merge is the first reader. The code is `PCGUtilsDynMeshIdentity` (`Data/PCGUtilsDynMeshIdentity.h`).
Limits: Builders carry no identity until realized, and nodes outside the process base (Boolean's operand executor,
Append) pass through whatever `@Data` their output inherits without raising the count.

## Debugging selections and Builders

DynMesh Selection data, DynMesh Selectors and DynMesh Builders have their own entry in the engine's data
visualization registry (`PCGUtilsEditor`, `DataVisualizations/PCGUtilsDynMeshDataVisualizations`), so the usual PCG
keys show them. Geometry Collection data has the same treatment (`Docs/PCGUtilsFracture.md`, "Inspecting Geometry
Collections"); both draw through `TPCGUtilsDisplayDataVisualization` (`PCGUtilsDisplayDataVisualization.h`), with the
shared Summary/mesh layer in `PCGUtilsDataDisplay`. The usual keys:

- **A (Toggle Inspection)**, then click the output pin: the data viewport draws the mesh in grey with selected
  triangles orange and selected edges and vertices as small yellow boxes. A bound Selector draws the unselected mesh
  as a faint grey wireframe (the engine's `/Engine/EngineDebugMaterials/WireframeMaterial` in a second material
  slot), so the selection is the only solid thing in view. Since 2026-12-09 the viewport draws no wireframe overlay
  of its own; turn on the viewport's Mesh Edges show flag for plain edges. The viewport toolbar has
  a one-line summary. The attribute list has three domains: **Summary** (one row: kind, element type, selected and
  total counts, mesh counts, a Selector's settings, a Builder's chain, status and failure message), **Data** (the data's own `@Data` attributes) and **Elements**
  (one row per selected element: mesh index, element ID, position, normal).
- **D (Toggle Debug)**: the same coloured mesh is drawn in the level through the engine's DynMesh debug display.
  Only the node's first connected output pin is debug-drawn (an engine rule).
- **A Debug node** wired to a bound Selector (a Result or Selected pin, Select | Bind) draws the same thing in the
  level: the engine Debug node asks the registered visualisation for the data's class, which is ours, and we hand the
  display mesh (wireframe slot included) to the engine's DynMesh display. A rule Selector has no mesh, so it only logs
  its summary. Coverage: `PCGUtils.DynMesh.Visualization.DebugNodeDrawsBoundSelector`.

What each kind shows:

| Data | Shown |
|---|---|
| DynMesh Selection | Its mesh, the selection highlighted. |
| Builder | One preview build. By default (**Builder Preview** = As Authored) it is built at its own size with no fitting, as `Builder | To DynMesh` does. **Builder Preview** = Fitted To Preview Seed builds it on one unrotated seed at the origin whose bounds are **Builder Preview Seed Size** (100 x 100 x 100 cm) instead, exactly as Copy Builders builds it with Convert To Local Space off, so Scale To Fit, Justification and Padding all apply. Both settings are in Project Settings > Plugins > PCG Utils DynMesh, and the status line says which one was used. It is drawn with the Builder's own materials (2026-12-18). The active selection (Realize Selection, Output Selection Data) is counted and listed in the attribute list. A failed build shows Status = Failed and the logged reasons, never a crash. Downstream data never sees this mesh. |
| Selector (Bound) | A topology node's **Result** pin, or any process node's **Selected** pin (`Docs/PCGUtilsSelectors.md`, "The Selected output"). Gold pin (`FFB31A`), a child of the Selector type, so it connects wherever a Selector does. It keeps the node's outputs for display only (not part of its cache identity) and is drawn on them: realised meshes as they are, the first Builder output as its preview. Up to 16 meshes. |
| Selector (Rule) | Every other Selector (yellow pin, `EDD76C`). Not applied to anything, so nothing is drawn: the Summary lists the rule and its settings. |
| Selector (Bound by Select \| Bind or a compositor) | **Select \| Bind**, and AND / OR / NOT / Expand / Contract / Select Connected / Select Boundary fed a bound Selector. Same gold pin. The rule is solved on the bound mesh when you inspect it (memoized per data object, never per repaint): triangles orange, or edges / vertices when the rule is fixed to that domain. The Summary has Bound By (the node), Bound To (the mesh or Builder), Composition (for example `AND(By Normal [bound], In Bounds inverted)`) and the selected vertex, edge and triangle counts. |

**DynMesh | Realize Selection** also takes a Builder on its Mesh pin. It emits a Builder (the generic process
decorator, no new Builder type) whose realised mesh carries the selection as its active selection, so the next node
works on it exactly as it would downstream of the realised node. The output pin reads Builder while a Builder is
wired in, DynMesh Selection otherwise. Other selection nodes skip a Builder input with a warning naming Realize
Selection.

### Select | Bind and bound compositors

**Select | Bind** (pins: `Mesh` first, then `Selector`; output `Selector`, gold) turns any rule Selector into a bound
Selector for one mesh, so A shows it solved on that mesh. Mesh accepts DynMesh, DynMesh Selection (bound to its mesh;
its selection is not applied) or a Builder (shown through its preview). Several meshes and Selectors give one bound
Selector per pair, mesh-major, carrying both inputs' tags. A bound Selector wired in is re-bound, never nested.

Binding is for seeing, not freezing. `UPCGDynMeshBoundSelectionFactoryData` holds the rule (`Inner`) and the targets
(`BoundTargets`, display only) and evaluates by calling the rule, so a consumer selects exactly what the rule would
select, on whatever mesh it runs, in its own element type. Nothing is written to the mesh and no element IDs are
stored. The cost to a consumer is one forwarding call per Selector (`PCGUtils.DynMesh.Perf.BoundCompositorCost`
measures a three-level chain on about 100k triangles). Evaluation is lazy: solving happens only in the consumer and,
for the picture, once per data object in the inspector's memo.

Cache identity: full CRC = the rule's full CRC + each target's cheap (object-ID) CRC. A different mesh, a different
rule setting or a rebuilt upstream mesh gives a new identity; a mesh's full CRC is never taken (it would serialize
the mesh).

**Compositors and decorators.** AND, OR, NOT (`Select | AND / OR / NOT`), and Expand, Contract, Select Connected and Select
Boundary in Selector representation, emit a bound Selector when at least one input is bound and a rule otherwise.
Rule inputs mixed with bound ones are evaluated on the bound mesh like everything else. Bound inputs must share
their targets exactly; otherwise the node logs `<node>: bound Selectors on pin '<pin>' are bound to different meshes.
Input i is bound to ...; input j is bound to ...` and emits nothing. The output pin reads gold while a wire into the
Selector pin comes from a gold pin (pin types follow wires, not executions, so a yellow reroute in between shows
yellow even when the data is bound).

**Builders.** Bind on a Builder is not a chain step: the bound Selector's target is the Builder and only the picture
goes through the Builder preview. Because evaluation is the rule, Builder parity is unchanged for Bind and for
compositors (`PCGUtils.DynMesh.BuilderParity.BoundSelectors`).

**What makes a bound Selector stale.** Only the picture. Used after the mesh changed (Extrude, Remesh, a weld) it
selects what its rule selects on the changed mesh, which can differ from what A showed. A bound region-layer Selector
(Result pins, Planar Cut and Boolean outputs) selects nothing once a node drops the layer (Remesh), and a weld keeps
one face's value. No change detection is done.

**Bind vs Realize Selection.** Realize Selection is unchanged and not superseded: it applies Selectors and outputs
DynMesh Selection data (or a Builder carrying an active selection). Use Bind to look at a Selector and keep wiring it
as a Selector; use Realize Selection when a node needs selection data.

Tests: `PCGUtils.DynMesh.BindSelection.*`, `PCGUtils.DynMesh.BuilderParity.BoundSelectors`,
`PCGUtils.DynMesh.Perf.BoundCompositorCost`, `PCGUtils.DynMesh.Visualization.BoundCompositor`.

Tests: `PCGUtils.DynMesh.Visualization.*` (registration, highlight counts, tables, Builder preview equal to Realize
Builders, failure messages, rule and bound Selectors), `PCGUtils.DynMesh.RealizeSelection.Builder.*`,
`PCGUtils.DynMesh.BuilderParity.RealizeSelection`, `PCGUtils.DynMesh.BuilderParity.Sweep.AfterRealizeSelection` and
`PCGUtils.DynMesh.BoundSelector.ResultPin`.

## Node colors

Every DynMesh-family node draws in `PCGUtilsDynMeshNodeColor::Title` (`PCGUtilsCore`). PCGUtils nodes report
PCGUtils category types, which the PCG editor has no color for, so a node without an override is colorless. The
process base and the Selector/Builder/Painter provider base return the color; other nodes return it directly.
`PCGUtils.DynMesh.NodeColor` checks every node class in the DynMesh and Painter modules.

## Get Static Mesh Data as DynMesh

**Get Static Mesh Data** has two independent outputs, each with its own switch and pin:

- **Enable Points Output** (on by default) adds the `Points` pin: one point data per mesh component, one point per
  component or per instance of an instanced component. This is the node's original output. It reads no mesh
  geometry, so it costs nothing extra when the DynMesh output is off.
- **Enable DynMesh Output** (off by default) adds the `DynMesh` pin: the found meshes themselves, placed where they
  are in the level, which is what wiring the points into **DynMesh | From Points** gave, in one node.

Either, both or neither can be on. With both on the components are found once and feed both pins. With neither on
the node has no output pin, does no work and warns on the graph. A "mesh" here is one static mesh component, or
one instance of an instanced component.

**Upgrading older nodes.** Before 2026-12-09 the node had one `Output Mode` (Points or DynMesh) and one `Out` pin.
A node saved before then (custom version `GetStaticMeshDataOutputSwitches`) loads with the switch matching its
mode on and the other off, and its `Out` pin is renamed to `Points` or `DynMesh` so its wires stay connected
(`ApplyDeprecationBeforeUpdatePins`). `Output Mode` is still stored, hidden, only so old nodes can be read.

All the DynMesh settings sit in one **DynMesh** group under Settings, with Enable DynMesh Output first and the rest
hidden while it is off. The material extraction settings sit in the **Points** group, because only points carry them.

| Setting | Effect |
| --- | --- |
| `Source Quality` | Which geometry of each Static Mesh is converted. See below. |
| `LOD Index` | Render LOD only. Clamped to the asset's last LOD, with a warning naming the asset and its LOD count. |
| `Simplify` | Simplified only. The DynMesh \| Simplify settings (Triangle Count, Vertex Count, Tolerance, Edge Length, Planar, PolyGroup Topology, Cluster Edge Length). |
| `Simplify Above Triangle Count` | Simplified only. Only meshes with more triangles than this are simplified; 0 simplifies all. Low-poly meshes pass through untouched. |
| `Weld Render Data Seams` | Nanite Fallback and Render LOD only (on by default). Render data is split at UV seams and hard normals; this welds the coincident edges back so a union sees a closed surface. |
| `Merge Behavior` | `None`: one DynMesh per mesh. `All` (default since 2026-12-09; nodes saved before then keep `None`, `FPCGUtilsCustomVersion::GetStaticMeshDataMergeAll`): one DynMesh holding every mesh. `By Overlapping`: one DynMesh per island of meshes that overlap, directly or through a chain of others. |
| `Overlap Padding` | By Overlapping only. Grows every box by this many cm per side before the test (negative asks for a deeper overlap). |
| `Self Union` | Unions each output DynMesh with itself (`Self Union Options` are Geometry Script's). |
| `Convert To Local Space` | On (default) puts the DynMeshes in the PCG target actor's local space, the DynMesh convention. |

### Source Quality

| Option | Reads in the editor | Reads in a cooked build | Keeps |
| --- | --- | --- | --- |
| `Full Detail` (default, the behaviour before this setting) | The Hi-Res source model if the asset has one, otherwise source model LOD 0. For a Nanite mesh that is the full imported mesh, not the fallback. | Render LOD 0 (for a Nanite mesh, its fallback). Needs Allow CPU Access. | Everything the source has: every UV channel, vertex colours, normals, material slots, PolyGroups from the source polygon groups. |
| `Nanite Fallback` | Render LOD 0. For a Nanite mesh that is its fallback mesh, built from the asset's Nanite fallback settings; for any other mesh, LOD 0 as rendered. | The same. Needs Allow CPU Access. | UVs, vertex colours, normals, material slots. One PolyGroup per render section. Split at seams unless welded. |
| `Render LOD` | Render LOD `LOD Index` (clamped). Auto-generated LODs count; Nanite meshes usually have only LOD 0. | The same. Needs Allow CPU Access. | As Nanite Fallback. |
| `Simplified` | Full Detail, then simplified once per asset. | Render LOD 0, then simplified. | Material slots survive. UVs, normals and vertex colours are carried by the simplifier but degraded where triangles collapse; Planar and PolyGroup Topology modes keep PolyGroup boundaries, the others may merge them. |

Which option when:

| You have | And want | Use |
| --- | --- | --- |
| Low-poly meshes | anything | Full Detail (nothing to gain) |
| Nanite meshes, analysis or unions for PCG | speed, decent shape | Nanite Fallback. No simplification cost at all; the fallback is already built. |
| Meshes with authored or auto LODs | a known coarser level | Render LOD |
| Heavy meshes without a good fallback, or a precise triangle budget | a controlled reduction | Simplified, with Simplify Above Triangle Count so small meshes pass through |
| Geometry you will modify and keep | full fidelity | Full Detail |

Full Detail of a million-triangle Nanite mesh converts every one of those triangles. Simplified reads that full mesh
once and reduces it once, so its first run pays the read and the reduction; every later run only copies. Measured
on this machine (2026-12-09, headless DebugGame editor, 999,696-triangle sphere) by
`PCGUtils.DynMesh.GetStaticMeshData.SourceQuality.SimplifyMillionTriangleTiming`:

| Simplify | Time | Triangles left |
| --- | --- | --- |
| Triangle Count 10,000 | 10.3 s | 10,000 |
| Triangle Count 1,000 | 10.4 s | 1,000 |
| Tolerance 0.1 cm | 17.6 s | 6,214 |

That cost is paid once per asset and setting per editor session. A Nanite mesh's fallback is free by comparison
(built with the asset), which is why Nanite Fallback is the first thing to try. The simplifier is engine code, which a
DebugGame build still runs optimised, so a Development build should give similar numbers.

Overlap is tested on **oriented bounding boxes** (the asset's box carried by the placement's transform), not on
triangles, so two meshes whose boxes intersect but whose surfaces do not still share an island. With Self Union on
that is harmless: parts that do not touch stay separate inside the one DynMesh.

Each DynMesh carries the tags of every component in it and of their actors. `Mesh Output Attribute Name` is written
to `@Data` when every mesh in the DynMesh is the same asset, and the component settings (actor reference, component
reference, relative transform) when it holds a single component. Material attributes are for points only. Materials
are the asset's, as with From Points; a component's override materials are not read.

**Caching.** The work is done through the brush cache described below, without any brush components: each Static
Mesh is read (and for Simplified, simplified) once per Source Quality, at its own size, and every scale it is placed
at is a scaled copy of that entry, so N components or instances sharing one asset cost one read and one
simplification. Moving components afterwards redoes only placement and the self union. Each self-unioned group is stored as a combined entry keyed by its meshes, their
scales, their placement relative to each other (in the frame of one of its own meshes) and the union options. A run
where none of that changed copies the stored mesh; moving the whole group, or the PCG actor, keeps the entry;
moving, scaling, adding or removing one mesh rebuilds only the group it is in. A reimport or edit of a Static Mesh
drops the entries built from it (`OnMeshChanged`), so only the groups that use that asset are rebuilt. Groups that
are not self-unioned are not stored: appending is cheap and is redone from the per-asset entries. Set
`LogPCGUtilsDynMesh` to Verbose to see, per run, the time, the Source Quality, how many unions were reused and the
asset cache's hits, misses, reads, simplifications and scaled copies (`FStaticMeshBrushCache::GetStats()` exposes the
same counts to tests).

PCG's own graph cache cannot do this job. Every DynMesh element is declared non-cacheable by the engine
(`IPCGDynamicMeshBaseElement::IsCacheable` returns false, "to benefit from stealing data"), and an actor-data node
with `Always Requery Actors` on (this node's default, so level edits are picked up) is never cached either. So the
node keeps its own content-keyed results instead. Nodes downstream of it still run every time.

The node moved from PCGUtils to PCGUtilsDynMesh on 2026-11-24 (`Elements/Conversion/PCGGetStaticMeshData.h`), so
it calls the mesh code (`Geometry/PCGUtilsStaticMeshDynMeshOutput.h`) directly. Class and enum redirects in
`Config/DefaultPCGUtils.ini` keep saved graphs loading. It keeps its plain title and is exempt from the DynMesh
palette naming contract, because it is an actor-data node whose default output is points.
The node draws in the DynMesh family colour (it failed `PCGUtils.DynMesh.NodeColor` before 2026-12-09).
Tests: `PCGUtils.DynMesh.GetStaticMeshData.*`.

**Not shared with From Static Mesh or Builder | Static Mesh.** `DynMesh | From Static Mesh` (points to meshes) keeps
its own per-execution read: section materials, per-component vertex colours, render-data fallback, no session
cache. Giving it Source Quality means moving it onto `FStaticMeshBrushCache` (slot vs section material IDs differ,
and component vertex colours are not part of the asset key), which is a slice of its own. `Builder | Static Mesh`
already shares the cache and has its own `LOD Index` (render data); Simplified there would need the Builder's
factory to carry the simplify settings into its CRC.

## Static Mesh Brushes and the brush cache

Hand-placed `UStaticMeshBrushComponent`s are editor-only Static Meshes that feed PCG as DynMesh data. Processing
a brush (reading an LOD, baking scale, simplifying) and merging brushes (self union) only needs redoing when its
inputs change, so it happens outside the graph and is cached. **DynMesh | Get Static Mesh Brush Data** then only
copies and places the cached result.

**Where it lives.** The brush components, `AStaticMeshBrushActor`, `ADynMeshBrushActor`, `IDynMeshBrush` and the
Get node are authoring code in the `PCGUtilsComponents` module (see the README's module layout section). The
cache (`Geometry/PCGUtilsStaticMeshBrushCache.h`) and `Types/StaticMeshBrushTypes.h` stay in this module, because
the static mesh DynMesh output shares them.

**Per brush.** Each component has `Processing`: the source LOD, and an optional simplification. The cached mesh is
the Static Mesh with the component's world scale baked in, then simplified, so simplify lengths and tolerances
are world units. Moving or rotating a brush does not invalidate it; placement is applied when the node reads it.

**Per actor.** A `UStaticMeshBrushCombinerComponent` (an actor component, not a scene component) appends every
brush on its actor, self-unions the result with its `SelfUnionOptions`, and can simplify the union. The combined
mesh is stored in the actor's rigid frame (rotation and location, no scale), so moving the whole actor keeps it;
moving, rescaling, re-meshing, adding or removing a brush, or changing any brush's `Processing`, rebuilds it. Brush
order does not matter. With `Recombine When Brushes Change` on (the default), the combiner rebuilds on the next
editor tick after a brush finishes moving, after a property commit, and after a brush's Static Mesh is edited.
With it off, it rebuilds only when the node asks and finds the cached result out of date. Adding or removing a
brush is always picked up on the next request.

**The cache.** `FStaticMeshBrushCache` is keyed by content, not by component: the asset, the world scale and the
exported `Processing` text for a brush; every brush key plus its placement in the actor frame plus the combine
settings for a combined mesh. That matters because Blueprint construction scripts re-create SCS components on
every move; a re-created component with the same inputs finds the same entry. Entries are dropped when their
Static Mesh broadcasts `OnMeshChanged` (reimport, mesh editor edits, Geometry Script writes), evicted
least-recently-used past `pcgutils.StaticMeshBrushCache.MaxEntries` (256 of each kind), and never saved to disk:
the first read in an editor session builds them. `pcgutils.StaticMeshBrushCache.Clear` drops everything.

Since 2026-12-09 the cache also:

- drops an asset's entries when its *build fingerprint* changes (render data identity and derived data key, LOD
  count, per-LOD vertex and triangle counts, bounds, source model state), which catches a rebuild that does not
  broadcast `OnMeshChanged` (a script calling `Build()`);
- bounds memory as well as entries: `pcgutils.StaticMeshBrushCache.MaxMegabytes` (default 2048) caps the bytes of
  every stored mesh together (`FDynamicMesh3::GetByteCount`), least recently used first, always keeping the newest;
- builds a scale other than one as a scaled copy of the unit-scale entry when that gives the same mesh (no
  simplification) or when the caller asks for scale after processing (Get Static Mesh Data's Simplified), so one
  asset is read once whatever its scales;
- counts hits, misses, reads, simplifications, scaled copies and fingerprint invalidations (`GetStats`, `ResetStats`).

Lookups (`FindBrushMesh`, `FindCombined`, the counters) are safe from any thread; building reads the asset, whose
mesh descriptions load lazily and are not thread-safe, so it stays game thread only. Get Static Mesh Data runs on
the game thread (the engine's actor-data element is main-thread only), as does Builder | Static Mesh's read.
**On disk:** not built. The plugin's `PCGUtilsDataCache` stores PCG data collections as assets; a disk tier for
these meshes would key a saved `FDynamicMesh3` by asset path, render data derived data key and processing text,
and is worth it only if a measured first-run cost (see the timing above) hurts across sessions. The
brush's `Rebuild Processed Mesh` and the combiner's `Recombine Now` buttons force a rebuild.

**The node.** `Source` picks the meshes per actor:

| Source | Actor with a combiner | Actor without one |
| --- | --- | --- |
| Automatic (default) | combined mesh | each brush |
| Combined | combined mesh | warning, actor skipped |
| Individual | each brush | each brush |

Automatic never emits both for one actor. Combined meshes get the `Combined Tag` (default `Combined`), meaning
they are already one self-unioned solid, so a graph can skip DynMesh | Self Union for them. Every output carries
the actor's tags plus the brush's (or combiner's) component tags. The inherited component filter applies to
separate brushes only; a combined mesh always holds every brush on its actor. `Convert World To Actor Local`
(on by default) puts the result in the PCG target actor's space, matching the module's local-space convention.
Materials are the Static Mesh asset's slot materials, not the brush's visualisation override material. Coverage:
`PCGUtils.DynMesh.StaticMeshBrush.Cache`.

## Selection modifiers

**Select | Interior Faces** exposes the first Blender Select by Trait predicate. It selects faces whose three
geometric edges each have more than two face users. Because `FDynamicMesh3` cannot store a topological edge with
three incident triangles, coincident split vertices are clustered by the configured tolerance before face users
are counted.

**Select | By Mesh Occlusion** is Select | By Self Occlusion with the blockers on a separate **Occluders** pin.
It fires a ray from each vertex (or triangle centroid) along **Trace Direction** and selects the elements whose ray
hits one of the occluder meshes (**Result** = Occluded) or reaches **Maximum Distance** clear (Unoccluded; 0 means
unlimited). Several occluders act together. Each mesh, tested and occluder, is placed by its own target actor
(**Convert To Local Space** (top of the panel, Space header), on by default), so rays and distances are in world space. **Include Self** also lets
the tested mesh block its own rays. **Normal Offset** and **Direction Offset** move each ray's start off the surface.
The ray tests live in `PCGUtilsDynMeshOcclusion::FOccluderSet` (`Geometry/PCGUtilsDynMeshOcclusion.h`), which the
PCGEx point filter **Filter : Mesh Occlusion** in PCGUtilsPCGExInterop shares. Coverage:
`PCGUtils.DynMesh.MeshOcclusion`.

The `Selector | ...` nodes (`Selector | In Bounds` and the like) put out a Selector that belongs to no domain. Drop
its wire on any DynMesh selector pin and `Selector | To DynMesh` is inserted, whose output is a DynMesh Selector
that mixes with the selectors above (`Docs/PCGUtilsSelectors.md`). They select by
points: the To node's Conversion says what stands for an edge or a triangle (its centre, its centre with the
box round it, or its vertices with an Any / All / At Least Fraction rule), placed in the world by the mesh's target
actor. `PCGUtilsDynMeshElementPoints::ElementsToPoints` is that conversion, public for anything else that wants
mesh elements as points. See `PCGUtilsSelectors.md`.

**Deprecated (2026-12-11): `Select | In Bounds` and `Select | By Distance`** (`UPCGDynMeshBoundsSelectionFactoryProviderSettings`,
`UPCGDynMeshDistanceSelectionFactoryProviderSettings`). Hidden from the palette in favour of `Selector | In Bounds`
and `Selector | By Distance`, which work on every domain (set their Domain to a mesh domain, or let the To DynMesh
node be inserted). Saved nodes still load and run exactly as before; they are not upgraded automatically. The one
feature with no general equivalent yet is In Bounds' **Compare Normal** (a direction per bounding point, below);
`AND(Selector | In Bounds, Select | By Normal)` covers the single-direction case.

Every reusable DynMesh selector exposes **Invert Selection**. Inversion is applied by the shared selector
operation, so it works consistently inside Selection Logic and other nested selector graphs. Selectors with a
native domain are automatically adapted to the consumer's vertex, edge, or face domain. **Select | By Normal**
still evaluates vertex normals directly for vertex consumers and face normals for face consumers; an edge-only
consumer such as Copy Builders receives the converted face result without a domain error.

### How a selector is evaluated

A deferred Selector is a predicate with no mesh. The node that consumes it (Bevel Edges, Extrude Faces, Build
DynMesh Selection, a process inside a Builder chain) decides the **consumer domain**: the process's required
element type (Bevel Edges: edges; Extrude and Inset: triangles), otherwise its Selector Evaluation Domain
(default Triangle). Then every element of that type is tested once. The rules, as built and covered by
`PCGUtils.DynMesh.SelectorSemantics.*`:

| Question | Answer |
|---|---|
| Which element type is tested | **Selection Domain** (below). Auto (default): the consumer's type when the selector can test it directly (In Bounds, By Distance, Inside Mesh, Vertex Color, Constant, AND/OR/NOT; By Normal for vertices and triangles); otherwise the selector's own type, converted. |
| Conversion between types | GeometryScript `ConvertMeshSelection`. With **Allow Partial Inclusion** on (default) a target element is selected when *any* incident source element is: a face test read as edges gives every edge of every passing face. Off: only target elements wholly made of selected source elements. |
| Where Invert applies | Last, per element, in the consumer domain, after any conversion. Inverting a face test read as edges gives every edge *not* touching a passing face, not the edges of the failing faces. |
| AND / OR / NOT | Each operand is converted and inverted on its own first, then the operands are combined per element in the consumer domain (or in the group's own Selection Domain, then converted). AND of "up faces" and "down faces" read as edges is the edges touching both kinds, which is usually none. NOT takes exactly one operand. |
| Priority | Only changes the order operands are tested in (higher first) so AND and OR can stop early. Operands have no side effects, so it never changes the result, and since 2026-12-09 it is not part of an AND / OR / NOT node's cache identity. |
| Builder chain vs realized mesh | A selector sees the same mesh in both: a Builder leaf applies its fitting before any process runs, and Copy Builders appends that mesh unchanged, in target-actor space. Point and mesh inputs are placed by the same target actor. Measured identical for every `Select \|` node with a moved and turned actor, a moved and turned seed, a reoriented Builder and non-uniform scale to fit. Until 2026-12-05 a topology process inside a chain passed its result faces on and the next process's Selector was intersected with them; that is fixed (only nodes saved before then keep it, see "A Builder chain is wired exactly like the realised one" under Extrude, Inset and Bevel). |
| Caching | Fixed 2026-12-05: every Selector (and every Builder, Painter and other factory) now has its own cache identity. Before, two selectors of one class with different settings looked identical to the graph cache, so changing Invert, a threshold, AND to NOT, or a Builder's dimensions could leave the old result on screen until something upstream changed. |

### Selection Domain

**Selection Domain** sits on every selector that can test more than one element type. It says which type the
selector tests, whatever consumes it:

| Value | Tests | Normal used | Position used |
|---|---|---|---|
| Auto (default) | The consumer's type, as above. Unchanged from before the setting existed. | Triangle normal; vertex normal from the normal overlay | Vertex, edge midpoint, triangle centroid |
| Vertices | Vertices | Angle-weighted average of the vertex's face normals (independent of how a flat face is triangulated: a box corner gives (1,1,1)/sqrt 3) | The vertex |
| Edges | Edges | Normalized average of the edge's two face normals; the one face on a boundary edge | Edge midpoint |
| Triangles | Triangles | Triangle normal | Centroid |

The result then converts to the consumer's type with the conversion rule above (the node's Allow Partial
Inclusion where it has one), and Invert is applied after that, in the consumer's type.

| Node | Selection Domain |
|---|---|
| Select \| By Normal | Shown: Vertices, Edges, Triangles |
| Select \| In Bounds, By Distance, Inside Mesh, By Vertex Color | Shown: Vertices, Edges, Triangles |
| AND / OR / NOT | Shown: combines in that type, then converts |
| By Face Angle, Edge Direction, Sharp Edge, Selection Boundary, PolyGroup Edges | Hidden: edges only |
| By Polygroup, By Material, Mesh Issues, Interior Faces, Triangles | Hidden: triangles only |
| From Spline | Hidden: vertices only |
| Self / Mesh Occlusion, From Points | Hidden: they have their own element setting |
| Constant | Hidden: the same everywhere |

A hidden Selection Domain set through an override to a type the node cannot test is an error naming the node, the
value and the types it can test, and the node emits no Selector.

**By Face Angle** also has **Fold**: Any (default), Convex (ridges: the outside corner of a box, a stair nosing) or
Concave (valleys: the inside corner where a tread meets the next riser). It needs consistently wound, outward
facing triangles; a flat edge is neither.

### Recipe: bevel the nosing of stairs

The nosing is the front top edge of each step, where a tread (+Z) meets its riser (-X for `Builder | Linear
Stairs`, which rises along +X). An edge normal there is (-1, 0, 1)/sqrt 2, but the inside corner where a tread
meets the next riser has that same edge normal, so a normal test alone gives 2 x Num Steps - 1 edges. Fold tells
them apart:

1. `Select | By Normal`: Reference Direction (-1, 0, 1), Scalar 0.9, **Selection Domain Edges**.
2. `Select | By Face Angle`: **Fold Convex** (the default 45 degree comparison is fine).
3. `AND` of the two, into `DynMesh | Bevel Edges` Selector.

That selects exactly Num Steps edges, the same on the Builder chain as on the realized mesh
(`PCGUtils.DynMesh.SelectorSemantics.StairsNosing`). Without Selection Domain, By Normal on Bevel Edges selects the
edges of the passing *faces* (every edge of every tread), which is what the designer saw on 2026-12-05.

### Recipe: bevel the quad edges only (stairs, coins)

A triangle mesh splits every quad with a diagonal. `Select | By Face Angle` already skips flat diagonals, but on a
curved or faceted surface (a coin's rim, a cylinder) the real modelling edges and the faceting folds have similar
angles. Select the PolyGroup borders instead: both triangles of a quad share a group.

1. Build the shape with a PolyGroup layout that borders the edges you want: `PolyGroup Mode` Per Face on a Builder
   (a box: the 12 edges; stairs: every tread/riser edge; a Star: tips, notches and cap rims), Per Quad to also get
   every height step.
2. `Select | PolyGroup Edges` (defaults) into `DynMesh | Bevel Edges` Selector.

To bevel only one face's outline, set **Filter** to Touching One Group with that group; for the edge between two
faces (a coin's top rim: top cap and side), Between Two Groups. After an Extrude or Bevel, read the result's named
layer (**PolyGroup Layer Name** = the node's Result PolyGroup Name, Between Two Groups 0 and 1) to bevel just the
new cap's rim. The same chain works on a Builder and on the realised mesh
(`PCGUtils.DynMesh.BuilderParity.PolyGroupEdges`).

### PolyGroup Edges

**Select | PolyGroup Edges** selects the edges whose two triangles are in different PolyGroups: the edges Modeling
Mode's PolyGroup selection shows, never a quad's diagonal. Edge native (Selection Domain hidden); vertex and face
consumers get any-adjacent elements, and Invert applies last. Materialized output defaults to edges.

| Setting | Meaning |
|---|---|
| PolyGroup Layer Name | Name (FName) of an extended PolyGroup layer to read; optional. None: the default PolyGroups. A name the mesh lacks is an error listing the mesh's layers |
| Include Open Boundary | Also select edges with one triangle (a hole's rim). Default on |
| Filter | All Borders (default); Touching One Group: borders with Group A on either side; Between Two Groups: only borders between Group A and Group B (an open boundary never counts) |
| Group A, Group B | Group IDs for the filters. Between Two Groups with A = B is an error naming both |

A mesh whose faces are all in one default PolyGroup (a `UDynamicMesh` always has default groups, all 0 when nothing
set them) gives no borders, and the node warns. **Meshes without useful groups make this node useless**: From
Static Mesh and welded imports usually arrive as one group, and a Boolean's result has the engine's groups (each
operand's, plus cut faces), not modelling edges. Until a PolyGroups From Angle / From Quads node exists, use
`Select | By Face Angle` on those.

### Direction comparisons

**Select | By Normal** and the normal comparison of **Select | In Bounds** share one group of settings for how
closely two directions must agree. The settings and their Details panel preview are adapted from
PCGExtendedToolkit's dot comparison.

| Setting | Meaning |
|---------|---------|
| Domain | Whether thresholds are dot products (1 same, 0 perpendicular, -1 opposite) or angles in degrees (0 same, 90 perpendicular, 180 opposite) |
| Comparison | The operator. The default, greater or equal, passes directions at least as close as the threshold |
| Unsigned Comparison | Compare magnitudes, so a direction and its opposite count as the same |
| Threshold Input | Constant, or read from an attribute |
| Threshold (Attr) | The attribute, a number read in the chosen domain. Required when Threshold Input is Attribute |
| Scalar / Degrees | The constant threshold. Default 0.9 |
| Tolerance | For the Nearly Equal comparisons only |

The preview arc above the settings shows which directions pass. A threshold attribute holding a value outside
its domain is an error naming the attribute, the value and the index.

Where a threshold attribute is read from depends on the node. **Select | By Normal** has no points, so it reads
a Data-domain attribute (`@Data.Name`) of the mesh it is evaluated on. **Select | In Bounds** reads it from its
Points input, one value per point.

A **Select | By Normal** node saved with the single `Dot Threshold` setting keeps that threshold: it is moved
into the comparison settings when the node loads. Its `Dot Threshold` override pin no longer exists.

### Normals inside bounds

**Select | In Bounds** has **Compare Normal**. When on, an element is selected only if it lies in a point's
bounds *and* its normal agrees with a direction that point supplies. The reason this is one node, and not
Select In Bounds combined with Select By Normal through Selection Logic, is that each point brings its own
direction: one node can select the faces facing one way under one point and the faces facing another way under
the next.

| Setting | Meaning |
|---------|---------|
| Normal Direction Attribute | Attribute or property of the Points input giving the direction, in world space. Any vector-convertible value; must not be zero. Defaults to `$Rotation.Forward` |
| Normal Comparison | The direction comparison above. A threshold attribute is read per point |
| Normal Overlap Mode | For an element lying in several points' bounds: `Any` selects it if it passes for one of them, `All` only if it passes for every one. An element in no bounds is never selected |

A face is judged by its face normal and a vertex by its vertex normal. An edge is judged by the faces on it and
agrees with a direction if either of them does.

### PolyGroup Selector

**Select by PolyGroup** emits a reusable `Selector`. Connect it to **Build DynMesh Selection** or any process
node's optional `Selector` input, including processes in deferred Builder chains.

- **Group IDs** selects the union of one or more IDs (default `0`). Duplicate or unknown IDs have no additional
  effect; an empty list selects nothing. **Invert Selection** complements the resolved selection.
- **Group Layer** chooses default triangle groups (including those assigned by **DynMesh Boolean**) or an extended
  PolyGroup layer by index. Missing layers report an error; evaluation never creates or changes mesh groups.
- **Group Layer Name**, when set, resolves an extended layer by name instead of using the index/default-layer
  setting. This can retrieve a topology process's named result region using group ID `1`.
- **Highest Group ID** selects the largest ID currently used by triangles in the chosen layer, evaluated separately
  for each mesh. This can isolate a recently added boolean operand group, but it does not track provenance: if the
  boolean passed through or produced no operand faces, it will select the highest remaining primary group instead.
  Hole repair or subsequent edits can also create higher groups. Use explicit IDs when that distinction matters.
- Face membership converts automatically to vertex or edge selections. **Allow Partial Inclusion** defaults to
  true (any incident selected face); disable it to require all incident faces. Existing incoming selections are
  intersected by the standard process resolver.

### Material Selector (2026-12-14)

**Select | By Material** selects the triangles whose material matches, as a Selector or (Representation) a
Selection, like By PolyGroup. A triangle's material is the DynMesh data's material list at the triangle's material
ID; a mesh with no material ID attribute has every triangle in slot 0. Triangle native (Selection Domain hidden);
vertex and edge consumers get the converted result, and Invert applies last.

| Setting | Meaning |
|---|---|
| Material | Input shorthand (`FPCGUtilsInputShorthandMaterial`). Constant: an asset picker. `@Data`: read from each mesh's `@Data` as a Soft Object Path or String attribute, default `@Data.Material`; required in that mode, the constant is never a fallback. Unused by Slot Index |
| Match | Exact Material (default): the same asset, compared by path, nothing loaded. Same Base Material: the triangle's material and Material share a base material, so instances of one parent (constant or dynamic) match each other and the parent. Slot Index: the material ID equals Material Slot, whatever the slot holds |
| Material Slot | Int, from 0. Slot Index only. Use it on meshes with no material list |

Same Base Material needs Material loaded. A constant is loaded when the node runs (on the game thread). An
`@Data` material is not loaded: it must be one of the mesh's own materials or already in memory.

A material no triangle uses selects nothing; that is not an error. Each of these is an error naming the value:
Material Slot negative; Material Slot past the end of a non-empty material list (an empty list is not checked); the
constant unset; the attribute missing, of another type, or holding an empty path; Same Base Material with a material
that is not loaded, cannot be loaded, or is not a material. Tests: `PCGUtils.DynMesh.SelectByMaterial.*`.

### Mesh Inclusion Selector

**Select | Mesh Inclusion** (formerly Select | Inside Mesh; same class, so existing graphs keep working) selects
the vertices, edges or triangles of the tested mesh by how they relate to the volume enclosed by the DynMeshes on
its `Volume` pin. **Check Type** mirrors PCGEx's *Filter : Inclusion (Dynamic Mesh)*:

| Check Type | Selects an element when |
|---|---|
| Is Inside (default) | its center is inside a Volume mesh |
| Intersects | its center is outside, and the element (grown by Expansion) touches or crosses a Volume surface |
| Is Inside or Intersects | its center is inside, or the element crosses a surface |
| Is Outside or Intersects | its center is outside every Volume mesh, or the element crosses a surface |
| Is Fully Inside | its center is inside and the element stays clear of the surface |

**Invert Selection** complements the result.

- PCGEx tests a point's bounds box. Mesh elements have no bounds, so crossing tests the element's exact shape: the
  triangle itself, the edge segment, or the vertex point. **Expansion** (constant or `@Data`, default attribute
  `Expansion`, must be 0 or greater, ignored by Is Inside) grows that shape into a capsule of that radius, so an
  element within Expansion of a surface counts as crossing. At 0, a triangle that passes through the surface
  crosses it, but a vertex crosses only if it lies exactly on it.
- Inside is the generalized winding number (`TFastWindingTree`) above **Winding Threshold** (0.5, advanced),
  so volumes with small holes or overlapping parts still have a sensible inside. Each element is tested at its
  center (vertex, edge midpoint, triangle centroid). Several Volume meshes act as their union.
- **Offset** grows (positive) or shrinks (negative) the volume by a distance from its surface, measured in the
  volume mesh's units. A small positive Offset counts elements lying on the surface as inside. A negative Offset
  keeps only elements deeper than that. Run on a boolean result against the original operand, this picks out
  the faces the boolean carved into the operand and leaves the operand's own surface out.
- **Convert To Local Space** (top of the panel, Space header) (default on) places the tested mesh and each Volume mesh by its own PCG
  target actor before testing. Disable it when they already share one space.
- A Volume input with no triangles is ignored with a warning; no usable volume is an error.

### Selection operations

Selection-transforming nodes derive from `UPCGUtilsDynMeshSelectionOperationSettings`. Their `Operation Mode`
switch provides two graph forms from the same element:

- `Selection` consumes and emits materialized DynMesh Selection data.
- `Selector` decorates an upstream Selector and emits another reusable Selector.

Expand Selection, Contract Selection, Select Connected, and Select Boundary follow this contract. Older
standalone/provider duplicates remain loadable only for graph compatibility and are deprecated.

**Expand and Contract draw compact**, titled with text (2026-12-11; the designer's icons of 2026-12-08 are
withdrawn until redrawn). The title is `Select | Expand` or `Select | Contract`, plus the Selection Domain glyph
(▲ △ ●) when the domain is not Auto. They are one settings class (`UPCGDynMeshExpandContractSelectionSettings`);
toggling Contract or Selection Domain rebuilds the node. Compact drawing hides the pin labels (`Selection`, or `Seed
Selector` in Selector representation). An override pin driving `bContract` changes behaviour but not the title.

**Random** (2026-12-11): a toggle plus the shared `FPCGUtilsRandomSubsetSettings` (Mode Count / Percent, Count,
Percent, Seed). Each iteration becomes one Geometry Script step whose changes (the elements it adds, or for
Contract removes) are cut to a random pick before the next step; Count 1 with 5 iterations adds 5 elements, each
next to what is already selected. Off: unchanged.

**Selection Domain on every decorator** (2026-12-11). `UPCGUtilsDynMeshSelectionOperationSettings` shows Selection
Domain (Auto, Vertices, Edges, Triangles) on Expand / Contract and Select Connected; Select Boundary hides it (its
output is always edges). Auto works in the consumer's element type (as a Selection, the incoming Selection's), as
before. A fixed type converts the input to that type first (Allow Partial Inclusion says how), runs the decorator
there, and converts the result to the consumer's type: Expand on Vertices of a triangle selection grows the
triangle's vertices one ring and hands the consumer every triangle touching them. As a Selection, a fixed type is
also the output's type. A type the decorator cannot work in is an error naming it. Implemented once, in
`CreateConfiguredDecorator`, through the factory's existing Selection Domain wrapper.

**Expand / Contract moved** (2026-12-11) from PCGUtilsDynMesh to PCGUtilsSelectors (`Public/DynMesh/`), so it can use
that module's shared Random settings; it is still a DynMesh-only node. Redirected in `Config/DefaultPCGUtils.ini`.
**Select | Random** (`UPCGDynMeshRandomSelectionSettings`, same folder) is new: a seeded random Count or Percent of
the mesh's vertices, edges or triangles (the type it is evaluated in), counted over the whole mesh.

Not built yet (TODO, after the Fab submission): a direction filter on Expand / Contract (the By Normal comparison
plus a space enum, and Any / All over the selected neighbours: a step only goes where it passes), a distance filter
(constant or attribute shorthand), and a min / max clamp on how many elements a step may change. They need
adjacency, which voxels and GC also have, so they belong on the shared neighbour graph rather than in one domain.
That graph exists since 2026-12-14 (`FPCGUtilsAdjacency`, see "The shared neighbour graph" in PCGUtilsSelectors.md):
vertex Expand / Contract runs on it, triangles and edges still call Geometry Script.

The compact icon brushes stay registered: the PCG editor looks compact icons up only in its own style set
(`SPCGEditorGraphNodeCompact` reads `FPCGEditorStyle`, which is not exported), so `FPCGUtilsEditorStyle` registers each
compact icon in its own set and also adds it to the registered `PCGEditorStyle` set. Brush names are
`PCGUtils.Node.Compact.<Name>`, 22 x 22; returning one from `GetCompactNodeIcon` brings it back. Tests:
`PCGUtils.DynMesh.ExpandContract.CompactIcons`, `PCGUtils.Selectors.Random.*`.

**Pin names (2026-12-11).** `DynMesh | Delete Selection` and `DynMesh | Selection To Paths` used `Selection` (and
Delete `Mesh` for its output) where every other DynMesh process uses `In` / `Out`. They now use `In` / `Out`; saved
nodes are renamed on load (`ApplyDeprecationBeforeUpdatePins`).

**`Select | AND / OR / NOT` moved** (2026-12-09) from PCGUtilsDynMesh to PCGUtilsSelectors, as the DynMesh member
of the compound selector family shared with GC, Voxel and Selector (`PCGUtilsSelectors.md`, "Compound selectors").
Saved nodes load through Core Redirects in `Config/DefaultPCGUtils.ini` and behave as before: same titles, presets,
Selection Domain, Invert, Selection representation, bound compositors. NOT with more than one input is an exact
error. PCGUtilsDynMesh cannot see the node; code that describes a composition uses
`UPCGUtilsDynMeshSelectionFactoryData::GetCompositionLabel()` and `GetChildSelectors()`.

`Select | AND / OR / NOT` evaluate their child Selectors from highest to lowest **Priority**, preserving connection
order between equal priorities (they arrive from the pin lowest first; the node re-sorts them). AND stops testing an element after the first child excludes it; OR stops after the
first child includes it. Put cheap or highly selective predicates at a higher priority to avoid lower-priority work.
NOT has exactly one child, so priority only matters when that NOT group is nested inside another group.

### Preparation and restoration

- `Region` extracts the selected triangle region. Use it when the operation may change topology and can safely be
  welded back. Finalize with `RestoreRegion()`.
- `FullMeshCopy` preserves source vertex IDs. Use it for whole-mesh-only deformations or selection-aware Geometry
  Script calls. Finalize deformations with `RestoreVertexPositions()`.
- A selection-aware operation that directly and completely edits the full copy may need no compositor, but this
  is only valid when its own Geometry Script selection scopes every changed result domain.

Attribute-only whole-mesh operations may eventually need dedicated compositors for colors, UVs, normals,
materials, polygroups, or weight maps. Do not misuse vertex-position restoration for non-position results.

## Mesh vertices to points

`DynMesh | To Points` emits one point per mesh vertex in vertex-index order. Point Z follows
the vertex normal. When a usable tangent is available, point X follows that tangent after
orthogonalization against the normal; missing, unset, zero, or parallel tangents retain the
normal-only rotation. At split overlays, the normal and tangent come from the same face corner.
World-space output rotates both directions by the target actor rotation. Vertex colors and
the optional source vertex ID are preserved.

`Mode` picks the element: `Vertices` (default, as above) or `Triangles`. Triangles mode emits one point per
triangle in triangle-ID order, at the centroid. Point Z is the triangle's own face normal (not its corner
normals, which belong to the vertices), point X follows the sum of the triangle's corner tangents when it has
them, and the color is the average of its three corners (white where the triangle has none). `Output Triangle Id`
writes the triangle ID to `Triangle Id Attribute` (default `TriangleId`, the attribute `Select | From Triangle IDs`
reads), so points filtered or edited in the graph can select their triangles again. Each mode shows only its own
ID settings.

`Select | From Vertex IDs` and `Select | From Triangle IDs` match points to meshes by Mesh ID since 2026-12-13 (Mesh ID
Attribute, advanced, default `DynMeshID`, which To Points stamps on its points): point data that carries it gives each
mesh only the points made from that mesh, so with several meshes an ID never selects on a mesh it was not read from.
Point data without it is used on every mesh. Nodes saved earlier load with the attribute None (the old behaviour). A
mesh none of the points name gets an empty selection and a warning. Test: `PCGUtils.DynMesh.SelectFromPoints.MeshID`.

`Output Vertex Index` is on by default (new nodes and existing ones that never changed it), so points can always
find their vertices again.

**Settings > Output.** `Copy Data Attributes` (on) copies the mesh's `@Data` attributes onto the points' `@Data`.
`Tag Is Closed` / `Tag Is Open` (off) tag the points of a closed or open mesh, as DynMesh | Properties does.
Under **Advanced**, `Write Mesh ID` (on) stamps the points with the mesh's ID and operation count (see
[Mesh identity](#mesh-identity)).

**Settings > Element Properties**, all off by default, each with its own attribute name:

- `Write Is Boundary`: Boolean `IsBoundary`, true for a vertex on an open boundary (a triangle with a boundary
  edge). It is only created for an open mesh unless `Always Write Is Boundary` is on.
- `Write Material Attribute`, then `Write Material ID` (int32 `MaterialID`) and/or `Write Material Assignments`
  (soft object path `Material`, the entry of the mesh's material list). A vertex takes its lowest-ID triangle's.
- `Write UV Channel Attributes`: one Vector2 attribute per entry of `UV Channel Attributes` (default channel 0 to
  `UV0`). A vertex on a seam takes its lowest-ID triangle's UV; a triangle takes its corner average. A channel the
  mesh does not have is a warning naming the entry.

`Selector From Points` uses the same compact conversion icon as `DynMesh | To Points`.

## Whole meshes on points

`DynMesh | Pack` makes one point per mesh and stores the mesh itself behind a Soft Object Path attribute;
`DynMesh | Unpack` turns such points back into meshes. See [Pack and Unpack](PCGUtilsDynMesh/PackUnpack.md).

## Coordinate spaces

PCG points, splines, and bounds are normally authored in world space. DynMesh geometry in this module is normally
target-actor-local. Nodes that combine these representations use `PCGUtilsDynMeshSpaceHelpers` or
`PCGUtilsSplineHelpers`; conversion should not be reimplemented per node.

Unreal's `UPCGDynamicMeshData` currently carries geometry and materials but no coordinate-space provenance.
Therefore automatic conversion is reliable only where the node knows the provenance of the external PCG data and
the module's local-space convention. The explicit To World/To Local nodes remain necessary for arbitrary inputs.

## Naming

PCGUtils-owned terminology uses `DynMesh` to keep node names compact and distinguish them from vanilla Unreal
Dynamic Mesh nodes. Official Unreal API types retain their engine names, including `UDynamicMesh`,
`FDynamicMesh3`, and `UPCGDynamicMeshData`.

Existing reflected element classes are not renamed merely for terminology, because that can invalidate serialized
references. Their node names, titles, data display names, and other user-facing text should use `DynMesh` now;
future C++ renames require Core Redirects.

## Painter fields

The Painter feature family — Axis Gradient Painter, Paint from Points, Painter Math, Combine Painters, Points to
Painter, and the `Paint DynMesh Vertex Color` consumer — moved into its own module, **`PCGUtilsPainter`**, which
depends on `PCGUtilsDynMesh`. See `Docs/PCGUtilsPainter.md`.

`Paint DynMesh Vertex Color` accepts Builders (2026-12-07): the paint runs when the chain is realised, with the
chain's Selectors deciding which vertices are written. It uses the process base's generic hook
`GatherDeferredBuilderDependencies`, which lets a node hand data from its other pins (the Painter) to its deferred
decorators as dependencies, so this module still knows nothing about Painters.

`Paint DynMesh Vertex Color` and `Points to Painter` remain DynMesh-specific and still derive from
`UPCGUtilsDynMeshProcessBaseSettings`; they simply live in the Painter module now. Class, struct and enum names
are unchanged — Core Redirects in `Config/DefaultPCGUtils.ini` keep existing graphs loading.

## Extension checklist

When adding an operation:

1. Classify its Geometry Script selection shape and result domains.
2. Derive from `UPCGUtilsDynMeshProcessBaseSettings` or a more specific selection-authoring/filter base.
3. Override `RequiresSelection()` and `GetRequiredSelectionDomain()` where applicable.
4. Use the default process executor when direct mutation is sufficient; otherwise use the shared resolver or Mesh
   Target handle and pass the settings object.
5. Choose a restoration strategy for every result domain the operation modifies.
6. Use shared coordinate-space helpers for world/local interaction.
7. Confirm the graph exposes a DynMesh-or-Selection input and a functional optional Selector pin, unless
   the exception is documented.
8. Use `DynMesh` in PCGUtils-owned display names and make normal settings PCG-overrideable.
9. Assume the operation runs on several inputs in parallel (see [Processing several meshes at once](PCGUtilsDynMesh/ParallelInputs.md)).
   Inside `Execute`, allocate with `PCGUtilsAsyncObjects::NewObject`, never `FPCGContext::NewObject_AnyThread`; log with
   an explicit context; keep no state shared across invocations. Read pins, settings and assets in
   `CreateProcessOperation`. If the operation can't run in parallel, override `SupportsParallelExecute()` (it depends
   on the settings) or the settings' `SupportsParallelInputs()` (the whole node), with a comment saying why.
    A node whose operation only moves vertices can also take Geometry Collections: override `AcceptsPieceInputs()` (see [Mesh nodes on Geometry Collections](PCGUtilsDynMesh/PieceInputs.md)).
10. If the operation's cost can grow much faster than its input, give the node the Optimizations header (see [Island processing and the vertex limit](PCGUtilsDynMesh/IslandProcessing.md)). Process nodes output `UPCGUtilsDynMeshData`, which is DynMesh data plus the mesh's island record.
11. Build the module and visually inspect the node's pins and overrides.
12. If one amount could vary per vertex, opt in to Vertex Scale with `GetVertexScaleModifier()` and evaluate it in
    the operation with `EvaluateVertexScale` ([Per-vertex amounts](PCGUtilsDynMesh/VertexValueModifier.md#adopting-it-in-a-node)).

## Recommended base-class evolution

The current base can be improved further:

- Run several inputs at once. Stage 1 (operations on the process base run in parallel, still on the game
  thread) is written; own-loop executors and running off the game thread are next. See
  [Processing several meshes at once](PCGUtilsDynMesh/ParallelInputs.md).

- Reuse results. Every node on the base executor has an opt-in Cache Result setting; own-loop executors (Boolean
  first) and caching a whole chain as one result are next. See [Cache Result](PCGUtilsDynMesh/ResultCache.md).

- Replace the Boolean `RequiresSelection()` with an explicit policy enum: `Optional`, `Required`, or `Unsupported`.
  `Unsupported` would document rare whole-object semantic operations such as coordinate-space conversion.
- Separate selection input/selector policy from mutation-output policy so query/conversion nodes do not inherit an
  irrelevant `bOutputSelectionData` setting.
- Add a result-domain declaration (topology, positions, normals, UVs, colors, materials, and so on) so the target
  layer can validate or select the correct compositor automatically.
- Add a space policy once PCGUtils can represent coordinate-space provenance on DynMesh data. The process base
  could then normalize inputs and outputs automatically instead of relying on per-node switches.
- Cache one resolved selector per execution and reuse it for every mesh input rather than parsing the selector pin
  for each input.
- Add automation tests covering whole mesh, materialized selection, selector selection, intersection, empty
  selections, required-selection failures, domain conversion, and each restoration strategy.

## Mesh repair

See [Mesh Repair](Mesh%20Repair.md) for Select | Mesh Issues and DynMesh | Repair Mesh: intersection, collapsed-face and sliver detection, local patch repair, optional planar cleanup, and the optional Cleanup steps (2026-12-18) that run Geometry Script's mesh repair functions on the whole mesh: Snap Open Boundaries, Resolve T-Junctions, Weld Edges, Split Bowties, Repair Degenerate Geometry, Remove Small Components, Remove Hidden Triangles, Remove Unused Vertices and Compact Mesh.

## Realize without points, Builder points round trip (2026-12-08)

Builders now work as instanced geometry, the way Blender's Realize Instances works, as well as a recipe fitted to
seed points.

### Builder | To DynMesh (2026-12-16)

The plain way to turn a Builder into a DynMesh: drag off a Builder pin and type `DynMesh`. It is Copy Builders' No
Seeds mode as its own node. No seed means no fitting, so Scale To Fit, Justification, Padding and Orientation never
apply; every leaf keeps its authored size.

It is a compact conversion node with no settings (2026-12-18): one DynMesh per Builder, with that Builder's tags, its
origin at the actor. Dropping a Builder wire on a pin that takes only DynMesh inserts it. A node saved before that
keeps its Space and One Per Builder values, including the old default of merging every Builder into one DynMesh.

It runs the same code as Copy Builders in No Seeds mode, so the meshes are identical (test
`PCGUtils.DynMesh.BuilderParity.FromBuilder`). Dropping a Builder wire on a GC pin now inserts Builder | To DynMesh. Copy
Builders' Mode dropdown no longer offers No Seeds; saved nodes in that mode load and run unchanged.

### Copy Builders: Mode and Space

**Mode** (new, overridable) is `Seed Points` (the default) or `No Seeds`.

- `Seed Points` works as before. A graph saved before this setting existed loads in this mode and behaves exactly as
  it did.
- `No Seeds` removes the Seeds pin. The node's pins are rebuilt when Mode changes, and an existing Seeds wire is
  dropped. Each Builder becomes a DynMesh as authored. Pins can't change at run time, so if an override sets No
  Seeds while seeds are connected, the node warns that the Seeds data was ignored.
- The subtitle is empty in Seed Points mode. In No Seeds mode it reads `No Seeds`, or `No Seeds, World`.

**Space** shows only in No Seeds mode. It has two values, the plugin's usual World and Actor Local pair:

| Space | Where the Builder's origin lands | Actor rotation and scale |
|---|---|---|
| `Actor Local` (default) | At the PCG actor's origin. The DynMesh's vertices are the Builder's own coordinates. | The spawned mesh moves, turns and scales with the actor. |
| `World` | At the world origin, axis-aligned and unscaled. It is placed exactly as a seed point at the world origin would be (`Identity.GetRelativeTransform(Actor)`). | Moving, turning or scaling the actor does not move the mesh in the world. A turned actor with non-uniform scale inherits the seed placement's single-transform approximation ([Coordinate spaces](CoordinateSpaces.md), D52). If there is no target actor, the node warns and places the origin as Actor Local does. |

`Convert To Local Space` (top of the panel, Space header) converts the seeds in Seed Points mode; No Seeds mode does not use it.

**How each leaf is sized with no seed.** A leaf (every Geometry Script primitive, Star and Static Mesh) builds at its
authored size with its own pivot at the Builder origin, followed by its `Local Transform`. `Scale To Fit`,
`Justification`, `Padding` and `Orientation` all describe a relation to seed bounds, so none of them applies. Orientation is not
validated either. The code is `FPCGUtilsFittingDetails::ComputeAuthoredTransform`: the one placement routine with
those steps switched off.

**Fallback for nodes that only fit to bounds.** `DynMesh | Refit` or `Retarget` with no Target fits to the seed, so
with no seed it fits to a fallback box: -50 to 50 on each axis about the Builder origin (a 1 m cube). This is the box
the editor preview used to fit everything into, from `PCGUtilsDynMeshBuilderRealization::GetAuthoredFallbackBounds`.
A Refit with a Target, and a Retarget, still fit to the Target, which is measured as authored. The leaves inside a
Retarget fit to it, because that is what the Retarget asks for.

**Output modes with no seeds.** There is one implicit seed, so:

- Per Seed and Single both give one DynMesh holding every Builder. It is tagged with the union of the Builders' tags.
  With several Builders, they are composed exactly as Seed Points mode composes them for one seed (materials rebased).
- Per Builder and Per Builder Per Seed both give one DynMesh per Builder, tagged with that Builder's tags.
- A Builder that is the whole content of its output is emitted as built, vertex and triangle IDs included. The same
  goes for one Builder in Per Seed. That is what makes DynMesh | To Points on a Builder read the same IDs.
- No `@Data` is inherited, because there is no seed dataset. The mesh identity stamp is unchanged: like a seeded output,
  the realised mesh is identified by its data UID until a process node stamps it.

**Code.** `PCGUtilsDynMeshBuilderRealization::RealizeWithoutSeeds`, with two helpers:

- `MakeAuthoredBuildContext(Context, Space, Name)` gives the one seedless build context that every consumer uses: No
  Seeds realisation, To Points, Apply Points By Vertex ID and the editor preview.
- `BuildAuthored` builds one Builder.

A seedless build sets `FPCGUtilsDynMeshBuildContext::bAuthored`, `AuthoredSpace` and `IsAuthored()`. `IsAuthored()`
is false inside a Refit/Retarget fitting scope. `Realize()` (and so `DynMeshEx | Copy Builders`) is unchanged.

**Editor preview.** The Builder preview (A / D, see [Debugging selections and Builders](#debugging-selections-and-builders))
now builds exactly what Copy Builders in No Seeds mode, Actor Local, builds. Its status line says "as authored, at
the origin". This replaces the fixed-seed row in that table: leaves are no longer fitted into a 1 m cube.

**Changed 2026-12-11.** Building as authored ignores every leaf's Scale To Fit, Justification and Padding. A shape made
from two Builders that fit differently (a Cylinder unioned with a Torus that sits at the bottom of the seed) therefore
looked different in the preview than on its seeds. The preview now builds on a preview seed by default, and As
Authored is a project setting (**Builder Preview**, with **Builder Preview Seed Size**, under Project Settings >
Plugins > PCG Utils DynMesh). Set the seed size to the size of the seeds the graph is realised on to see the same
proportions. The preview still cannot know the real seeds: it shows one seed of that size.

**Changed 2026-12-18.** As Authored is the default again: a 100 cm preview seed squashed any Builder of another shape
(a `DynMesh | To Builder` of a tall mesh, say). A Builder previews at its own size, and fitting shows where it is
placed. For a shape combined from Builders that fit differently, choose Fitted To Preview Seed.

### Copy Builders: Seed Scale (2026-12-11)

**Seed Scale** (Seed Points mode) says what a seed point's scale does.

| Seed Scale | What happens |
| --- | --- |
| Apply To Bounds (default) | The seed's scale is multiplied into its Bounds Min and Bounds Max, and the seed is then treated as unscaled. This is what an Apply Scale To Bounds node in front of Copy Builders did, so that node is no longer needed. Builders fit the box the seed shows in the level, and anything sized in cm (padding, a bevel, an inset) keeps its size. A Builder axis with Scale To Fit None reads no bounds, so the Builder is scaled by the seed on that axis (since 2026-12-16; before, the seed's scale was lost there). A negative scale no longer mirrors the result. |
| Scale Mesh | Builders fit the seed's unscaled bounds, and the built mesh is then scaled by the seed's scale, so padding and bevels stretch with it. This was the only behaviour before. |

Copy Builders nodes saved before this setting existed load as Scale Mesh and give the same result as before. For an
unscaled seed the two are the same. Code that calls `PCGUtilsDynMeshBuilderRealization::Realize` without the new
argument keeps Scale Mesh.

### DynMesh | To Points takes a Builder

The input pin (label unchanged) now accepts DynMesh or Builder. A Builder is realised as authored in **Builder Space**
(new setting, Settings > Builders, default Actor Local, the same two values as Copy Builders). The realised mesh is
then converted by the same code as any mesh, so the points are identical to Copy Builders (No Seeds, same Space)
followed by To Points:

- the same positions, normals, tangents and colours;
- the same vertex or triangle IDs;
- every attribute in the same order;
- the input's tags and the closed/open tags.

The one exception is the `DynMeshID` value, which names the mesh realised for the points: a new object each time.
The node's title stays **DynMesh | To Points**. `Selection To Points` is unchanged: it is a legacy node that takes
materialised Selection data only.

### DynMesh | Apply Points By Vertex ID takes a Builder

A Builder on the In pin gives a Builder: the generic process decorator. Its points are applied when it is realised,
so Apply sits in a Builder chain like any process.

- **Pins:** In, then Points (required), then Selector. Points used to come last. Pins are matched by label, so saved
  wires survive.
- **Pairing:** each Builder is paired 1:1 with its point input, exactly as meshes are. Each pair gets its own decorator
  holding its own point set. The point set is a data dependency of the decorator, which keeps it alive and puts its
  CRC (the cheap UID CRC) in the Builder's cache identity. The node's settings, Builder Space included, are in the
  identity too.
- **What the points mean:** the points describe the Builder as authored in **Builder Space** (new, Settings > Builders):
  what To Points on that Builder, or on its No Seeds realisation, reads. `Convert To Local Space` applies exactly as on a
  mesh.
- **No Seeds, same Space:** the points are applied as on a mesh. Realize after Apply on the Builder equals Realize →
  To Points → edit → Apply on the realised mesh, vertex for vertex.
- **No Seeds in the other Space, or Seed Points:** the subtree before Apply is built a second time as authored. The
  points are carried by the exact affine map from that build to this one: the seed's transform, scale included,
  or, if that does not fit, the Builder frames (so a Justification offset or a Retarget still works). Every vertex is
  checked. If no map carries the authored mesh onto this seed's mesh, fitting reshaped it (Scale To Fit, Padding,
  Orientation, Justification, a Refit). The seed is then skipped with an error that names the vertex, both positions,
  the distance and the tolerance, and suggests Scale To Fit None or No Seeds. So seeded realisation works for
  Builders that are not fitted to the seed (Scale To Fit None), and is refused per seed where it cannot be sound. This
  applies only with Rerun Builder Chain (Legacy) on: otherwise the edit is made on the finished mesh, which is then fitted.
- **Selection hand-off:** none, because on a mesh this node's output is always the bare mesh. Legacy hand-off never
  applies: `PostLoad` clears it, since the node could not sit in a Builder chain before.
- **Errors on a Builder** are the mesh errors, with "(Builder, seed N)":
  - a missing Vertex ID attribute is reported once, when the node runs, naming the point input and the setting;
  - an ID that cannot be read and an ID that names no vertex are separate warnings, each with the first offending
    point;
  - a count mismatch between mesh and point inputs is an error.
- **Refusals:** none. Every setting (colours, UVs, normals, Selector) works deferred.

`FPCGUtilsDynMeshProcessBaseElement::CreateDeferredBuilder` is the decorator construction that `EmitDeferredBuilders`
uses, now callable by executors that pair each Builder with its own operation. `FPCGUtilsDynMeshProcessInvocation`
now carries `BuildContext` and `ChildBuilderOperation` in deferred mode, so an operation can rebuild its input for
another context.

### Tests

- `PCGUtils.DynMesh.RealizeBuilders.NoSeeds`: the pins, the subtitle, structural Mode, placement in both Spaces with
  a moved, turned and scaled actor, authored size and output modes.
- `PCGUtils.DynMesh.BuilderParity.NoSeeds`: the harness's new `FOptions::bNoSeeds` mode. A chain realised without
  seeds must equal the chain run on the seedless-realised leaf, in both Spaces.
- `PCGUtils.DynMesh.ToPoints.Builder`: To Points on a Builder equals To Points on the realised mesh, for every
  attribute. Both Spaces, both Modes, Convert To Local Space on and off.
- `PCGUtils.DynMesh.ApplyPointsOnBuilder`:
  - the round trip in both Spaces, including normals;
  - points read in one Space and realised in the other;
  - seeded realisation following unfitted, scaled seeds;
  - a fitted Builder refused;
  - the cache identity;
  - the error messages.
- The Builder preview test now compares against No Seeds realisation and checks authored size.
