# Primitive Builder

> **Status note (superseded in part).** The generic Builder architecture described under
> "Why V1 stopped here" has since been built: the `Primitive Builder` is now a *leaf* of a general
> **DynMesh Builder** family, `BuildMesh()` has become `Build(BuildContext, BuildResult)`, and migrated
> process nodes accept a Builder and answer with a Builder. The shared scaffolding named below as
> `Factories/PCGUtilsDynMeshPrimitiveFactory.*` / `UPCGUtilsDynMeshPrimitiveFactoryData` /
> `FPCGUtilsDynMeshPrimitiveOperation` is now `Factories/PCGUtilsDynMeshBuilderFactory.*` /
> `UPCGUtilsDynMeshBuilderFactoryData` / `FPCGUtilsDynMeshBuilderOperation`. See
> `DynMesh Builder - Deferred Process.md` and `DynMesh_Builder_Refactor_Notes.md` at the repo root. This
> document is rewritten as part of that task's Phase 8.
>
> **Status note 2 (node renamed and split).** The Builder half of `Create Primitive` is now its own node,
> **`DynMesh | Copy Builders`** (`UPCGDynMeshRealizeBuildersSettings`), with the Seeds and Builders pins and
> the Output Mode setting, and nothing else. `Create Primitive` is deprecated and no longer exposed to the
> context menu; it keeps working for existing graphs and delegates its Builder path to the same shared
> `PCGUtilsDynMeshBuilderRealization::Realize()` implementation. The old node was effectively undiscoverable:
> it derived straight from `UPCGSettings` without overriding `GetType()`, so it sat in the `Generic` palette
> bucket, and its Builder mode hid behind an Advanced "Use Legacy Mode" checkbox that defaulted to on. Where
> this document says "Create Primitive in Builder mode", read "DynMesh | Copy Builders". The individual
> primitive nodes are now titled `Builder | Box`, `Builder | Cylinder` and so on.

`Create Primitive` can now be driven two ways: its original single-inline-primitive behavior (**legacy
mode**, still the default), or a new **Builder** pipeline that supports per-primitive fitting, padding, and
a local pre-transform, and is designed to grow into composing several primitives per seed. This document
has two parts: a user-facing explanation of the feature as it exists today, and the implementation plan/design
record for the parts that are designed but not yet built. This whole feature was designed in one continuous
session, so part 2 exists to keep the reasoning behind each decision from being lost.

---

## Part 1 — User Guide

### Legacy mode vs. Builder mode

`Create Primitive`'s **Use Legacy Mode** checkbox (Advanced) is on by default, so every existing graph keeps
working unchanged: the primitive type is configured inline on the node, and optional seed points use the
original Transform/Bounds placement toggle.

Turn **Use Legacy Mode** off to switch the node into Builder mode:

- The inline `Primitive` property, `Use Seed Points`, and `Placement` disappear.
- `Seeds` becomes a required pin.
- A new required **Builder** pin appears. Connect a **Primitive Builder** node to it.

In Builder mode, `Create Primitive` generates one shape per seed point by evaluating whatever the connected
Builder describes, and appends all of them into a single output Dynamic Mesh.

### The `Primitive Builder` node

`Primitive Builder` (category `Utils DynMesh|Creation`) is where you configure one primitive:

- **Primitive**: the same inline, `Instanced` primitive-type picker `Create Primitive` has always had (Box,
  Sphere, Cylinder, ...). Nothing about the 11 existing primitive types changed.
