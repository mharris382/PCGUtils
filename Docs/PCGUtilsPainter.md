# PCGUtilsPainter

The Painter feature family — reusable procedural scalar/color field expressions and the nodes that apply them to
geometry. Extracted from `PCGUtilsDynMesh` into its own module because the family is growing and now targets
output surfaces beyond Dynamic Mesh.

## Module position

```text
PCGUtilsDynMesh        dynamic mesh data, selections, DynMesh processing, shared geometry utilities
      ^
      |
PCGUtilsPainter        Painter framework, generic evaluation, spatial providers,
                       DynMesh Painter integrations, Static Mesh Component Painter,
                       Point | Paint
```

`PCGUtilsPainter` **depends on** `PCGUtilsDynMesh` (and `PCGUtils`, `PCG`, `Engine`, `RenderCore`, the
GeometryProcessing modules). `PCGUtilsDynMesh` must never depend on `PCGUtilsPainter`.

## Canonical target model

Every Painter graph evaluates against a canonical `FDynamicMesh3`, whatever the original target domain. The
`FPCGUtilsPainterTarget` abstraction (`Target/PCGUtilsPainterTarget.h`) owns target conversion, LOD
propagation, and write-back; **no Painter factory contains Static Mesh, Geometry Collection, or other
target-specific logic**, and there are no per-factory LOD modes or capability flags.

```text
Original target
    -> canonical FDynamicMesh3
    -> EvaluatePainterGraphOntoTarget()  (one traversal, seam-consistent write to the primary color overlay)
    -> Target::Commit()                  (write the painted colors back; propagate to lower LODs)
```

- `FPCGUtilsPainterDynMeshTarget` — the canonical mesh *is* the input `UPCGDynamicMeshData`; evaluation writes
  in place and `Commit()` is a no-op. `Paint DynMesh Vertex Color` routes through this.
- `FPCGUtilsPainterStaticMeshTarget` — `Prepare()` builds a transient `FDynamicMesh3` of LOD0 by
  **position-welding** the render buffers: render vertices whose positions are within `CanonicalWeldTolerance`
  become one canonical base vertex, while per-render-vertex color / normal / UV differences stay in overlays.
  It records the exact render-vertex ↔ canonical-vertex ↔ color-element correspondence and builds the LOD0
  AABB tree once. `Commit()` writes LOD0's override colors straight from that correspondence, then transfers
  only the painted write-channels to every lower LOD by closest-point surface projection.

### Canonical topology: what position welding can and cannot do

Position welding merges render vertices by proximity alone. It has no access to the authored mesh's vertex
identity, so it cannot distinguish:

- **render-buffer duplicates at a UV / hard-normal / tangent / material seam** — the static-mesh build
  produces these at *bit-identical* positions, so any positive tolerance welds them back into one geometric
  vertex. This is the desired behaviour and the reason the node uses welding.
- **two authored-distinct vertices that happen to sit within tolerance** — e.g. two separate mesh pieces
  touching at a shared corner. Position welding **will merge these into one canonical vertex**, joining what
  the artist authored as separate geometry.

There is no reliable runtime signal in UE 5.8 to tell these apart. `FStaticMeshLODResources::WedgeMap`
(wedge → render-vertex) is only populated for some build configurations, and the authored `FMeshDescription`
(editor-only) would move the ambiguity into a render-vertex ↔ source-vertex position match rather than
removing it. V1 therefore accepts the ambiguity and keeps welding, because:

- seams are the overwhelmingly common case and weld perfectly (distance 0);
- the tolerance is exposed (`CanonicalWeldTolerance`, default `0.01` asset units ≈ 0.1 mm) and validated —
  negative or non-finite values are rejected with a graph warning and fall back to `0` (no welding);
- component override-color write-back is unaffected either way (it is keyed by render vertex, not canonical
  vertex).

Consequence for topology-dependent Painters (`Random Value by Mesh Island`): islands are the connected
components of this canonical mesh. A false weld can join two islands; a `0` tolerance splits every seam into
its own island. Leave the tolerance at its default unless a specific mesh needs otherwise.

**Non-manifold triangles** in LOD0 render data are *retained*: their three corners are split onto separate
canonical vertices and color elements so the canonical mesh stays a complete representation of the render
surface. A graph warning reports the count; mesh-island results near those triangles may treat the split
corners as separate islands. Only genuinely degenerate or duplicate triangles are dropped, again with a
counted warning, and their render vertices keep their base color deterministically.

The module exists for feature organisation and target expansion, not to make Painting independent of the DynMesh
toolkit. The core Painter *evaluation* API (`FPCGUtilsDynMeshPainterSample` / `...PainterValue` /
`...PainterOperation::Evaluate`) is kept geometry-agnostic so both DynMesh traversal and Static Mesh
render-vertex traversal can evaluate the same Painter expressions — but legitimate DynMesh dependencies elsewhere
in the module are expected and fine.

> Migration note: the Painter classes, structs and enums kept their names when they moved from
> `/Script/PCGKitchenDynMesh.*` to `/Script/PCGKitchenPainter.*`. Core Redirects in `Config/DefaultPCGUtils.ini`
> keep existing graphs loading. A later pass may drop `DynMesh` from the genuinely generic identifiers.

## Painter fields

Painters are reusable field expressions. A Painter evaluates either an untargeted scalar or a color with explicit
valid channels for a mesh sample containing local/world position, local/world normal, and geometric vertex
ID. A scalar does not choose its destination channel; a consuming node decides where to broadcast it. A color does
identify channels, so a consumer writes only the intersection of its requested channels and the channels supplied
by the Painter.

### Operation lifecycle: Initialize -> Prepare -> Evaluate

`FPCGUtilsDynMeshPainterOperation` runs once per operation instance, per root operation and target:

1. **`Initialize(Context)`** — validate configuration, resolve pin inputs, create and `Initialize` child
   operations. A composite (Painter Blend, Combine Painters, Selection Painter Switch) builds its children here.
2. **`Prepare(Context)`** — the optional one-off, mesh-wide topology pass a factory needs before per-vertex
   evaluation (connected components, one selector evaluation, a cached vertex lookup). The default is a no-op,
   so every existing stateless Painter is unaffected. A composite MUST call `Prepare` on its children.
   `Context.Mesh` (the canonical Dynamic Mesh) is always valid here, for every target domain.
3. **`Evaluate(Sample)`** — per vertex sample. `const`, and after `Prepare` the operation is immutable and safe
   for concurrent calls.

A failed `Initialize` or `Prepare` logs on the graph and discards the whole Painter, like any invalid factory
input. `FPCGUtilsDynMeshPainterEvaluationContext` now always carries the canonical `FDynamicMesh3` and a
`UPCGDynamicMeshData` view of it (real graph data for a Dynamic Mesh target, a transient wrapper for a Static
Mesh target); `bIsNativeDynMeshTarget` is the narrower "participates in DynMesh<->Points dataset pairing" flag
that only `Painter by Vertex ID` requires.

### Shared results

Audited 2026-12-14. What is resolved once, and what is not:

| Use | Resolved |
|---|---|
| One Painter feeding several `Selector \| By Painter` nodes, evaluated on one target (under any AND / OR, or on one pin) | Once per target. `PCGUtilsPainter::EvaluatePainterAtPoints` (`Target/PCGUtilsPainterPointValues.h`) keeps a Painter's raw values per Painter object and per set of sample points. See `PCGUtilsSelectors.md`, "Selector \| By Painter". |
| One Painter feeding several paint nodes (Paint Vertex Color, `Point \| Paint`, a process node's Painter pin) | Once per node per target. Each node runs its own `EvaluatePainterGraph`. |
| One Painter used twice inside one Painter chain (both inputs of `Painter \| Blend`, a Combine channel and a Blend input, a Selection Switch branch) | Once per use. Each composite calls `CreateOperation` on its children (`PCGDynMeshPainterMath.cpp`, `PCGDynMeshCombinePainters.cpp`, `PCGUtilsPainterDecorator.cpp`, `PCGDynMeshSelectionPainterSwitch.cpp`), so a shared child gets one operation per parent: its `Initialize` and `Prepare` run again (the Blur's mesh-wide pass, the Distance painter's lookup), and it is evaluated again for every vertex. |

The last row is not fixed. The fix is to let one prepared tree hand out one operation per Painter object: a map on
`FPCGUtilsDynMeshPainterEvaluationContext`, a helper the four composites call in place of `CreateOperation`, and a
guard so `Initialize` and `Prepare` run once on a shared operation. Evaluate is already const and safe to share.

The Painter providers:

- **Bounds Brush Painter**: prepares world-space PCG points as independently sized brushes. Point Bounds mode fits an
  oriented ellipsoid to each point's transformed bounds, including non-uniform extents; Attribute mode reads a
  uniform world-space radius from a normal input selector (default `Radius`). Values use a selector defaulting to
  `$Density`. An optional inner-radius selector (default `InnerRadius`) creates a solid homothetic core, after which
  the falloff begins. `Falloff` is the shared Curve Controls (see [Shared falloff](#shared-falloff-curve-controls));
  the weight is `1 - Falloff(t)` from the core (t = 0) to the edge (t = 1), default Smooth. Hard gives full weight
  everywhere inside the brush, its edge included. Every falloff but Hard is raised to a per-point power read from a
  selector defaulting to `$Steepness`, or a constant power. `Reduction` (the shared `EPCGUtilsBlendOperator`,
  offering Max/Min/Add/Multiply; Nearest and Average delivered by an override are an error) is followed by the
  explicit `Clamp Value` option, which clamps the final result to `[0,1]`.
- **Gradient Painter** (`Painter | Linear Gradient`, `Painter | Radial Gradient` and `Painter | Cylindrical Gradient`,
  one class with three palette entries; the node title follows `Shape`; `axis` is a search keyword, and the duplicate
  `Painter | Axis Gradient` entry was withdrawn on 2026-12-10, its placed nodes load as Linear):
  evaluates a clamped distance between two values, in either DynMesh-local or world space, with optional inversion
  and a `Remap`. **Shape** (2026-12-10) says which distance:
  - **Linear** (default, the Axis Gradient before 2026-12-10): the projection along a normalized Axis, 0 at Start
    Distance and 1 at End Distance.
  - **Radial**: the straight-line distance from the origin (a sphere). Axis is hidden and ignored.
  - **Cylindrical**: the distance from the infinite line through the origin along Axis (a cylinder).

  Radial and Cylindrical use **Inner Radius** (where the gradient is 0, default 0) and **Radius** (where it reaches
  1, default 100) instead of Start/End; Radius must be greater than Inner Radius, and the error reports both. **Remap**
  (the setting named `Curve` in C++, now Curve Controls) shapes the 0..1 value after Invert: Linear (default) leaves it
  unchanged. An older graph that set a curve asset on the old `Curve` setting loads with Falloff Curve and that asset;
  the asset is now loaded when the node runs (before, an asset that was not already in memory was silently ignored).
  Two options measure from the mesh instead of from typed numbers:
  - **Origin Mode = Bounds Relative**: Origin Alignment picks, per axis, a point of the mesh's bounding box (the
    same alignment controls as Planar Cut's Bounds Relative mode; defaults are centered X/Y, bottom Z). Origin then
    becomes an offset from that point. Choosing it in the panel also turns Distances Relative To Bounds on, and
    choosing Absolute turns it off (2026-12-18); either can be changed afterwards. An axis whose alignment is off stays at 0.
  - **Distances Relative To Bounds**: shows **Start Distance Relative** (0) and **End Distance Relative** (1), or **Inner
    Radius Relative** (0) and **Radius Relative** (1), in place of the distances in cm, which keep their own values
    (2026-12-18; a node saved before with this on has its values and wires moved to the relative settings). Start and End
    are then multiples of the *span*, the distance a ray from the
    origin along Axis travels before it leaves the bounding box through the far side. Origin at the bottom and
    Axis up gives 0 = bottom and 1 = top, the usual ground gradient, with no Bounds From Mesh or math nodes. The
    span is measured from the origin, so an origin below the box spans to the top, and one in the middle spans half.
    If the line through the origin misses the box, the origin slides sideways (perpendicular to Axis) onto the
    nearest parallel line that touches the box. The span is then measured along that line, still from the origin's
    position along Axis. If the box is wholly behind the origin, the box's thickness along the axis is used. A mesh
    with no extent along the axis turns the gradient into a step at the origin. For **Radial** and **Cylindrical**,
    Inner Radius and Radius are multiples of the largest distance from the origin (Radial) or from the axis line
    (Cylindrical) to a corner of the box, so Radius 1 reaches the farthest corner
    (`PCGUtilsAxisGradientBounds::FarthestCornerDistance`).
  - **Range Fit** (2026-12-08; shown with Distances Relative To Bounds) picks what one unit of Start/End is, with
    the Builder fitting vocabulary (`EPCGUtilsScaleToFit`). **Fill** (default) is the span above, the behaviour before
    this option, so existing graphs are unchanged. **Min**, **Max** and **Average** make one unit the box's shortest,
    longest or average side, so a gradient keeps its proportions on a long thin mesh instead of stretching to the
    span. **None** makes one unit one distance unit from the origin, as with Distances Relative To Bounds off. When
    the unit is not the span, **Range Justify** (Min / Center / Max) places the unit range inside the span: Min
    starts it at the origin, Center centres it on the span, Max ends it at the far side. Fill and None ignore it.
    Both are overridable, work in Builder chains (parity tested) and are in the cache identity only when not at
    their defaults, so existing cache keys stay valid. `PCGUtilsAxisGradientBounds::FitUnit` is the calculation.
    Tests: `PCGUtils.DynMesh.Painter.AxisGradient.RangeFit`, plus two Range Fit cases in `PCGUtils.DynMesh.Painter.BuilderParity`.
    Radial and Cylindrical use the same Fit and Justify with the farthest-corner length as the Fill unit.

  The bounding box is the whole mesh's (not the selection's), in the gradient's Coordinate Space. In World space it
  is the exact world-aligned box of the transformed vertices, not a transformed local box. Both options are
  computed once per mesh in `Prepare()`. `PCGUtilsAxisGradientBounds::Measure` is the span calculation; it finds the
  nearest touching line exactly by solving the box-constrained distance problem.
  Shape, Radius and Inner Radius join the cache identity only when Shape is not Linear, and Remap only when it is not
  Linear, so default cache keys are unchanged. Tests: `PCGUtils.DynMesh.Painter.AxisGradient.*` (Shapes covers Radial
  and Cylindrical on a box, bounds-relative included, plus titles and palette entries).
- **Distance Painter** (`Painter | Distance`): paints each vertex by its world-space distance to the PCG points
  on its Points pin. The distance settings mirror PCGEx's Filter : Distance:
  - **Target** (`EPCGUtilsDistanceShape`): Center, Sphere Bounds (radius = length of the scaled extents) or Box
    Bounds (the oriented bounds box; a vertex inside is at 0). **Type** (`EPCGUtilsDistanceMetric`): Euclidean,
    Manhattan or Chebyshev; `PCGUtilsDistance::MetricLength` is the shared calculation, also used by the DynMesh
    distance selector. **Overlap Is Zero** (Sphere
    Bounds only): a vertex inside the sphere is at 0; off, it is measured to the surface from inside. There is no
    Source setting, because a vertex has no bounds.
  - **Min Radius / Max Radius** (0 / 200): a point is in range up to Max Radius. Between the radii the value
    blends from **Value At Min Radius** (1) to **Value At Max Radius** (0). **Inside Min Radius** is either Solid
    Core (Value At Min Radius) or Out Of Range. Equal radii make a step.
  - **Out Of Range Value** (0) is what a vertex with no point in range gets. It is separate from the in-range
    values: 1 to 0 is a soft dot with no edge, 0 to 1 a ring, 0.5 to 1 a soft dot on a raised base, 1 to 1 a hard dot.
  - **Falloff** (Curve Controls, see [Shared falloff](#shared-falloff-curve-controls)): Linear, Smooth, Power
    (`t^Exponent`), Exponential (decay with Steepness, normalized to land exactly on the end value at Max Radius),
    Curve (inline or external float curve; X is 0 at Min Radius and 1 at Max Radius, Y is the blend from the start
    value to the end value), and since 2026-12-10 also Hard and Gaussian. The value is
    `lerp(Value At Min, Value At Max, Falloff(t))`. Exponent, Steepness and the curve moved inside Falloff; graphs
    saved before load with their values.
  - **Overlapping Points** (`EPCGUtilsBlendOperator`): Nearest (only the nearest point in range, the default), Max, Min, Average, Add or
    Multiply. **Clamp Value** clamps the result to `[0,1]`.

  The points go into a uniform grid. Each point covers its shape's bounding box grown by Max Radius, which no
  metric can reach past, and the cell size is the mean of those boxes. A vertex tests only the points in its own
  cell. A point that would cover more than 4096 cells is tested by every vertex instead. `Prepare()` evaluates every
  vertex in a `ParallelFor`, so `Evaluate` is a lookup; a sample that is not a vertex is evaluated on the spot.
  Tests: `PCGUtils.DynMesh.Painter.Distance.*`, including a grid against brute-force comparison.
- **Painter Blend**: blends base `A` with blend `B` using Add, Subtract (`A-B`), Multiply, Darken (Min),
  Lighten (Max), Mix (Normal), or Screen. Scalar/scalar inputs return a scalar; mixed/color inputs return color.
  Scalars broadcast to the color operand's valid channels. The base defines output channels; undefined blend
  channels preserve the base rather than writing zero. Alpha is an ordinary channel, not implicit opacity.
  `Factor` and optional scalar `Mask` are independently clamped to `[0,1]` and multiplied; non-finite weights
  act as zero. The result is `lerp(A, blend(A,B), weight)` in linear value space, without output clamping.
  Default Multiply with Factor 1 preserves old scalar behavior. No intermediate points are made.
- **Combine Painters**: accepts optional `R`, `G`, `B`, and `A` Painter pins and produces one color Painter. A scalar
  child supplies the channel represented by its pin; a color child supplies that channel only when it defines it.
- **Painter by Vertex ID**: maps point values to explicit DynMesh vertex IDs using the configurable `Vertex ID
  Attribute` (default `VertexIndex`, an int32 attribute matching DynMesh To Points). Scalar mode defaults to
  `$Density`; Color mode defaults to `$Color`. Points may be reordered or filtered. IDs must be unique and valid
  in the consuming mesh; duplicate or invalid IDs reject initialization. Missing IDs return zero scalar influence
  or undefined color channels. Point positions and bounds are irrelevant. Multiple datasets still pair one-to-one
  with consuming DynMesh inputs. This is explicit correspondence, not surface projection or brush evaluation.
  Old serialized graphs retain legacy point-order mapping; new nodes default to `Use Vertex IDs` enabled. This
  is the one Painter that requires a **native** Dynamic Mesh target and is rejected on a Static Mesh Component.
- **Random Value by Mesh Island**: a topology-dependent scalar Painter. Its `Prepare()` pass finds the
  connected vertex components of the whole canonical mesh (`FMeshConnectedComponents::FindConnectedVertices`,
  edge connectivity) and gives each one a deterministic value in `[Min Value, Max Value]`, hashed from the
  node `Seed`, the component's smallest canonical vertex ID (so inserting geometry elsewhere does not shift
  other islands) and that vertex's world position. The position is what tells meshes apart: a single-island
  mesh always has key vertex 0, so without it every single-island target drew the same value. Separate meshes
  and separate placements of one mesh get separate values; moving a target changes its values.
  `Evaluate` returns the cached per-vertex value. Islands are canonical base-topology
  components: UV / normal / colour-overlay seams and material boundaries never split one, and the outer paint
  Write Selection never redefines them. Empty meshes and sparse IDs are safe; an edge-isolated loose vertex
  becomes its own single-vertex island keyed by its own ID (a real per-island value, never a silent floor).
  Topology rebuilding or vertex-ID reassignment can change which value an island gets.
- **Painter | Constant**: one value over the whole target, a scalar or a color defining the enabled `Color
  Channels`. `Value` (scalar) and `Color` (Vector4) are input shorthands: a constant, or one value read per
  target mesh from that mesh's own `@Data` domain during `Prepare()`. One Painter therefore gives every mesh
  its own value — `Value = @Data.PathColor.R` paints each mesh with the red channel of the path color it was
  built from (the `@Data.` prefix is optional on DynMesh data; extractors such as `.R` apply). Attribute mode
  is strict: a target without the attribute fails with an error naming it and is not painted. Static Mesh
  Component targets carry no `@Data`, so attribute mode is DynMesh-only in practice.
- **Painter decorators** wrap exactly one Painter (required `Painter` input pin) and change its field. The
  shared base (`PCGUtilsPainterDecorator.h`) creates, initializes and prepares the wrapped Painter, and a
  decorator returns the same value type as the Painter it wraps.
  - **Painter | Blur**: evaluates the wrapped Painter once per canonical vertex during `Prepare()` (through
    `FPCGUtilsPainterSampleBuilder`, the same sample definition the paint traversal uses), then gives each
    vertex the weighted average over every vertex within `Radius`, straight-line distance, found with a
    point hash grid. `Falloff` is Curve Controls (see [Shared falloff](#shared-falloff-curve-controls)); a
    neighbour's weight is `1 - Falloff(t)` with t its distance over Radius. Hard (called Uniform before 2026-12-10)
    counts every vertex in Radius equally, a box blur; Linear falls to 0 at Radius; Gaussian (default) is a bell
    with Radius at 3σ. The other falloffs work too. `Space` measures Radius in
    world centimetres (default) or DynMesh-local units. `Radius` is an input shorthand (constant, or per-target
    `@Data`, default attribute `BlurRadius`; negative values are errors) and 0 is a pass-through. Colors
    average per channel over only the neighbours defining that channel. `Keep Islands Separate` restricts the
    average to the vertex's own connected component, so touching pieces never bleed. The Write Selection
    limits writes only; every vertex still contributes to its neighbours. Cost grows with vertices per
    radius, so very large radii on dense meshes are slow, and the straight-line distance blurs through thin
    walls.
- **Selection Painter Switch** / **Selection to Painter**: two presentations of one binary Painter
  multiplexer. A **Value Selection** (any DynMesh Selector, including composite Selection Logic) classifies
  every canonical-mesh vertex during `Prepare()` — evaluated once, in the vertex domain, with the Selector
  library's own domain conversion for vertex / edge / triangle native selectors — and each vertex returns its
  Selected branch or its Unselected branch. Each branch is independently a **Constant** scalar or a connected
  **Painter**; only the chosen branch is evaluated per vertex (no evaluate-both-and-lerp), and constant
  branches are normalised into a shared constant Painter operation so all four combinations share one path.
  A branch set to Painter with nothing connected is a graph error. `Selection to Painter` is the same
  implementation preset to constant `1` / `0` with the Painter branch pins hidden — the plain
  "selection -> scalar mask" case.

  The Value Selection is independent of the outer paint node's DynMesh **Write Selection**: the Value
  Selection decides *what value* a vertex gets over the whole mesh, the Write Selection decides *whether* that
  vertex is written.

The Painter consumers:

- **Paint DynMesh Vertex Color**: accepts one required `Painter` pin and exposes `Write Channels`. Its output pin is
  typed as `Dynamic Mesh` (or DynMesh Selection when `Output Selection Data` is enabled), preserving direct
  connections and context-sensitive graph search. It makes one
  primary vertex traversal, resolves the Painter result against the requested channels once per geometric vertex,
  and writes the final color once. A scalar is broadcast to all requested channels; a color preserves unrequested
  or undefined channels.
- **Point | Paint**: the same Painter evaluated once per point, written to `$Color` or a point attribute. See
  [Point | Paint](#point--paint) below.

### Shared falloff (Curve Controls)

`FPCGUtilsCurveControls` (PCGUtilsCore, `Details/PCGUtilsCurveControls.h`, 2026-12-10) is the one falloff setting
the Distance, Bounds Brush, Blur and Gradient painters share. `Falloff` (`EPCGUtilsFalloff`) picks the shape, and
`Evaluate(t)` maps t in 0..1 to a shaped 0..1 value:

| Falloff | Evaluate(t) |
|---|---|
| Hard | 0 below 1, 1 at 1 (callers that weigh by `1 - Evaluate` treat Hard as full weight everywhere in range) |
| Linear | t |
| Smooth | `3t² - 2t³` |
| Power | `t^Exponent` (Exponent must be above 0) |
| Exponential | `(1 - e^(-k t)) / (1 - e^(-k))` with k = Steepness; Linear when |k| < 0.0001 |
| Gaussian | `1 - e^(-4.5 t²)`: `1 - Evaluate` is the bell with t = 1 at 3σ (Evaluate(1) is 0.989, not 1) |
| Curve | a curve drawn on the node or a Curve Float asset, read at t |

Evaluate(0) = 0 and Evaluate(1) = 1 for Hard, Linear, Smooth, Power and Exponential. Each node resolves the setting
once on the game thread (`ResolveForExecution`), copying the curve, so workers never touch an asset. An empty curve
and a non-positive Power exponent are errors naming the setting. Override pins keep their plain labels: `Falloff`,
`Exponent`, `Steepness`, and `Curve` for the curve asset path; a wired `Curve` pin selects the Curve falloff with
that asset. Editing the asset regenerates the graph.

The distance shape, distance metric and blend enums are shared too (`Details/PCGUtilsStandardEnums.h`):
`EPCGUtilsDistanceShape`, `EPCGUtilsDistanceMetric` and `EPCGUtilsBlendOperator`. Every enum they replaced has a
CoreRedirect in `Config/DefaultPCGUtils.ini`; saved values load by name, and Blur's Uniform loads as Hard.
Tests: `PCGUtils.CurveControls.*` (Evaluate values, bit-for-bit parity with the old Distance, Bounds Brush and Blur
formulas, migration of saved values and redirects, override pin labels).

### Painting in Builder chains

**Paint DynMesh Vertex Color** accepts Builders and outputs a Builder (2026-12-07). The paint is deferred: it runs when
the chain is realised (DynMesh | Copy Builders), on each seed's mesh, with the same result as painting the
realised mesh. The chain's Selectors decide which vertices are written, exactly as on a realised mesh: the node's own
`Selector` pin, a gold Result Selector from an earlier Extrude or Bevel, or a selection made by Realize Selection.
The Painter on the `Painter` pin is captured when the node runs and becomes part of the Builder's cache identity, so
changing any Painter setting (or a Selector, or a setting on the paint node) re-realises the chain.

A Builder has no `@Data` and no input order until it is realised, so these refuse Builders with a graph error naming
the Painter and the setting (the Builder is skipped):

| Refused in a Builder | Why | Instead |
|---|---|---|
| **Painter \| Constant** with `Value` (or `Color`) set to an attribute | reads the mesh's `@Data` | a constant |
| **Painter \| Blur** with `Radius` set to an attribute | reads the mesh's `@Data` | a constant |
| **Painter \| From Points** (was By Vertex ID) | pairs its point datasets with the paint node's inputs in order | realise first |

Composites (Painter Math, Combine Painters, Selection Painter Switch, Blur's source) are refused when any Painter
inside them is. Everything else works deferred: Axis Gradient, Bounds Brush, Distance, Random Value by Mesh Island,
Constant and Blur with constants, and the composites. A Painter says whether it can through
`UPCGUtilsDynMeshPainterFactoryData::CanEvaluateDeferred(OutReason)`; a new Painter that reads per-target data must
override it. Implementation: the node overrides the process base's `GatherDeferredBuilderDependencies`, which hands the
Painter to each deferred decorator as a data dependency, so `PCGUtilsDynMesh` still knows nothing about Painters.

With **Paint LODs From Highest Detail** on, or a Painter used as a per-vertex amount (Extrude, Displace), the node reads
a Builder as its mesh and gives a DynMesh.

### Painter | From Points: vertex IDs, PolyGroup IDs, nearest point and matching by Mesh ID

`Painter | From Points` (named `Painter | By Vertex ID` until 2026-12-13; same class, saved nodes load) gives a mesh
the values of the points made from it. It is the painter counterpart of `Selector | From Points`
(`PCGUtilsSelectors.md`): the user converted their data to points, and the plugin's default attribute names say how
to get back. Find By is Automatic by default, decided per painted mesh: Vertex IDs when every point dataset the
mesh reads carries the Vertex ID Attribute; failing that PolyGroup IDs when they carry the PolyGroup ID Attribute and
the mesh has the PolyGroup layer; failing that Nearest Point (each vertex takes the value of the point nearest to
it in world space, so every vertex gets a value). Nodes saved before 2026-12-13 load as Vertex IDs with matching by
Mesh ID off, so existing graphs behave as before.

| Setting | Default | Meaning |
|---|---|---|
| Find By | Automatic | Automatic: as above. Vertex IDs: a point names one vertex. PolyGroup IDs: a point names a PolyGroup, and every vertex of that group's triangles takes the point's value. Nearest Point: no IDs are read. |
| Vertex ID Attribute | `VertexIndex` (advanced) | Vertex IDs mode, required; looked for first in Automatic. Integer point attribute, as `DynMesh \| To Points` writes it. |
| PolyGroup ID Attribute | `GC_BoneIndex` (advanced) | PolyGroup IDs mode, required; looked for second in Automatic. Integer point attribute holding a group ID. |
| PolyGroup Layer Name | `GC_Bone` (advanced) | The mesh layer the IDs belong to; None uses the mesh's default PolyGroups. In PolyGroup IDs mode a mesh without the named layer is an error; in Automatic it means PolyGroup IDs are not used on that mesh. |
| Mesh ID Attribute | `DynMeshID` (advanced) | Optional Integer64 point or `@Data` attribute naming the mesh a point was made from. None turns matching by ID off. Nodes saved before 2026-12-13 load with None. |

**Painting fracture pieces from their bones.** The PolyGroup defaults are the names the GC nodes write, so this chain
needs no renaming: `GC | Bones To Points` (one point per bone, `GC_BoneIndex`), any point nodes that set a value per
bone (density, colour, an attribute), then this Painter on the mesh from `GC | To DynMesh` (Combined, Set Polygroup Per
Bone on, which writes the `GC_Bone` layer). Each piece is painted with its bone's value. Both must come from the same
collection state, since pruning renumbers bones.

- A group with no point gets zero influence (scalar) or an undefined colour, as an unmapped vertex does.
- Bones with no geometry in the mesh (clusters, the root, pruned pieces) are ignored.
- A vertex shared by triangles of several groups takes the value of its lowest-numbered triangle whose group has a
  point. Pieces from `GC | To DynMesh` with Interior Faces set to Keep share no vertices, so this only matters after a
  weld or a union.
- Two points naming one group are an error that names the group, both points and both datasets.

**Pairing point datasets with meshes.**

| Point datasets | Pairing |
|---|---|
| Every dataset carries the Mesh ID Attribute | By ID. Each mesh takes the points whose ID equals its own, from every dataset. The number and order of datasets is free, so points of several meshes can be filtered and merged. Points for a mesh that is not being painted are skipped. A painted mesh that no point names is left unpainted, with a warning giving its ID. |
| No dataset carries it (or the attribute is None) | By order, as before: one dataset per painted mesh, in input order; a different count is an error. |
| Some carry it and some do not | An error naming one dataset of each kind. |

`DynMesh | To Points` stamps its points with the mesh's ID, so points made from a mesh pair by ID without any setup.
Bone points carry the collection's ID, not a mesh's, so the fracture chain above pairs by order: one bone point dataset
per painted mesh. The matching is the shared `FPCGUtilsElementReferenceRouter` (PCGUtilsCore), the same code GC nodes
use to route bone points.

Tests: `PCGUtils.DynMesh.Painter.ByID.PolyGroupIDs`, `PCGUtils.DynMesh.Painter.ByID.MeshIDRouting`,
`PCGUtils.DynMesh.Painter.VertexIDMapping`.

### LOD groups

`Paint LODs From Highest Detail` (off by default) on **Paint DynMesh Vertex Color** paints a mesh's LODs as one.
Painted separately, each LOD gets its own result: Random Value by Mesh Island keys an island by its lowest vertex
ID and its position, and a simplified island has neither in common with its LOD 0 original, so a leaf's tint jumps
when the LOD switches. With the option on:

1. Inputs are grouped by the `@Data` value named by `LOD Source Attribute` (default `SourceMesh`; a soft object
   path, string, name or integer) and ranked by `LOD Attribute` (default `LOD`, int32 or int64). DynMesh | From
   Static Mesh writes both. The lowest LOD of a group is painted, as an ordinary input; between equal LODs the
   first input is painted and the others are copied.
2. Every other member takes LOD 0's colors through `PCGUtilsPainterLODTransfer` (Painter module), which projects
   each vertex onto the painted surface (`PCGUtilsDynMeshSurfaceCorrespondence`) and interpolates. Only the Write
   Channels are copied; the rest follow Base Color Mode, as painting would. A member's own selection or Selector
   limits which of its vertices are written.
3. `Keep Islands Together` (on): each island of a lower LOD first votes, with its vertices' unrestricted
   projections, for the painted island it lies on, and then projects only onto that island. A leaf tip that
   reaches closer to the next leaf than to its own original keeps its own leaf's color. Off, every vertex takes
   the nearest painted surface. The restriction is the correspondence utility's `SourceTriangleGroups` /
   `DestinationGroups` option, usable by any caller.

Inputs reach the node in pin order, so a lower LOD can come before its LOD 0. The node then paints LOD 0 on a
working copy at once, prepared exactly as its own turn would prepare it, and reuses that result when its turn
comes; LOD 0 is painted once either way. An input missing either attribute, or holding the wrong type or an empty
value, is painted on its own with a warning naming the input and attribute. A lower LOD whose LOD 0 failed to
paint is an error naming both. Both meshes are compared in their own local space, as the LODs of one asset share
it. Coverage: `PCGUtils.Painter.LODGroup.*`.

`Paint DynMesh Vertex Color` uses the module's actor-local DynMesh convention by default. It resolves the PCG target
actor transform once per mesh, populates both local and world sample fields, and therefore compares Paint from
Points' world-space brush centers against world-space mesh samples without mixing coordinate systems. Disable
`Mesh Is Actor Local` only when incoming mesh coordinates are already world space.

Color writes use shared seam-aware overlay helpers. A newly required overlay is initialized seamlessly; for an
existing split overlay, the evaluated result is written to every color element of that geometric vertex, so a written
channel has one value per vertex. With an existing base color, each element keeps its own value in the channels that
are not written, so their hard color seams survive.

**Hard and soft borders (2026-12-18).** `Painter | From Selection` and `Painter | Selection Switch` paint a face Selector
(By Normal, Boolean's `InB Faces`, In Bounds) per triangle: exactly the triangles that inspecting the Selector shows, with
a hard border. Paint Vertex Color splits the color elements along that border; the mesh itself is not split. Combine, Blend
and Math keep the border. `Paint Per` changes it: `Vertices (Soft Border)` paints every vertex of the selected faces, so
the color fades across the unselected faces next to them, and `From Selector` (the default) uses vertices only for a
Selector that is about vertices or edges. Saved nodes get the hard border too; before, such a Selector was tested per
vertex, which faded and could miss faces.

Paint Vertex Color has the same `Paint Per` setting for its own Selector pin and DynMesh Selection input. They pick what is
written, so a Selector there gives the same border as that Selector through `Painter | From Selection`, and the triangles
outside it keep the colors they had. Saved nodes get the hard border; set `Vertices (Soft Border)` for the old fade. With
Output Selection Data on, the node hands on the triangles it painted (vertices for a vertex Selector).

A soft border remains where only one value per vertex is possible: `Painter | Blur`, process amounts, `Point | Paint`, a
Static Mesh away from its render seams (its vertices are fixed), and the lower LODs of a Static Mesh or of Paint LODs From
Highest Detail (they are copied per vertex). Coverage: `PCGUtils.DynMesh.Painter.FromSelectionHardBorder`,
`PCGUtils.DynMesh.Painter.FromBoundSelector`, `PCGUtils.DynMesh.Painter.SelectorPinHardBorder`.

The point round-trip pattern is:

`DynMesh To Points -> native PCG point processing -> Painter by Vertex ID -> Painter consumer`

Enable the Vertex Index attribute on DynMesh To Points and preserve it during point processing. Painter by
Vertex ID does not infer identity from position or apply brush falloff. Legacy mode (`Use Vertex IDs` disabled)
requires the full vertex count and unchanged vertex-iteration order. Evaluation remains selection-scoped through
the consuming processor. DynMesh vertex IDs are not Static Mesh render-vertex IDs; this Painter remains
DynMesh-specific. Cross-target projection is intentionally outside this refactor.

### Graph examples

Scarlet-macaw palette coordinate:

`Marker Points ($Density) -> Bounds Brush Painter (Smooth, Max) -> Paint DynMesh Vertex Color (Write Channels = R)`

The material reads `VertexColor.R` as its palette/gradient lookup coordinate.

Branch wind mask:

`Axis Gradient Painter -> Painter Blend (Multiply).A`

`Bounds Brush Painter -----> Painter Blend (Multiply).B -> Paint DynMesh Vertex Color (Write Channels = A)`

Combined color Painter:

`Bounds Brush Painter -> Combine Painters.R`

`Axis Gradient ----> Combine Painters.A -> Paint DynMesh Vertex Color (Write Channels = R, A)`

The Painter providers deliberately leave spatial acceleration, per-point radii, non-spherical brushes,
curves/remapping, noise, splines, textures, curvature, arbitrary named attributes, GPU evaluation, and destination
blend modes for later versions.

## Static Mesh Component Painter

`Paint Static Mesh Vertex Colors` applies a Painter to the per-component override vertex colors of existing
`UStaticMeshComponent`s (`FStaticMeshComponentLODInfo::OverrideVertexColors`) without touching the `UStaticMesh`
asset.

- **Targets** are resolved from a soft-object-path attribute on the `Target` input (default: the standard
  `ComponentReference` attribute, which `Get Static Mesh Data` now emits by default). Duplicate paths are
  de-duplicated; unresolved / unloaded paths are counted and warned once.
- **`Painter`** pin — exactly one, same contract as `Paint DynMesh Vertex Color`. `Painter by Vertex ID` is
  Dynamic Mesh-only and is rejected here with a graph error.
- **LOD Mode** is a *target policy*, not a per-Painter setting: the complete Painter graph is always evaluated
  exactly once, on the canonical LOD0 mesh. *All LODs* (default) then transfers the painted write-channels to
  every lower LOD by closest-point projection + barycentric interpolation — so randomized or topology-dependent
  Painters stay spatially consistent across LODs. *LOD 0 Only* skips the transfer.
- **Base Color**: *Modify Existing* (component override → asset colors → white), *Asset Vertex Colors*, *White*,
  *Black* — resolved once on LOD0 and used to seed the canonical color overlay (and to seed each lower LOD's
  preserved channels). `Write Channels` limits which channels the Painter may change; on lower LODs the other
  channels keep their existing value. `Convert To sRGB` (default off) — leave off for mask / gradient-lookup
  workflows.
- LOD transfer interpolates in linear float space; byte quantization and sRGB encoding happen only at the final
  `FColor` write. The LOD0 spatial index is built once per target execution and reused for every lower LOD and
  every channel.
- **Editor-authoring only.** Mutates components on the game thread inside a transaction; never cacheable.
- **Skipped with a graph warning:** Nanite-rendered components (the Nanite raster path ignores override vertex
  colors — use a Mesh Paint Texture) and ISM/HISM components (one override buffer is shared by every instance —
  use Per Instance Custom Data).

The low-level per-component override write path lives in `PCGUtilsPainterStaticMeshBackend` (Engine + RenderCore
only); it knows nothing about PCG, the Painter framework, LOD policy, or targeting. Background:
`PCGUtils_StaticMeshInstanceVertexPainting_Investigation.md`.

## Point | Paint

`Point | Paint` (`UPCGPaintPointsSettings`, `Elements/Points/PCGPaintPoints.h`) evaluates one Painter per point and
writes the result to the point's `$Color` or to a point attribute. Any Painter graph built for meshes (a light
occlusion subgraph, a gradient blended with a bounds brush) can paint point data headed for instances.

**Pins:** `In` (points, required, several data allowed; each is painted on its own), then `Painter` (required, one
Painter, the same pin as the other consumers). `Out` is each input duplicated: every point property, every metadata
domain (`@Data` included), the tags and the target actor are kept, and only the painted values change.

**Settings:**

| Setting | Meaning |
| --- | --- |
| Output | `$Color` (default) or `Attribute`. |
| Base Color Mode / Constant Base Color | `$Color` mode. The color a point starts from: its own `$Color` (default) or a constant. |
| Write Channels | `$Color` mode. Channels the Painter may change. A scalar goes to every enabled channel, a color to the enabled channels it defines; the others keep the base color. Same rule as Paint DynMesh Vertex Color. |
| Output Attribute | `Attribute` mode, required (default `PaintValue`). Created when missing, overwritten when present; an attribute of another type is replaced. A property name such as `$Density` also works. |
| Attribute Type | `Float` / `Vector2` / `Vector` / `Vector4` (float, FVector2D, FVector, FVector4). A scalar is broadcast to every component. A color fills components from its first channels in order (R, G, B, A). |
| Float Channel | `Float` only. Which channel of a color Painter value is written. A scalar ignores it. |
| Sample Position | `Point Position` (default): the point's position. `Bounds Relative`: a point of the point's bounds, chosen per axis by Sample Alignment. |
| Sample Alignment | Bounds Relative. The Builder justification struct (`FPCGUtilsJustificationDetails`), the same controls as Axis Gradient's Origin Alignment: per axis Min / Center / Max / Pivot / Custom 0-1 in `To`; an axis whose toggle is off stays at the pivot. Defaults: center X/Y, bottom Z. |

In Attribute mode, a channel a color Painter leaves undefined keeps the attribute's existing value when the
attribute already has the chosen type, otherwise 0. The subtitle shows the attribute name in Attribute mode and is
empty for `$Color`.

**Samples.** The node builds the shared canonical mesh with one vertex per point and no triangles
(`FPCGUtilsPainterPointsTarget`): vertex ID = point index, position = the sample position, normal = the point's up
axis. Bounds are the point's local `BoundsMin`/`BoundsMax`, so a Bounds Relative sample turns and scales with the
point's transform (the bottom of an upside-down point is at the top in world space). Point data is world space, so
the target's LocalToWorld is identity and a sample's LocalPosition and WorldPosition are the same world position:
Local and World coordinate-space options on Painters give the same result. The target's DynMesh view carries a copy
of the point data's `@Data` domain, so `@Data` shorthands (`Painter | Constant` Value/Color, `Painter | Blur` Radius)
read each point dataset's own values. Evaluation goes through `PCGUtilsPainter::EvaluatePainterGraph`, the same
Initialize / Prepare / Evaluate traversal `EvaluatePainterGraphOntoTarget` uses.

**What works on points:** Constant, Axis Gradient (Bounds Relative and Distances Relative To Bounds measure the box
of all sample positions of that dataset), Bounds Brush, Distance, Blend, Combine, and Blur without Keep Islands
Separate (it averages over neighbouring points within Radius).

**What is refused, with an error naming the reason:** By Vertex ID (needs a native DynMesh), Random Value By Mesh
Island (needs triangles to find islands), Selection Switch / From Selection (a DynMesh Selector cannot classify
points), and Blur with Keep Islands Separate (no islands). These checks fire only on a non-native target that has
vertices and no triangles, so DynMesh and Static Mesh painting are unchanged. A refused input emits no output.

Tests: `PCGUtils.Painter.PaintPoints.*`.

## Reusable surface correspondence

`PCGUtilsDynMeshSurfaceCorrespondence` (in **`PCGUtilsDynMesh`**, `Geometry/PCGUtilsDynMeshSurfaceCorrespondence.h`)
is a general DynMesh utility — it depends only on GeometryCore, not on the Painter framework, Static Mesh
Components, or PCG element execution, so it can transfer any per-corner mesh attribute between two
representations of one surface in future systems.

- `ProjectPoints` / `ProjectMeshVertices` build a `FMeshSurfaceProjection` per destination sample: closest
  source `SourceTriangleID`, `BarycentricCoordinates`, and `DistanceSquared`. `ProjectMeshVertices` is indexed
  by destination vertex ID and is safe for sparse Dynamic Mesh IDs.
- **Coordinate-space contract**: the source AABB tree defines the reference space; each destination point is
  transformed by `FProjectionOptions::DestinationToSource` (destination → source) before the query, default
  identity (two LODs of one asset share the asset's local space).
- `SampleColorOverlay` / `TransferColorChannels` interpolate a source primary color overlay at a projection in
  linear float space and copy only the requested channel bits into a caller-owned destination array.
- Empty/degenerate source, out-of-range `MaxDistance`, invalid triangles, and non-finite input all produce
  `bProjected == false` with success/failure counts — no crashes, no Painter-specific logging.

## Roadmap

Deferred: render-vertex selection, Mesh Paint Texture backend, per-instance ISM/HISM painting, Geometry
Collection backend, cached/persistent LOD correspondence, runtime/cooked traversal, spatially stable island
IDs across topology rebuilds, weighted / feathered Selector output for the switch, and dropping `DynMesh` from
the generic core Painter identifiers (cosmetic).