- **Fitting** (panel: Settings > Fitting, with the per-axis Justification under Settings > Alignment): controls how that primitive is sized, aligned, offset, and padded relative to each seed's own
  bounds. This is new and considerably more capable than the old Transform/Bounds toggle:

  - **Scale To Fit** — off by default (`None`, since 2026-12-10; Builder nodes saved before then keep `Uniform`).
    `None` (keep native size), `Uniform` (one scale factor for all axes), or `Individual`
    (pick a strategy per axis). Each axis's strategy is `None`, `Fill` (stretch to exactly match), `Min`
    (use the smallest of the three fill ratios, so nothing overflows), `Max` (use the largest, so at least
    one axis is filled exactly), or `Avg`.
  - **Justification** — per-axis alignment (`Min`/`Center`/`Max`/`Pivot`/`Custom`) for both where on the
    *primitive* to measure from and where in the *seed's bounds* to place it. `Custom` uses a fixed 0-1
    fraction rather than an attribute (see "Why constants-only" in Part 2).
  - **Padding** — insets (positive) or outsets (negative) the seed's bounds, per axis, before fitting runs.
    This exists specifically so two primitives built from the *same* seed can differ only by an inset amount
    - the motivating example is a window frame: a filled box, and a second filled box padded inward, combined
      with a boolean subtract (once the Boolean decorator exists - see Part 2) to leave a frame of consistent
      thickness.
  - **Local Transform** — a full offset/rotation/scale pre-transform applied to the primitive's own geometry
    before fitting is computed. Use it to nudge, spin, or pre-scale a primitive independent of the seed's own
    bounds (e.g. rotating a box 45° before it gets fit into a diamond orientation).

### What a Builder actually is

A Builder is a small reusable "recipe," not baked geometry — the same `Primitive Builder` node can feed
several `Create Primitive` nodes, or (once composition exists) be combined with other Builders into a bigger
assembly. It travels through its own pin type (colored distinctly from DynMesh/DynMesh Selection pins) so it's
visually obvious in the graph which pins carry "a plan for geometry" versus "geometry that already exists."

### `Builder | Star` (2026-12-03)

A star prism: `Points` tips (default 5, at least 3) at `Outer Radius` (50) and notches at `Inner Radius` (20), both
absolute like the Cylinder's radius, `Height` 20 along +Z, `Height Steps` 0 extra rings, and `Rotation` 0 degrees
(the first tip on +X). `Origin` (Base or Center) and the Primitive Options (PolyGroup mode, flip, material ID) work as
on the Geometry Script primitives. Walls have one flat normal per edge, so tips and notches stay sharp; U runs round
the outline by length and V up the wall. Each cap is a fan from a centre vertex (one cap group each), so the cap is
two triangles per outline edge and its centre is a real vertex; with Height 0 the star is one flat, single-sided fan
facing +Z. Counts: 2N(Height Steps + 2) + 2 vertices and 4N(Height Steps + 1) + 4N triangles for N points. Its natural
bounds are those of the outline (not a circle), so Fitting uses the star's own extent. Each failed rule is its own
graph error: Points below 3, a radius of 0 or less, Inner Radius not less than Outer Radius, negative Height or Height
Steps, a non-finite Rotation. Source: `Elements/Creation/PrimitiveBuilder/PCGStarPrimitive.*`. Coverage:
`PCGUtils.DynMesh.Builder.Star.*` (5 tests).

**PolyGroups (2026-12-07).** Per Face gives each wall column (one outline segment, full height) its own group, like
the engine cylinder, and each cap one: `Select | PolyGroup Edges` then gives the tip and notch verticals and both cap
rims (30 edges for 5 points), never a wall diagonal or cap spoke. Groups are numbered from 1 in the order the faces
are made (columns, top cap, bottom cap), the order Copy Builders renumbers in. Per Quad (one group per wall quad,
so the height rings are borders too) is unchanged. Stars saved before 2026-12-07 load with **Shared Wall PolyGroup
(Legacy)** set, the old layout with every wall in group 0 (`FPCGUtilsCustomVersion::StarWallColumnGroups`); it shows
under Deprecated only while set. Coverage: `PCGUtils.DynMesh.PolyGroupEdges.StarWallColumns` and
`LegacyStarKeepsSharedWallGroup`.

### `Builder | Static Mesh` (2026-12-03)

A leaf Builder whose shape is a Static Mesh asset. Settings: `Static Mesh` (soft reference, overridable, required),
`LOD Index` (0), `Warn If Not Closed` (on), and the shared Fitting block and Primitive Options.

- **Reading.** The node loads the asset synchronously and reads it through the plugin's Static Mesh brush cache
  (`FStaticMeshBrushCache::FindOrBuildBrushMesh`, shared with Get Static Mesh Data and the Static Mesh Brush
  components). LOD 0 is read the way Get Static Mesh Data reads it (the best available source mesh), so the two share a
  cache entry; LOD 1 and above read that render LOD. The cache is game-thread only, so this node runs on the game
  thread. Realising later only copies the cached mesh.
- **Fitting.** The natural frame is the asset's own axes and pivot, and the natural bounds are the bounding box of the
  mesh read at that LOD (for LOD 0 this matches the asset's bounds). Scale To Fit, Justification, Padding, Local
  Transform and Orientation treat that box exactly as they treat a primitive's, and Builder | Refit / Retarget work on
  it. With Scale To Fit None and no justification the asset keeps its size and pivot.
- **Materials.** Material IDs are kept, and the realised DynMesh carries the asset's material slots in slot order.
- **Open meshes.** A mesh with boundary edges (a non-manifold edge arrives that way too) is used as it is, never
  repaired; the node warns with the number of boundary edges, since booleans need a closed mesh. Turn `Warn If Not
  Closed` off to silence it. No closedness attribute is written: a Builder leaf has no path to the realised data's
  metadata.
- **Cache identity.** The Builder's CRC includes the asset path, the LOD index, the material slots and a hash of the
  read mesh's vertices and triangles, so a reimport with new geometry changes it. The brush cache itself keys on the
  mesh, the scale and the processing (LOD) settings and drops entries when the asset changes.
- **Errors**, each its own message: Static Mesh not set; the asset could not be loaded (with its path); LOD Index
  below 0; the asset has no render data; LOD Index past the asset's LOD count (with the count).
- **No per-point mesh.** The other Builders have no per-seed shape data, so neither does this one; use several
  Builders, or Extrude Along Path's Static Mesh shorthand for per-path meshes.

Source: `Elements/Creation/PrimitiveBuilder/PCGStaticMeshPrimitive.*`. Coverage:
`PCGUtils.DynMesh.Builder.StaticMesh.*` (5 tests).

### `Builder | From DynMesh` (2026-12-14)

DynMesh data as a Builder, one per input, each keeping its input's tags. It is a leaf like `Builder | Static Mesh`: the
shape is the mesh as it came in (a copy made when the node runs), its frame is the mesh's own origin and axes, its
bounds are the mesh's bounding box, and the Fitting block places it in each seed. Realised with no seeds it gives the
mesh back where it was, with its materials. A mesh with no triangles is an error naming the input.

Wiring DynMesh data onto a Builder-only pin (Builder | Refit, DynMesh | Copy Builders) inserts this node. The other
way is `DynMesh | From Builder`, which turns a Builder into a DynMesh as authored, and most DynMesh
nodes take a Builder directly.

### Output DynMesh and the `DynMesh | <Shape>` entries (2026-12-17)

Every shape node (Box, Sphere, Capsule, Cylinder, Star, Cone, Torus, Rectangle, Rounded Rectangle, Disc, Linear
Stairs, Curved Stairs) has an `Output DynMesh` setting and two palette entries: `Builder | Box` (off) and
`DynMesh | Box` (on). On: the output pin is DynMesh data and the node puts the shape out as authored, exactly what
`DynMesh | From Builder` would make of the Builder; `Space` (Actor Local or World) says where its origin is. The
Fitting settings do not apply with no seed to fit to, so they are hidden and ignored. Off: the node is the Builder it
always was. `Builder | Static Mesh` and `Builder | From DynMesh` do not offer it (`DynMesh | From Static Mesh` and
the mesh itself already are the DynMesh).

### `DynMesh | Copy Builders` and its Builder output (2026-12-14)

`DynMesh | Realize Builders` was renamed `DynMesh | Copy Builders` on 2026-12-14. Saved graphs are unaffected (the
class is the same) and searching "realize" still finds it.

It has a new **Output** setting. DynMesh, the default, is what it always did. **Builder** gives one Builder per output
instead of one DynMesh, each holding its copies as one shape. Output Mode still decides how many outputs there are
(per seed, one for everything, per Builder, per Builder per seed), and each output keeps the tags it would have had.
So a simple Builder can be copied onto the points of a shape generator, and the result copied again onto other seeds
or fed into Refit, Merge, Boolean and the rest.

The output Builder behaves like `Builder | From DynMesh`: its frame is the space the copies were made in, its bounds
are their bounding box, and the node's **Fitting** block (shown for Builder output) places it in a seed. Copied with No
Seeds it comes out where it was made. The copies are made when this node runs and the Builder carries the finished
mesh, so the cost is paid here once, not each time the Builder is used. An output with no triangles gives no Builder
and a warning naming the output.

### Current limits (by design, for now)

Only a single `Primitive Builder` can feed `Create Primitive` today - there is no way yet to combine several
primitives into one compound shape, subtract one from another, or tag part of a result with a different
material/vertex color. All of that is designed (Part 2) but deliberately not built yet; see "Why V1 stopped
here."

---

## Part 2 — Implementation Plan & Design Record

### Status

- **Done**: shared Builder-factory scaffolding, the Fitting/Padding/Local-Transform math, the `Primitive
  Builder` leaf node, and the `Create Primitive` legacy/Builder split. See file list below.
- **Designed, not built**: the Combine/Boolean/Set-Attribute decorators, the bounds-deduplication
  optimization, and a larger open question about generalizing the module's process contract itself.

### Why this exists

`PCGCreatePrimitive` could only generate one hard-coded primitive type per node, with one hard-coded placement
mode. There was no way to build a compound shape (a column from a base + shaft + capital), subtract one
primitive from another (a window frame), or tag different parts of a result for downstream nodes to
distinguish. The fix is a composable **Primitive Builder** factory family that can eventually be combined,
decorated, and reused - including as saved subgraphs.

### Architecture: reused precedent, not new machinery

This follows the exact Factory Provider → Factory Data → Operation shape already used for DynMesh Selectors
(`Factories/PCGUtilsDynMeshFactoryProvider.h`, `PCGUtilsDynMeshFactoryData.h`, `PCGUtilsDynMeshOperation.h`),
itself a stripped port of PCGExtendedToolkit's factory pattern (see
`PCGExFactoryBoilerplate_ReplicationPlan.md` at the repo root for that prior stripping exercise - no task
manager, no `FFacade`, no `ManagedObjects`; plain `FPCGContext`, synchronous execution).

New shared scaffolding, mirroring `Factories/PCGUtilsDynMeshSelectionFactory.h` file-for-file:

- `Factories/PCGUtilsDynMeshPrimitiveFactory.h/.cpp` — `FPCGUtilsDynMeshPrimitiveFactoryDataTypeInfo`
  (`PCG_DataTypeDisplayName="Primitive Builder"`), `UPCGUtilsDynMeshPrimitiveFactoryData` (abstract factory
  base, `CreateOperation()`), `FPCGUtilsDynMeshPrimitiveOperation` (abstract runtime contract:
  `BuildMesh(SeedTransform, SeedLocalBounds) -> UDynamicMesh*`), pin constants (`Builder`/`Builders`),
  `PCGUtilsDynMeshFactories::GetPrimitiveBuilderFactoryTypes()`.
- A new pin color registered in `PCGUtilsDynMesh.cpp`'s `RegisterPinColors()` (copper/orange, distinct from
  the DynMesh-Selection yellow), per `CLAUDE.md`'s "no colorless custom data type" rule.

**Key design choice**: `BuildMesh` returns a private, freshly-allocated `UDynamicMesh*` already placed in the
seed's local space, rather than mutating a shared target. Every future composition primitive (append,
boolean, re-tag) becomes trivial without any partial-selection tracking, because each subtree owns a
self-contained mesh until something above it decides to combine meshes.

### Naming

`Factory` is implementation-only (per `CLAUDE.md`) and never appears in node titles/pins/tooltips - the
user-facing noun for the whole family is **Builder**, mirroring how Selection Factories are user-facing as
"Selector." Pins: `Builder` (single), `Builders` (multi-input, for future combining nodes). New files carry:

```
// Copyright Max Harris
// Fitting/alignment structures adapted from PCGExtendedToolkit, Copyright 2026 Timothe Lapetite and contributors (MIT).
```

### Fitting/Padding/Local-Transform math

`PCGUtilsCore/Public/Details/PCGUtilsFittingDetails.h` (+ `Private/Details/PCGUtilsFittingDetails.cpp`; moved from PCGUtilsDynMesh 2026-12-10, type names unchanged), ported from
`PCGExtendedToolkit/Source/PCGExCore/Public/Fitting/{PCGExFittingCommon.h,PCGExFittingOverrides.h}`, using the
already attribute-getter-free "Lean" structs there as the porting base (`FPCGExLeanScaleToFitDetails`,
`FPCGExLeanJustificationDetails`) - no `FFacade`/context dependency to strip, unlike the full PCGEx structs.

- **Why constants-only Justify** (no attribute-driven custom anchors): confirmed scope decision - PCGEx's full
  `FPCGExSingleJustifyDetails` supports reading a per-point attribute for the Custom From/To anchor via an
  input-shorthand-selector abstraction PCGUtilsDynMesh has no equivalent of. The "Lean" variant (fixed
  constants) covers the primary use cases (window/column construction) without that plumbing.
- `EPCGUtilsFitMode`/`EPCGUtilsScaleToFit`/`EPCGUtilsJustifyFrom`/`EPCGUtilsJustifyTo` and the free functions
  `PCGUtilsFitting::ScaleToFitAxes`/`JustifyAxis` are near-verbatim ports (renamed `PCGEx`→`PCGUtils`).
- **Padding** (`FVector` on `FPCGUtilsFittingDetails`) does not exist in PCGEx. It insets/outsets
  `SeedLocalBounds` before the fit math runs, clamped per-axis so an over-large value collapses to the bounds
  center rather than inverting. This is what makes a boolean-subtract window frame possible.
- **Local Transform** (`FTransform` on `FPCGUtilsFittingDetails`) mirrors PCGEx's already-precedented
  `FPCGExShapeConfigBase::LocalTransform` field (so it wasn't invented for PCGUtils, just carried over), but
  was explicitly generalized mid-design from an initial "padding + offset" idea into "padding + full
  offset/rotation/scale" per the user's direction.
- `ComputeLocalTransform(SeedTransform, SeedLocalBounds, CandidateBounds, OutTransform)` mirrors
  `FPCGExFittingDetailsHandler::ComputeLocalTransform`'s algorithm (local scale → fit → rotate AABB for
  justification → compose world transform) but takes `SeedTransform`/`SeedLocalBounds` directly as parameters
  instead of through a `PCGExData::FFacade`/`TargetIndex` lookup, since PCGUtilsDynMesh has no `FFacade`
  equivalent and seed data already arrives as plain `TPCGValueRange`s in `PCGCreatePrimitive.cpp`.

### Editor: inline icon buttons for the fitting enums

Ported from PCGExtendedToolkit's editor module alongside the runtime structs (creator's permission on file):

- **Icons** - `Resources/Icons/PCGUtils_Editor_{STF_*,Fit_*,From_*,To_*}.svg`, renamed copies of
  `PCGExtendedToolkit/Resources/Icons/PCGEx_Editor_*.svg`. Registered as `PCGUtils.ActionIcon.<Name>` brushes
  (plus the shared `PCGUtils.ActionIcon` button style) in `FPCGUtilsEditorStyle::RegisterActionIcons`.
- **Customization** - `PCGUtilsEditor/…/Customizations/Enums/PCGUtilsInlineEnumCustomization.{h,cpp}`, a
  renamed + trimmed port of `PCGExInlineEnumCustomization` (radio-group path only). Renders an enum-typed
  property as a row of icon buttons driven by each enumerator's `UMETA(ActionIcon=…)`.
- **Registration** - `PluginCustomizations::Register/UnregisterCustomizations` registers the customization by
  type name for `EPCGUtilsFitMode`, `EPCGUtilsScaleToFit`, `EPCGUtilsJustifyFrom`, `EPCGUtilsJustifyTo`. The
  `ActionIcon` meta on those enums (in `PCGUtilsCore/Public/Details/PCGUtilsFittingDetails.h`) must stay in sync with the icon
  keys registered in the style.

### The leaf node

`Elements/Creation/PrimitiveBuilder/PCGPrimitiveBuilderFactory.h/.cpp`:

- `UPCGPrimitiveBuilderFactoryData` carries `TObjectPtr<const UPCGCreatePrimitiveSettingsBase> Primitive`
  (reuses all 11 existing primitive subclasses **unchanged**) plus `FPCGUtilsFittingDetails Fitting`.
- `UPCGPrimitiveBuilderFactoryProviderSettings` derives **directly** from
  `UPCGUtilsDynMeshFactoryProviderSettings` (no intermediate base layer), matching how
  `UPCGDynMeshBoundsSelectionFactoryProviderSettings` derives directly rather than through an extra layer.
- The leaf operation generates the primitive once at identity to measure its native bounds (cached across
  every seed, since the config is static per node - mirrors what `PCGCreatePrimitive.cpp`'s legacy Bounds mode
  already did), then calls `Fitting.ComputeLocalTransform(...)` and appends into a fresh private mesh.
- **CRC**: `UPCGPrimitiveBuilderFactoryData::AddToCrc` hashes the primitive's class *and* calls
  `UObject::Serialize(Ar)` directly against the `FArchiveCrc32` to fold every reflected primitive parameter
  (Radius, Steps, Origin, ...) into the cache key - chosen over hand-listing every property across 11
  primitive subclasses, since `FArchiveCrc32` is itself a valid `FArchive` and `Serialize` already knows how
  to walk a UObject's tagged properties. `Fitting`'s fields are hashed by hand (it's a plain USTRUCT, not a
  UObject, so there's no `Serialize()` shortcut for it).

### `Create Primitive`'s legacy/Builder split

- `bUseLegacyMode` (Advanced, default `true`) is structural (`GetChangeTypeForProperty`), so toggling it
  rebuilds the node's pins.
- Legacy path is the original code, moved verbatim into `ExecuteLegacy` - zero behavior change for existing
  graphs.
- Builder path (`ExecuteBuilder`) resolves exactly one `Builder` input via
  `PCGUtilsDynMeshFactories::GetInputFactories<UPCGUtilsDynMeshPrimitiveFactoryData>(...)`, creates one
  `Operation`, and for each seed point calls `Operation->BuildMesh(SeedTransform, SeedLocalBounds)` then
  appends the result via the same `AppendMeshTransformed` call the legacy path already used (single-element
  transform array, so no new Geometry Script surface was introduced).

### Why V1 stopped here

Partway through planning the Combine/Boolean/Set-Attribute decorators, it became clear that a "decorator" is
structurally identical to any existing DynMesh **process** element (Smooth, Warp, SetVertexColor, every
Selection, ...) - the only difference is *when* it runs. A process element normally receives concrete
`UPCGDynamicMeshData`/`UPCGDynamicMeshSelectionData` and mutates it immediately; a Builder decorator instead
wants to receive a *promise* of mesh data (a Builder factory) and defer the same kind of mutation until a
seed's transform/bounds are known.

If `UPCGUtilsDynMeshProcessBaseSettings`'s contract could accept **either** concrete DynMesh/Selection data
**or** a Builder factory - producing a new, wrapped Builder factory instead of executing immediately when fed
one - then *every* existing process element becomes usable inside the Builder pipeline for free: `Smooth` a
Builder's output before it's ever materialized, run a Selection-based operation against a not-yet-built
primitive, etc. That's a much bigger payoff than three bespoke decorator classes, but it touches the shared
contract every existing derived element relies on - a different order of magnitude from adding new leaf-only
files. **This was deliberately deferred out of V1** rather than decided in the moment.

### Deferred: Combine / Boolean / Set Attribute decorators (reference design, not built)

Kept here in case the generalized process-base approach above turns out to be too large to land soon, so the
"obvious bespoke" version isn't lost:

- **Combine Builders**: multi-input `Builders` pin
  (`GetInputFactories<UPCGUtilsDynMeshPrimitiveFactoryData>`), `BuildMesh()` = allocate empty mesh, call each
  child's `BuildMesh()` in priority order, `AppendMesh` each in. Structurally
  `Elements/Selections/PCGDynMeshSelectionFactoryGroup.*` minus the AND/OR/NOT mode. Delivers "column from 3
  stacked primitives."
- **Boolean Builder**: exactly 2 required children on `Builders`, `Mode` enum (Union/Subtract/Intersect),
  executes via Geometry Script's mesh boolean function (exact entry point - expected
  `UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean` - to be confirmed against the installed
  engine version when this is built). Delivers "window frame via box minus padded box."
- **Set Attribute decorator(s)**: wraps a single child `Builder`, stamps Material ID / Vertex Color / PolyGroup
  over 100% of that child's resulting mesh (safe - each subtree owns a private mesh, no partial-selection
  tracking needed). Reuse existing Geometry Script attribute calls already used in the module (see
  `Elements/Attributes/PCGSetVertexColor.cpp`).

Open questions to resolve before building either the bespoke version or the generalized one:

- Does `GetRequiredSelectionDomain()`/`RequiresSelection()`/domain-conversion still make sense against a
  Builder factory with no concrete mesh yet?
- Can a shared wrapper intercept "input was a Builder" once, in the base class, and re-invoke each element's
  existing `ProcessMesh(...)` override against each Builder's eventually-built mesh - meaning individual
  elements need zero code changes? (This is the outcome worth aiming for.)
- How does this interact with `FPCGUtilsMeshTargetHandle`/`CreateTarget()`, which currently assumes a concrete
  mesh is available up front?
- Does "Selector" (deferred selection-only predicate) and "Builder" (deferred mesh-producing pipeline) want to
  unify into one concept, or stay separate?
- CRC/caching: a Builder factory's `AddToCrc` needs to fold in whatever deferred chain is attached, the same
  way `UPCGDynMeshSelectionFactoryGroupData::AddToCrc` folds in child CRCs today.

### Planned optimization: dedup identical seed bounds (opt-out, default on)

Raised late in design: many seed sets place large numbers of points that share exactly the same bounds (a
grid of identically-sized cells, a copy of one templated point, etc.). Running the full Builder chain per
point in that case is wasted work - the *shape* the chain produces only depends on the seed's bounds and
scale, never its position or rotation.

**Why that's true, precisely**: `ComputeLocalTransform(SeedTransform, SeedLocalBounds, CandidateBounds,
OutTransform)` only reads `SeedTransform.GetScale3D()` before the final compose step - `SeedTransform`'s
rotation and translation are applied last, purely as a rigid transform on top of already-fitted, already-scaled
geometry. So the *canonical* (unrotated, untranslated) shape a Builder produces is a pure function of exactly
two inputs: `SeedTransform.GetScale3D()` and `SeedLocalBounds` (`Min`/`Max`). Everything else that varies
per-seed (position, rotation) can be applied afterward via one cheap `AppendMeshTransformed` call against a
cached mesh.

**Design** (not yet implemented):

1. Add `bool bDeduplicateSeedBounds = true;` (Advanced, Builder-mode only) to `UPCGCreatePrimitiveSettings`.
2. In `ExecuteBuilder`, key a per-execution `TMap<FKey, TObjectPtr<UDynamicMesh>>` cache on the **exact**
   tuple `(SeedTransform.GetScale3D(), SeedLocalBounds.Min, SeedLocalBounds.Max)` - i.e. memoize `BuildMesh`'s
   two real shape-affecting inputs verbatim, not a derived/pre-multiplied "effective size." This is
   deliberate: folding scale into a single combined size value (e.g. `Size * Scale`) was considered and
   rejected, because `ScaleToFit::None`-mode axes inherit the seed's raw scale directly rather than fitting
   against bounds, and Padding is applied to the *unscaled* bounds before scale is factored in inside the
   existing fit math - pre-folding would silently change both behaviors. Keying on the exact literal inputs
   instead makes this a pure memoization with **zero behavior change**, on or off - purely a performance
   toggle, not a semantics toggle.
3. On a cache miss, call `Operation->BuildMesh(FTransform(FQuat::Identity, FVector::ZeroVector, RealScale),
   SeedLocalBounds)` (identity rotation/position, but the *real* per-seed scale, since scale is part of the
   cache key/shape) and store the result.
4. Whether hit or miss, append the canonical mesh into the output via
   `AppendMeshTransformed(OutputMesh, CanonicalMesh, {FTransform(SeedRotation, SeedPosition,
   FVector::OneVector)}, Identity)` - note `Scale = 1` here, since scale was already baked into the canonical
   mesh's vertices during the cache-miss build.
5. Cache scope is a local variable inside one `ExecuteBuilder` call (not persisted across node executions or
   frames) - simplest option, avoids any GC/lifetime complexity with caching `UDynamicMesh*` objects across
   PCG's own execution/caching boundaries. A future refinement could hoist this further if profiling justifies
   it, but that's out of scope for the initial version.
6. This composes for free with the deferred Combine/Boolean/Set-Attribute decorators once they exist: because
   the cache wraps the single top-level `Operation->BuildMesh()` call, it automatically covers the entire
   composed tree's result for a given (scale, bounds) pair - no per-decorator caching plumbing needed.

Exact-value matching (no epsilon/quantization) is the intended default: it is trivially correct and the common
real-world case (grid generators, copied template points) tends to produce bit-identical bounds already.
Epsilon-tolerant bucketing was considered but deferred as a possible future enhancement, not required to
deliver the win described above.


## Realised without seeds (2026-12-08)

`DynMesh | Copy Builders` in `No Seeds` mode, `DynMesh | To Points` and `DynMesh | Apply Points By Vertex ID` on a
Builder, and the editor Builder preview in its As Authored mode all build a Builder as authored, with no seed point.
(Since 2026-12-11 the editor preview builds on a preview seed by default, so fitting applies there; see Debugging
selections and Builders in `PCGUtilsDynMesh.md`.) In that case a leaf
(every primitive, Star, Static Mesh) does the following:

- It is placed at `Origin * Local Transform`. Origin is the identity for Actor Local, or the world origin in
  actor-local coordinates for World.
- It keeps its authored dimensions and its own pivot (the primitive's Origin setting).
- `Scale To Fit`, `Justification`, `Padding` and `Orientation` do not apply, because they relate the primitive to
  seed bounds. Orientation is not validated.
- The Builder frame it records is that placement.

The code is `FPCGUtilsFittingDetails::ComputeAuthoredTransform`. It runs `ComputeLocalTransform` with those steps
switched off, so the two cannot drift apart. The build context says it is seedless with
`FPCGUtilsDynMeshBuildContext::IsAuthored()`. `SeedLocalBounds` then holds the fallback box (-50 to 50), which only
a Refit or Retarget with no Target reads. Inside a Retarget, `IsAuthored()` is false, and the leaves fit to the
Retarget's target as usual. Seeded fitting is unchanged.
