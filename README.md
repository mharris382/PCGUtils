# PCGKitchen

PCGKitchen extends Unreal Engine's PCG framework with composable Dynamic Mesh processing, procedural vertex
painting, editor asset-authoring workflows, and artist-facing PCG authoring utilities.

Unreal Engine **5.8** · MIT licensed · <https://github.com/mharris382/PCGUtils>

---

## Contents

- [Overview](#overview)
- [Dynamic Mesh Processing](#dynamic-mesh-processing)
  - [One contract for every operation](#one-contract-for-every-operation)
  - [Selectors](#selectors)
  - [DynMesh ↔ Points](#dynmesh-points)
  - [Builders](#builders)
  - [World space and local space](#world-space-and-local-space)
  - [Operation families](#operation-families)
- [Procedural Vertex Painting](#procedural-vertex-painting)
  - [How a Painter graph is built](#how-a-painter-graph-is-built)
  - [Targets and limits](#targets-and-limits)
  - [What you get out of it](#what-you-get-out-of-it)
- [PCG Authoring Utilities](#pcg-authoring-utilities)
  - [PCGActorBase](#pcgactorbase)
  - [Splines and paths](#splines-and-paths)
  - [PCG Marker](#pcg-marker)
  - [PCG Volume](#pcg-volume)
  - [Provider interfaces and shared data](#provider-interfaces-and-shared-data)
  - [Component query nodes](#component-query-nodes)
- [Procedural Asset Authoring](#procedural-asset-authoring)
  - [Save parameters and bake identity](#save-parameters-and-bake-identity)
  - [A representative workflow](#a-representative-workflow)
  - [Committing LODs](#committing-lods)
  - [Data caching](#data-caching)
- [Voxels](#voxels)
- [Experimental — Procedural Fracture](#experimental--procedural-fracture)
- [Also in the plugin](#also-in-the-plugin)
- [Installation](#installation)
- [Requirements and dependencies](#requirements-and-dependencies)
  - [Module layout and removing the authoring modules](#module-layout-and-removing-the-authoring-modules)
- [Examples and documentation](#examples-and-documentation)
- [License, acknowledgements and support](#license-acknowledgements-and-support)

---

## Overview

PCGKitchen began as a set of conveniences for building reusable PCG tools: an actor base that manages its own
bounds and asset save paths, splines and markers that carry procedural control data, and native nodes for
pulling that authored data into a graph. Those utilities are still here and still supported.

What the plugin has grown into is larger. The majority of the codebase is now **PCGKitchenDynMesh**, a layer that
makes Dynamic Mesh geometry behave like ordinary composable PCG data — meshes flow between operations, subsets
of geometry are described by reusable selectors, and mesh work can be deferred into recipes that are realized
against points. **PCGKitchenPainter** builds on that to author vertex colors and vertex masks procedurally, and
**PCGKitchenFracture** borrows Unreal's Geometry Collection stack as a transient modelling backend.

The consistent goal across all of it is that these workflows should feel *native to PCG*: data flows between
operations, behaviour is reusable, point processing participates in mesh work, and repetitive editor
bookkeeping is automated where practical.

| Module | Role |
|---|---|
| `PCGKitchenDynMesh` | PCG-native Dynamic Mesh processing: selections, selectors, builders, topology, attributes, conversion |
| `PCGKitchenPainter` | Procedural vertex-color and vertex-mask authoring for Dynamic Meshes and Static Mesh Components |
| `PCGKitchen` | Provider interfaces, shared path/bake data, bake settings, save parameters, general PCG nodes |
| `PCGKitchenComponents` | **Authoring.** PCG Actor, PCG spline/marker/volume/shape path components, Static Mesh Brushes, and the Get nodes that read them |
| `PCGKitchenModifiers` | **Authoring.** Modifiers (Array, Mirror): as stacks on components, applied by the Get nodes, and as the `Modifier \|` nodes that run them on DynMeshes, Builders, points and splines |
| `PCGKitchenCore` | Shared factory foundation used by the Selector, Builder and Painter families |
| `PCGKitchenDynMeshCore` | Mesh services with no nodes, shared by the mesh, voxel, fracture, painter and selector modules: spaces, mesh identity, content hashing, projection, shells, selection data |
| `PCGKitchenGeometryCollection` | **Experimental.** Geometry Collections as PCG data: conversions to and from meshes, assets and level components, bone selections and bone edits |
| `PCGKitchenFracture` | **Experimental.** Cutting a Geometry Collection: Voronoi, planar and mesh fracture, and the Dataflow processor. Builds on `PCGKitchenGeometryCollection` |
| `PCGKitchenDataCache` | Saving and reloading PCG data as cache assets |
| `PCGKitchenEditor` | Component visualizers, details customizations, editor styling |

The two authoring modules can be removed without touching the PCG element modules; see
[Module layout and removing the authoring modules](#module-layout-and-removing-the-authoring-modules).

---

## Dynamic Mesh Processing

### One contract for every operation

PCGKitchenDynMesh is not a set of Geometry Script functions re-exposed one node at a time. Almost every node that
touches an existing mesh derives from a single settings contract, and that contract is what makes the nodes
compose.

A process node's main input accepts **either** a Dynamic Mesh **or** a DynMesh Selection, and it exposes one
optional **Selector** pin:

- Given a whole mesh, a connected Selector produces the effective selection.
- Given a selection, a connected Selector is intersected with it.
- Given neither, the operation applies to the whole mesh — unless it is one that requires a selection, in which
  case the graph warns and skips rather than silently doing something surprising.

Selection pins are domain-agnostic. A triangle selection handed to a vertex-domain operation is converted
centrally, using Geometry Script's inclusive conversion semantics, rather than being rejected or quietly
producing nothing. You never have to rebuild an upstream selection to satisfy a downstream node's internal
element type.

Operations that change topology go a step further: they report the geometry they created. Extrude, Inset and
Bevel can hand their result back as selection data, or as a reusable **Result Selector**, so the classic
modelling chain works directly in a graph:

```
Select Up Faces ─▶ Extrude ─▶ Inset ─▶ Extrude ─▶ Bevel
                     └── Result Selector ──┘
```

### Selectors

Many mesh operations should only apply to *part* of a mesh. Rather than every node inventing its own targeting
settings, PCGKitchenDynMesh separates the question "which geometry?" from the question "what do I do to it?".

A **Selector** is a reusable predicate on mesh elements, travelling on its own colored pin. It carries no mesh:
the same Selector can drive several operations, sit inside a subgraph, or be evaluated against different meshes.

If you have used PCGEx, the mental model transfers directly:

> **PCGEx Filters → subsets of PCG points**
> **PCGKitchen DynMesh Selectors → subsets of mesh geometry**

The architecture is deliberately modelled on PCGEx's factory pattern, but there is no dependency in either
direction and no API compatibility is implied.

Selectors currently available include selection by **normal**, **distance**, **PolyGroup**, **vertex color**,
**self-occlusion**, **point bounds**, **vertex IDs**, **proximity to a spline**, **sharp edges**, **edge
direction**, and **triangle properties**; plus the modifiers **Expand**, **Contract**, **Expand to Connected
Region**, and **Extract Selection Boundary**. A **Selection Logic** node nests them into AND / OR / NOT groups,
with a per-child priority that controls short-circuit order — put cheap or highly selective predicates first
and the expensive ones never run on excluded elements.

Every selection operation offers two presentations of the same implementation: a **Selection** mode that
materializes concrete selection data, and a **Selector** mode that decorates an upstream Selector and stays
reusable. There is one node per algorithm, not two.

<a id="dynmesh-points"></a>
### DynMesh ↔ Points

This is one of the defining ideas of the module.

PCG already has a mature ecosystem for querying, filtering, transforming, sorting, sampling and randomizing
points — and PCGEx extends it considerably further. PCGKitchenDynMesh does not attempt to recreate any of that
for mesh elements. It instead makes mesh information available *as points*, lets the existing ecosystem do the
work, and then turns the result back into something a mesh operation can consume.

```
Dynamic Mesh
   └─▶ DynMesh To Points / Sample DynMesh / Selection To Points
          └─▶ PCG + PCGEx point filtering, attribute math, scatter, sorting
                 └─▶ Select from Vertex IDs / Triangle IDs / Select in Bounds  (Selector)
                        └─▶ any Dynamic Mesh operation
```

The nodes that bridge the two representations:

| Node | Direction |
|---|---|
| **DynMesh To Points** | Vertices → points, preserving position, vertex color and normal-derived rotation. Optionally writes the source vertex ID to a named attribute. |
| **Sample DynMesh** | Surface → points, matching the vanilla Mesh Sampler's sampling modes and metadata conventions, but scoped by a selection or Selector. |
| **DynMesh Selection To Points** | The vertices a selection touches → points. |
| **DynMesh Selection To Paths** | Selection boundaries → path data. |
| **DynMesh \| Bound Selector To Points** | What a bound Selector selects → one point per triangle, edge or vertex, whichever the Selector is about. Inserted by itself when a bound Selector is wired onto a Point pin. |
| **DynMesh \| From Bound Selector** | A bound Selector → the DynMesh it is bound to. Sample, Selection To Paths, Route Path and Trace Surface Path can also read a bound Selector directly (*Use Bound Selector*). |
| **Select from Vertex IDs** | Points carrying vertex IDs → Selector. Switch its ID Mode to Triangle IDs (alias: *Selection From Triangle IDs*) to read triangle IDs instead, producing a triangle-native selection. |
| **Select in Bounds** | Point bounds → Selector. |
| **DynMesh \| Apply Points By Vertex ID** | Points → vertex positions, normals, vertex colors (whole or per-channel) and UV channels, matched by a vertex ID attribute. (The legacy order-matched *Apply Points To Dynamic Mesh* node is deprecated and hidden from the palette; existing graphs keep working.) |
| **Painter by Vertex ID** | Points → per-vertex paint values, by explicit vertex correspondence. |

Because these are ordinary PCG point data on ordinary point pins, anything that consumes points can sit in the
middle of that pipeline.

### Builders

A **Builder** is a mesh with fitting settings: it has its own size, and it knows how to scale and align itself to
whatever you place it on.

Eleven Builder nodes cover the Geometry Script primitives (Box, Sphere, Capsule, Cylinder, Cone, Torus,
Rectangle, Rounded Rectangle, Disc, Linear Stairs, Curved Stairs). `Builder | Star` adds a star prism with a fanned
cap, and `Builder | Static Mesh` makes any Static Mesh asset (at a chosen LOD, materials kept) a Builder like the
others, fitted by the asset's own bounds. Every shape node is also listed as `DynMesh | <Shape>` (`DynMesh | Box`,
`DynMesh | Sphere`, ...): the same node with **Output DynMesh** on, which puts the shape out as DynMesh data with no
Builder step. Each exposes its parameters as normal
overrideable PCG properties, plus a shared **Fitting** block that decides how the shape is sized and placed
against a seed point's own bounds:

- **Scale To Fit** — none, uniform, or a per-axis strategy (Fill, Min, Max, Avg)
- **Justification** — per-axis alignment of the primitive within the seed bounds
- **Padding** — per-axis inset or outset applied before fitting (two boxes from one seed, differing only by
  inset, is what makes a window frame a boolean subtract away)
- **Local Transform** — an offset/rotation/scale pre-transform on the primitive itself

A Builder plugs into any DynMesh node. Extrude, Bevel, Boolean, Transform, Set Material and most others change its
mesh and hand back a Builder, still carrying the same fitting. A node that only reads a mesh, or needs a value from the
mesh's attributes, takes the Builder's mesh at its own size and continues as DynMesh. `Builder | To DynMesh` does that
explicitly and drops the fitting.

```
Box Builder ─┐
             ├─▶ Boolean Subtract ─▶ Set Material ─┐
Box Builder ─┘      (still a Builder)              │
                                      PCG Points ──┴─▶ Copy Builders ─▶ DynMesh
```

`DynMesh | Copy Builders` places Builders on points, and `DynMesh | Extrude Along Path` places one on every segment of a
path. The finished mesh is fitted as a whole. Several Builders can feed Copy Builders at once to compose one shape per
seed, and its output mode controls the split: one mesh per seed, one mesh for everything, one per Builder, or one per
Builder per seed. `Builder | Refit` changes only the fitting settings you tick, such as the Z alignment.

### World space and local space

PCG authors points, splines and bounds in world space; Dynamic Mesh geometry in this module is target-actor
local. Nodes that combine the two handle the conversion themselves through shared space helpers — point-bounds
selectors, spline selectors, Copy Builders seeds, painter brush centres and fracture site points all compare
correctly without you wiring transform maths into the graph.

That said, this is honest rather than magical. Unreal's `UPCGDynamicMeshData` carries no record of which space
a mesh is in, so conversion can only be automatic where a node knows the provenance of the data it was given.
The explicit **ToWorld** and **ToLocal** nodes remain part of the toolkit for arbitrary meshes, and operations
that take directions or distances work in the coordinate space of the mesh they are given.

### Operation families

A representative sample rather than a full node list — see *Examples and documentation* below.

**Creation** — `Copy Builders`, the primitive `Builder | …` nodes (the eleven Geometry Script shapes, Star, and
Static Mesh), `SplineMesh To DynMesh` (deforms a
static mesh along every segment of a PCG spline), `Extrude Along Path` (Blender-style curve to mesh: sweeps a
profile with mitred corners, or stretches and welds a Static Mesh or Builder over every path segment), `Get Spline Mesh Data` (extracts already-authored Spline Mesh
Component geometry from actors in the level).

**Topology** — `DynMesh Boolean` (full Geometry Script boolean set, N:N / N:1 / 1:N broadcasting, sequential
operands, optional per-operand PolyGroup tagging, and a mode that splits the result into separate A-derived and
B-derived outputs), `Extrude DynMesh Faces`, `Inset DynMesh Faces`, `Bevel DynMesh Edges`, `Delete DynMesh
Selection`, `Separate DynMesh Selection`, `Remesh DynMesh` (uniform and adaptive), `Simplify` (the full
Geometry Script simplification library, plus Blender's Decimate modes: ratio, Un-Subdivide and Planar with an angle limit
and delimits; also in the palette as `Decimate`), `Separate Islands` (one DynMesh per connected island), `Plane Slice` (Geometry Script's plane slice, like
Blender's Bisect: one plane, evenly spaced planes fitted to the bounds, or a plane per point; keep both sides, open a
gap, cap the cut, or keep one side), and
`Merge by Distance`, and the hull nodes `Convex Hull`, `Swept Hull`, `Convex Decomposition` and `Oriented Box`
(Geometry Script's containment functions, for proxies, blockouts and collision prep).

**Deform** — `Smooth DynMesh`, `Warp DynMesh` (bend, twist, flare/squish), `Transform DynMesh`, `Deform DynMesh
Along Spline`, `ToWorld` / `ToLocal`.

**Attributes** — `Set DynMesh Material`, `Set DynMesh Vertex Colors`, `Set DynMesh PolyGroup`, `Clear DynMesh
PolyGroups`, the PolyGroup generators (`PolyGroups From Angle Threshold`, `PolyGroups From Polygon Detection`,
`UV Islands To PolyGroups`, `Connected Islands To PolyGroups`, `Copy PolyGroups Layer`), `Project DynMesh UVs`.

**Selection** — the Selector and Selection families described above, plus `Build DynMesh Selection` to
materialize a Selector against a mesh.

**Conversion and output** — `DynMesh To Points`, `Sample DynMesh`, `DynMesh Selection To Points`, `DynMesh
Selection To Paths`, `Write DynMesh LODs`.

Also included: brush actors and components (`DynMeshBrushActor`, `StaticMeshBrushActor`,
`StaticMeshBrushComponent`) that expose additive/subtractive brush configuration and convert static-mesh
geometry for Dynamic Mesh workflows, and a reusable closest-point **surface correspondence** utility for
transferring per-corner attributes between two representations of the same surface.

---

## Procedural Vertex Painting

Vertex colors are cheap procedural data embedded directly in a mesh: material masks, texture and material
blending, per-instance colour variation, surface effects, environment blending, and reusable mesh variation all
fall out of having the right values in the right channels.

PCGKitchenPainter is an authoring system for those masks, not a node that sets vertex colors. The point is to
make complex vertex data practical to produce procedurally, instead of hand-painting every asset.

### How a Painter graph is built

A **Painter** is a reusable field expression evaluated per mesh sample. It produces either an untargeted scalar
or a color with explicit valid channels; the consuming node decides where the result is written.

**Providers** produce values:

| Painter | What it evaluates |
|---|---|
| **Axis Gradient Painter** | A clamped projection between Start and End along a normalized axis, in mesh-local or world space, optionally inverted |
| **Bounds Brush Painter** | PCG points as independently sized world-space brushes — oriented ellipsoids fitted to point bounds, or a uniform radius from an attribute — with an optional solid inner core, Hard/Linear/Smooth falloff, and Max/Min/Add/Multiply overlap reduction |
| **Distance Painter** | Distance from each vertex to the PCG points in range (center, bounds sphere or bounds box; Euclidean, Manhattan or Chebyshev), blended between Min and Max Radius with Linear/Smooth/Power/Exponential/Curve falloff, a separate out-of-range value, and Nearest/Max/Min/Average/Add/Multiply for overlapping points |
| **Painter by Vertex ID** | Explicit point → vertex correspondence, reading values from an attribute. Not projection, not falloff |
| **Random Value by Mesh Island** | A deterministic value per connected component of the mesh, seeded stably so adding geometry elsewhere does not reshuffle existing islands |
| **Selection Painter Switch** / **Selection to Painter** | A DynMesh Selector classifies every vertex, and each branch is a constant or another Painter |

**Composition** combines them: **Painter Blend** (Add, Subtract, Multiply, Darken, Lighten, Mix, Screen, with a
Factor and an optional scalar Mask), and **Combine Painters**, which takes optional R / G / B / A Painter inputs
and produces a single color Painter.

**Consumers** write the result: **Paint DynMesh Vertex Color** and **Paint Static Mesh Vertex Colors**. Both
expose Write Channels, so a Painter graph can author the red channel without disturbing what is already in
green, blue or alpha — and both scope their write by the usual selection/Selector contract.

Whatever the target, the whole Painter graph is evaluated exactly once, against one canonical mesh, in a single
traversal. Color writes are seam-aware: a vertex's result is written to every color element attached to it, so
UV and normal seams do not show up as painting artifacts.

### Targets and limits

Two target types are supported today:

- **Dynamic Mesh** — the mesh in the graph is painted in place.
- **Static Mesh Components** — targets are resolved from a soft-object-path attribute (the `ComponentReference`
  that `Get Static Mesh Data` emits by default). Painting writes the component's **override vertex colors**;
  the `UStaticMesh` asset itself is never modified. The Painter is evaluated on a canonical LOD0 mesh, and the
  painted channels are transferred to lower LODs by closest-point projection, so randomized and
  topology-dependent Painters stay spatially consistent across the LOD chain.

Current limitations, stated plainly:

- Static Mesh painting is an **editor-authoring** operation — game thread, transacted, never cached.
- **Nanite-rendered components are skipped** with a graph warning; the Nanite raster path ignores override
  vertex colors.
- **ISM / HISM components are skipped** with a graph warning; one override buffer is shared by every instance.
- `Painter by Vertex ID` requires a native Dynamic Mesh target and is rejected on Static Mesh Components.
- Geometry Collections, Mesh Paint Textures and per-instance painting are not supported.

### What you get out of it

**Ground blending.** An Axis Gradient Painter along the vertical axis produces a mask that a material reads to
dissolve the base of an asset into the terrain — no per-asset painting, and the same graph works on every mesh
it is pointed at.

**Reusable mesh variation.** Because brushes come from PCG points, spatial regions can author parts of a mask
procedurally. Placing PCG Markers over a bird mesh and feeding them to a Bounds Brush Painter writes a palette
coordinate into the red channel; the material reads `VertexColor.R` as a gradient lookup. The same underlying
mesh then produces dramatically different species — a scarlet macaw and a very different bird are the same
asset with different marker placement.

**Composite masks.** Painters combine like any other expression — an axis gradient multiplied by a brush field,
written to alpha as a wind mask, while a separate brush field writes red as a blend mask, all in one traversal.

---

## PCG Authoring Utilities

The original layer of the plugin: components and actors that make reusable PCG tools cleaner to author, and
native nodes that pull their authored data into a graph.

### PCGActorBase

`APCGActorBase` is a reusable actor base for PCG-driven tools. It owns a PCG component and an editor bounds
box, computes bounds from its splines, PCG Marker and PCG Volume Components and other bounds providers, and can
regenerate when its utility components are edited. Editing or moving a marker or volume rebuilds the bounds box
straight away (`UPCGUtilsHelpers::RefreshOwnerPCGBounds`); `Refresh Bounds` does it by hand. It also provides:

- A stable seed and standardized bake settings.
- Save name, save path, asset group label, and baked-asset metadata.
- Pre-bake and post-bake override graphs.
- A Call in Editor action to recenter the actor pivot without moving attached spline geometry.
- Blueprint hooks for custom bounds, editor color, and remapping other local-space data after recentering.

Its purpose is to remove manual asset bookkeeping from tools that generate persistent assets.

### Splines and paths

**PCG Spline Component** extends Unreal's spline component with the `PCGPathProvider` interface and shared
`PathData`: a path group ID, **PathDensity**, **PathColor**, **PathWidth**, **PathHeight**, and a per-path
override graph. Spline-authored tools therefore carry procedural control data with the spline itself, instead
of requiring a parallel set of parameters somewhere else. It also supports optional curved-segment
subdivision, editor colors, and edit-triggered regeneration.

**PCG Child Spline Component** copies a normalized section of an attached spline, or of a tagged spline
component on another actor. It handles open and closed sources, forward wrapping across a closed-loop seam,
configurable endpoint tangent modes, preserved editable points before and after the copied section, a Z offset,
automatic source-change detection, and manual refresh. Its visualizer marks the copy range on the source.

**Shape Path Component** produces an ordered path from an instanced shape generator rather than hand-edited
control points — Circle, Arc, Rectangle, Polygon and Star are built in. It and the **Image Path** component (paths
traced from a texture, see [Docs/PCGUtilsTextures.md](Docs/PCGUtilsTextures.md)) derive from
`UPCGPathProviderComponent`, which gives both the same Path Data, modifier stack, regeneration on edits and moves,
PCG bounds and editor behaviour. The editor draws a path component only while it is visible (Rendering > Visible),
and clicking any of its lines or dots selects it. Its **Editor** category sets the colours (paths take Path Color
when Editor Color Matches Path Color is on and Path Color is checked) and **Draw Points** (on for Shape Path, off
for Image Path, whose image corners always keep a clickable dot).

**PCG Spline Component** has two advanced Editor switches, both on by default: **Editor Spline Colors Match Path
Color** sets Editor Spline Unselected Color from Path Color, and **Enable Scale Visualization from Path Width**
turns on Scale Visualization and sets its width to half of PathWidth (the engine draws it on each side). Each only
acts while its Path Data toggle (Path Color, PathWidth) is checked, and is greyed out otherwise. **PCG Shape Spline Component**
generates a real spline component from the same generators, optionally preserving manual point offsets as
generator settings change.

**Path | Offset** grows or shrinks paths by a distance. Closed paths use the engine's Clipper2 offset with Mitre,
Round or Square joins, so an inset can split a path into several pieces or remove it; open paths get a parallel path
on one side or a closed outline. Point attributes carry onto the new points (interpolated, nearest, or none). See
[Docs/PCGUtils/PathOffset.md](Docs/PCGUtils/PathOffset.md).

![](https://i.imgur.com/utLnXaE.png)

### PCG Marker

A **PCG Marker Component** is a manually positioned PCG point represented as a *component* rather than an
actor. It carries bounds and standardized point data — group ID, density, steepness, color, and a per-point
override graph — and is retrieved into a graph with **Get Marker Data**.

The component-based approach is deliberate. Markers belong to and move with the PCG tool that owns them,
instead of scattering large numbers of independent marker actors through the World Outliner. The editor
visualizer supports configurable selected/unselected colors, fill opacity, wireframe display, and ellipsoid
drawing.

![](https://i.imgur.com/usURBXv.png)

### PCG Volume

A **PCG Volume Component** is a volume that lives on any actor, like a marker: a Box, Sphere, Cylinder, Cone or
Capsule, placed and sized by the component's own transform plus `Box Extent`, `Radius` and `Half Height`
(a capsule's half height includes its rounded ends). **Get PCG Volume Data** outputs each one as volume data
that tests points against the exact shape, rotation and non-uniform scale included, or as a closed DynMesh
(`Sides` sets how finely round shapes are meshed). It carries `VolumeID`, `VolumeDensity` and `VolumeColor` for
optional `@Data` attributes, contributes to a PCG Actor's bounds box, and draws in the editor with the same
color and opacity settings as markers. It has no collision.

Unreal's brush cannot be reused for this: `UBrushComponent` is not exported for subclassing, and the geometry
brush tools only edit Volume actors. On a Volume actor, `Shape = Owner Volume` reads that actor's brush instead;
components saved before the shapes existed load as Owner Volume when they sit on a Volume actor.

### Provider interfaces and shared data

Blueprint-compatible interfaces decouple the PCG nodes from concrete component classes:

- `PCGPathProvider` — ordered path points, local/world-space indication, path metadata, closed-loop state.
- `PCGPointProvider` — point collections with shared point metadata.
- `PCGBoundsProvider` — actor-relative bounds contribution.
- `PCGComponentProvider` — access to a primary PCG component and its regeneration policy.

`FPathComponentData`, `FPointComponentData`, bake settings and override-graph types give these systems
consistent metadata and extension points. Implement an interface on your own component and the existing query
nodes pick it up.

### Component query nodes

- **Get PCG Path Data** — collects any `PCGPathProvider` as point array data or PCG spline data, preserving path
  metadata and tags.
- **Get PCG Point Data** — collects points from `PCGPointProvider` components.
- **Get Marker Data** — retrieves marker components and their point metadata.
- **Get PCG Volume Data** — retrieves PCG Volume Components as volume data or DynMeshes.
- **Get PCG Spline Data**, **Get Shape Path Data**, **Get Spline Data With Overrides** — the specialized path
  component workflows.
- **Get Static Mesh Data** — choose Static Mesh Components (the default), Instanced Static Mesh Components,
  or All Meshes. Static components emit one point; ISMs and HISMs emit one point per instance, using each
  instance's world transform and mesh-local bounds. Each component produces its own point-data collection
  with its mesh, optional material, actor, and `ComponentReference` attributes and component/actor tags.
  The debug-component filter defaults on and matches the PCG `PCG Generated Debug Component` tag.
  Optional filters require visibility (including not hidden in game), enabled query/physics collision,
  collision profile, object type, and a trace-channel response. Collision criteria combine with AND.
  The inherited **Ignore PCG Generated Components** option defaults off here so non-debug generated ISMs
  remain available; enable it to exclude all PCG-generated components.
- **Get ISM Data** — reads instanced static mesh components (ISM and HISM) back into PCG: one
  `PCGPointArrayData` per component, one world-space point per instance, with the mesh's bounds. The mesh
  (`Mesh`, per point) and optional material (`@Data.Material`, once per data set) land in the domain their
  name picks. See [Docs/PCGUtils/ISMDataAndCopySockets.md](Docs/PCGUtils/ISMDataAndCopySockets.md).
- **Param | Get MPC Values** — reads parameters of a Material Parameter Collection into a one-entry attribute
  set, one named attribute per listed parameter, from the asset's defaults or the world's live values. Vectors
  can be written as Vector4, Vector, Vector2 or a single channel. See
  [Docs/PCGUtils/GetMPCValues.md](Docs/PCGUtils/GetMPCValues.md).
- **Utils | Copy Sockets** — treats each point as an instance of its mesh and replaces it with one point per
  selected socket (by name list, by tag, or all), keeping the point's attributes.
- **Get Override Graph Sets** — routes data according to serialized override-graph metadata.
- **Capture / Restore** aliases for Density, Position Z and Bounds — stash a point property, do something to
  the points, put it back.

![](https://i.imgur.com/f2wDGJI.png)

---

## Procedural Asset Authoring

PCGKitchen is useful for runtime generation, but a lot of it exists to support the *editor* case: using PCG to
process authored geometry and commit an optimized result as a real asset.

The recurring friction there is bookkeeping. A graph that produces assets needs to decide a name and a path
every time it runs, and doing that by hand — or through a save dialog on every execution — makes the workflow
unusable. PCGKitchen is built so the graph can determine asset name, save path and actor-specific identity on its
own.

### Save parameters and bake identity

**Get Asset Save Parameters** derives the `AssetName` and `AssetPath` strings that PCG's asset-saving nodes
expect, from an existing asset reference. It works from a soft object reference set on the node, or in bulk
from a soft-object-path attribute on an Attribute Set. By default it appends a suffix (`_Copy`) so the derived
name can never collide with the source asset; enable **Use Actual Asset** when you intend a downstream node to
modify or replace the source.

**Param | Write Save Parameters** adds `AssetName`, `AssetPath` and the planned `Asset` soft reference to the
`@Data` of whatever you are about to save. Its In/Out pins are typeless and take the type of what is connected
(DynMesh, points, PCGEx data, anything with `@Data`). It reads the actor's Bake Settings when there are some and otherwise warns and uses the
Bake Settings on the node, which start from the project defaults (turn on Require Actor Bake Settings to make
that an error). Bake Settings choose the folder: **Local Folder** (default) is a `_Generated` folder beside the
level, as Modeling Mode does; **Global Folder** is one project-wide path. A unique name per actor and PCG
component is derived when none is set, so it works on a plain PCG component in a level. An optional `@Data.Label`
and a constant label on the node are appended, and Append Number adds `_1`, `_2` when several inputs would get
the same name. The group label is empty by default (no more `DefaultGroup_` prefix). **Param | Get Actor Bake
Save Parameters** is withdrawn from the palette (use Get Actor Property on `BakeSettings`); placed nodes still work. See
[Docs/Actor Bake Save Parameters.md](Docs/Actor%20Bake%20Save%20Parameters.md).

**Bake settings** are convention-based rather than interface-based. Bake subgraphs read a visible actor
property named exactly `BakeSettings` using the vanilla **Get Actor Property** node. `APCGActorBase` already
provides it; to integrate a custom actor, expose an `FPCGUtilsBakeSettings` property with that name. The
struct supplies the baked asset save name, the output directory, a group label (the final name is
`{GroupLabel}_{SaveName}`), and pre/post-bake override graphs. The default output directory comes from the
plugin's project settings, `/Game/_Generated` out of the box.

To get a baked mesh back, the Blueprint helper **Resolve Bake Settings To Static Mesh** loads the Static Mesh at
`{BakedAssetSavePath}/{BakedAssetSaveName}{NameSuffix}`. Use the optional suffix for the extra meshes a bake writes
(`Green`, `Barrier`, ...). It returns none when nothing is there or the asset is not a Static Mesh.

When baking several meshes from one graph, give each Dynamic Mesh data set a distinct `@Data.Label` so the
derived save names stay unique.

### A representative workflow

1. An artist places editor-only rock meshes to block out a cliff section.
2. A PCG graph gathers those components and processes them — boolean union, cleanup, selection-driven material
   assignment, vertex painting.
3. The merged geometry is optimized.
4. A persistent Static Mesh asset is written to an automatically determined path and name.
5. The authored source geometry stays editor-only while the baked result is what ships.

Note on scope: the asset *creation* step uses Unreal's own PCG asset-saving nodes. What PCGKitchen contributes is
the identity around them — name, path, group, actor association — plus the LOD commit step below.

### Committing LODs

**Write DynMesh LODs** writes each incoming Dynamic Mesh into a specific LOD slot of a target Static Mesh
asset, mapping inputs either by connection order or by an `LOD<N>` tag. It can create the target asset if the
path does not resolve, sets each written LOD to "no further reduction" with explicit screen sizes so the
engine's reducer does not re-touch geometry you already decimated, and reports per-LOD status on an output pin.

It marks the package dirty and deliberately **does not save it** — a batch run should save once at the end
rather than once per asset. The node is editor-only, main-thread, and never cached, because it writes to state
that PCG's cache cannot see.

### Assigning baked meshes to components

**Param | Assign Static Meshes** puts baked meshes onto Static Mesh Components already in the level, pairing
each mesh with a component by label (a `@Data.Label` carried through Save Static Mesh, or the asset's name). With
Clear Unmatched, a component whose label got no mesh this run is emptied, also when the bake branch did not run.
It sets the mesh directly, skips components that already have it, and sends no property-changed notification, so
an editor graph that regenerates on change is not set off by its own result. See
[Docs/PCGUtils/AssignStaticMeshes.md](Docs/PCGUtils/AssignStaticMeshes.md).

### Data caching

**Save PCG Cache Data** / **Get PCG Cache Data**, with the `PCGDataCacheComponent`, persist PCG data into cache
assets — a runtime folder for data intended to be cooked and loaded in game, and an offline folder for
editor-only results. The save path is resolved from the component and project settings and written without a
save dialog, which is what makes it usable inside a graph that runs repeatedly.

---

## Voxels

`PCGKitchenVoxel` works on voxel sets that are ordinary point data: one point per occupied cell, with the cell size in
`@Data.VoxelSize` and an optional grid placement in `@Data.VoxelGridTransform`. There is no voxel data type, so every
point node still works on them and the engine's Volume Sampler output goes straight in (add `@Data.VoxelSize`). A point
with a `VoxelSpan` attribute covers a box of cells (a chunk); every node reads a chunked set exactly as its expanded
form.

- **Voxel | To DynMesh** builds the closed outer surface, square or beveled (Shape Bevel cuts convex edges and fills
  concave ones, with one amount, convex/concave, or convex/concave by top/side/bottom, scalable per point): materials (constant or per cell), hard or smooth vertex
  colors, grid, per-face or atlas UVs, a manifold-extrude style surface offset from point bounds, and optional
  merging of coplanar faces without cracks.
- **Voxel | Pack Points** packs loose points into the empty cells against one or more voxel grids, fully or part
  way (constant, random, per-point or distance settle amounts), without overlapping boxes. Points move in order
  along paths through empty space, prefer snug cells, and can output their routes for animation.
- **Voxel | Compress** / **Voxel | Expand** merge equal cells into chunks and back. **Voxel | Compress Random** tiles the cells with random-size boxes instead, for looks.
- **Voxel | Transform Grid** moves, turns and scales whole voxel sets about a pivot (a spot in each set's bounds or a position), with every value a constant or read from each set's @Data, so parts split from one grid can each turn their own way.
- **Voxel | Rasterize** turns a DynMesh or a closed point path into cells: Fill (inside), Intersect (touched by the surface) and Surround (a shell just outside), any mix, on its own grid or on another voxel set's grid (Grid pin) so the cells line up with it.
- **Voxel | Boolean** unions, intersects or subtracts voxel sets cell by cell (by grid index, so touching faces never matter); Out is the In set with cells added or cut, keeping its metadata, tags and @Data.
- **Voxel | Match Rules** is rule tiles for voxels: ordered rules (which faces are open, thin) that may turn to fit, written in the mesh's frame; each matched cell's point is turned to fit and gets a mesh index for a mesh collection to pick by. Rules are plain structs (inline, graph parameters, a shareable data asset) with a one-line text form.
- **Voxel | Offset Surface** moves a voxel set's surface by any number of cells: whole layers are added or removed (Delete, or Push so the surface keeps its values), the fraction moves each cell's open faces (its bounds), and inside corners are carved by splitting those cells into boxes.
- **Voxel | Shift Seams** slides the interior seams between boxes so they become uneven while filling exactly the same space (outer shape unchanged); chain it after Compress Random.
- **Voxel | Select | Numeric Compare** / **Bool Compare** select cells by a point attribute of the voxel set they are used on, so Cell Properties output filters cells directly.
- **Voxel | Cell Properties** writes per-cell attributes: open sides (bitmask, count, direction vectors), surrounded, inside corners (concave edges and corners),
  and optionally neighbour count, depth from the surface, cells above, sky visibility, connected components and cell
  index.

The contract and every node's rules are in `Docs/PCGUtilsVoxel.md`.

---

## Experimental — Procedural Fracture

> **`PCGKitchenFracture` is experimental.** The pipeline works end to end and is covered by round-trip tests, but
> the node set is deliberately small and the module should be treated as a prototype.

Unreal's Chaos Fracture / Geometry Collection stack does robust solid decomposition that is genuinely hard to
reproduce with Dynamic Mesh boolean and topology work, and PCG is already good at producing the spatial inputs
that drive it. `PCGKitchenFracture` joins the two — as a **transient procedural modelling backend**, not as a
runtime destruction feature. Nothing it creates becomes an asset, actor, component or package.

```
Source DynMesh ─▶ DynMesh To GC ─▶ Fracture GC ─▶ GC Bones To Points ─▶ PCG / PCGEx filters
                                        ▲                                        │
                          Voronoi Fracture (uniform or from points)              ▼
                                                             Select Bones From Points
                                                                        │
                            Result DynMesh ◀── GC To DynMesh ◀── Prune GC
```

- **Fracture behaviour is a factory family.** `Uniform Voronoi Fracture` scatters its own sites through the
  target's bounds; `Voronoi Fracture From Points` places one cell per PCG point, so the fracture pattern can
  follow a scatter, a density field, or any filtered point set. Both feed the same `Fracture GC` executor.
- **Bone selection is a separate family**, driven by ordinary points. `GC Bones To Points` emits one point per
  piece with optional per-piece attributes — parent, hierarchy level, bounds volume, and an exact
  original-surface vs. fracture-cut breakdown including an `ExposureRatio` that makes "pick visible pieces"
  scale-invariant. Filter those points with any PCG or PCGEx node, then `Select Bones From Points` → `Prune GC`.
- **Collection state is validated.** Every collection carries a lineage id, revision and state id; applying
  bone indices from one state to another is a graph error rather than a silent mis-selection.
- **It re-enters the DynMesh ecosystem cleanly.** `GC To DynMesh` writes a `GC_Bone` PolyGroup layer per source
  bone and keeps the engine's internal-faces layer, both readable by `Select by PolyGroup` — so "assign a
  different material to the walls of the cavity I just carved" needs no fracture-specific node.
- **Optional cluster output.** `GC Bones To Points` can also emit the piece adjacency graph on an Edges pin,
  shaped to the convention PCGEx uses to recognize a cluster, so flood fill and pathfinding can expand a
  selection to neighbouring pieces. The contract is reproduced, not depended on — there is no link against
  PCGExtendedToolkit.

Known limitations: surface noise is expensive because the engine couples displacement to cut-face tessellation;
internal-face UVs are unscaled; and fracture cannot be time-sliced. `GC | Save Asset` commits a transient result
through PCG's standard asset-export path and exposes the Geometry Collection render, Nanite, collision, mass,
clustering and damage settings needed to produce a configured asset.

---

## Also in the plugin

Chaos Cache, Material Cache and Simulation development modules are preserved on `5.8-Experimental`; they are
not part of the main release plugin. Textures and Texture Shaders remain included.

**PCGKitchenDataCache** — described under *Procedural Asset Authoring* above.

---

## Installation

1. Clone or download this repository into your project's `Plugins` directory:

   ```
   YourProject/Plugins/PCGKitchen
   ```

2. Ensure the required engine plugins are enabled (see below). PCGKitchen enables them through its descriptor,
   so this normally happens automatically.
3. For a source checkout, compile the plugin in a C++ host or package it with Unreal Automation Tool. For a
   matching precompiled distribution, copy the installed plugin into Plugins/PCGKitchen; Blueprint-only projects
   can open it without converting the project to C++ or compiling the plugin.
4. Restart the editor. In a PCG graph, search the palette by prefix: `DynMesh |`, `Builder |`, `Select |`,
   `Selector |`, `Painter |`, `Voxel |`, `GC |`, `Path |` and `Param |`. Mesh nodes are in PCG's Dynamic Mesh category.

---

## Requirements and dependencies

- **Unreal Engine 5.8** (`"EngineVersion": "5.8.0"`).
- Engine plugins, all enabled by the PCGKitchen descriptor: `PCG`, `GeometryScripting`,
  `PCGGeometryScriptInterop`, `GeometryCollectionPlugin`, `Fracture`, `PlanarCut`, `Niagara`. Epic marks
  `PCGGeometryScriptInterop`, `GeometryCollectionPlugin`, `Fracture` and `PlanarCut` as beta.
- Windows (Win64) only. Other platforms have not been built.
- Dynamic Mesh functionality additionally uses Unreal's Geometry Framework, Geometry Core and Modeling modules
  through the module dependencies declared in `Source/`.

### Module layout and removing the authoring modules

The plugin keeps its authoring pieces (the actors and components you place in a level, and the nodes that read
them) in two runtime modules of their own, so a project that only wants the PCG elements can drop them:

| Module | Contents |
|---|---|
| `PCGKitchenModifiers` | `UPCGUtilsComponentModifier`, `FPCGUtilsModifierStack`, `IPCGUtilsModifierStackOwner`, the Array and Mirror modifiers, and the nodes Modifier \| Array, Modifier \| Mirror and Modifier \| Stack. Depends on `PCGKitchenDynMesh` (and so on `PCGKitchen` and `PCGKitchenCore`): a modifier can target a DynMesh, and the Modifier nodes are DynMesh process nodes that also take points and splines. Removing this module removes those three nodes. |
| `PCGKitchenComponents` | `APCGActorBase`; `UPCGSplineComponent`, `UPCGShapeSplineComponent`, `UPCGChildSplineComponent`, `UPCGMarkerComponent`, `UPCGVolumeComponent`, `UPCGPathProviderComponent` and its subclasses `UShapePathComponent` (with its shape generators) and `UImagePathComponent`; `UStaticMeshBrushComponent`, `UStaticMeshBrushCombinerComponent`, `AStaticMeshBrushActor`, `ADynMeshBrushActor`, `IDynMeshBrush`; `UPCGUtilsComponentHelpers`; the nodes Get PCG Path Data, Get PCG Point Data, Get Marker Data, Get PCG Volume Data, Get PCG Spline Data, Get Shape Path Data and Get Static Mesh Brush Data. Depends on `PCGKitchenCore`, `PCGKitchen` (for the provider interfaces and shared data the components implement), `PCGKitchenDynMesh` (brush cache), `PCGKitchenModifiers` and `PCGKitchenTextures` (Image Path tracing). |

The dependency only runs one way: `PCGKitchenModifiers` builds on `PCGKitchenDynMesh`, never the reverse. `PCGKitchen`, `PCGKitchenCore`, `PCGKitchenDynMesh`, `PCGKitchenPainter`,
`PCGKitchenSelectors`, `PCGKitchenVoxel`, `PCGKitchenFracture`, `PCGKitchenTextures`, `PCGKitchenTexturesShaders`,
`PCGKitchenDataCache` and `PCGKitchenNiagara` never depend on the authoring modules. Edit-triggered regeneration in
`PCGKitchen` reaches `APCGActorBase` through hooks `PCGKitchenComponents` registers at startup
(`FPCGUtilsAutoRegen::SetManagedActorHooks`). In `PCGKitchenEditor`, everything that names an authoring type lives
in `Source/PCGKitchenEditor/Private/ComponentsEditor/`, reached through `FPCGUtilsComponentsEditor::Register()` and
`::Unregister()`. The automation test `PCGUtils.Modules.AuthoringBoundary` fails if either rule is broken, and
`PCGUtils.Modules.AuthoringRedirects` checks the Core Redirects from the types' old modules
(`Config/DefaultPCGKitchen.ini`).

To remove the authoring modules:

1. Delete `Source/PCGKitchenEditor/Private/ComponentsEditor/`.
2. In `Source/PCGKitchenEditor/Private/PCGUtilsEditor.cpp`, delete `#include "ComponentsEditor/PCGUtilsComponentsEditor.h"`,
   the `FPCGUtilsComponentsEditor::Register();` line in `StartupModule` and the
   `FPCGUtilsComponentsEditor::Unregister();` line in `ShutdownModule`.
3. In `Source/PCGKitchenEditor/PCGKitchenEditor.Build.cs`, delete the two lines that add `PCGKitchenComponents` and
   `PCGKitchenModifiers`.
4. In `PCGKitchen.uplugin`, delete the `PCGKitchenComponents` and `PCGKitchenModifiers` module entries.
5. Delete `Source/PCGKitchenComponents/` and `Source/PCGKitchenModifiers/`.
6. The redirect lines in `Config/DefaultPCGKitchen.ini` can stay; a redirect to a missing type is ignored.
7. Only if you also build the separate `PCGUtilsTests` plugin (see Examples and documentation): remove its
   `PCGKitchenComponentsTests` module, and delete
   `Source/PCGKitchenEditorTests/Private/Tests/PCGUtilsAuthoringBoundaryTests.cpp` from it.

Anything saved that uses these types loads without them: levels lose the actors and components, Blueprints that
derive from them stop compiling, and PCG graphs, subgraphs and templates that contain one of the Get nodes above
load with that node missing. None of the plugin's own `Content/` assets use the moved Get nodes, actors or
components (checked by searching their package name tables), so the bundled graphs are unaffected; a project's
own content has to be checked separately. Other code that uses these types (a project module deriving from
`APCGActorBase`, for example) must drop them or keep the modules.

**PCGExtendedToolkit is not required.** No module links against
[PCG Extended Toolkit](https://github.com/PCGEx/PCGExtendedToolkit) and no bundled asset uses it. The point and
cluster workflows described above are designed to work with it when you have it.

---

## Examples and documentation

The plugin ships reusable subgraphs and graph templates in `Content/PCG/` (bake hooks, path and marker override
graphs, a DynMesh debug view), and debug materials and voxel meshes in `Content/Assets/`. Sample levels are in the
separate example project.

`FPCGUtilsNoiseFactorySettings`, made to be used as a graph parameter, describes one noise with every
setting in a single struct. The plugin only stores the values. The example project's `MakeNoise` and `MakeNoises` graphs
(`Content/PCG/PCGExInterops`) turn them into PCGEx noises, so they need PCGEx; the plugin does not.

Deeper written documentation lives in `Docs/`:

| Document | Covers |
|---|---|
| `Docs/PCGUtilsDynMesh.md` | The process contract, selection domains, topology results, Boolean, PolyGroups, coordinate spaces |
| `Docs/PCGUtilsPainter.md` | Painter architecture, the canonical target model, Static Mesh painting and LOD transfer |
| `Docs/PCGUtilsFracture.md` | The full fracture pipeline, node reference, cluster interop and troubleshooting |
| `Docs/GeometryCollectionAndDynMesh.md` | Using Geometry Collections and DynMeshes together: conversions and what survives them, how the Selector families bridge, AND / OR / NOT in each, and what is planned |
| `Docs/PCGUtilsVoxel.md` | The voxel contract, chunks, and the Voxel nodes |
| `Docs/PCGUtilsSelectors.md` | Point selectors (`Selector \| In Bounds`), each domain's conversion to points, the per-domain wrappers, and how to add a selector or a domain |
| `Docs/PCGUtilsDynMesh/PrimitiveBuilder.md` | Builder fitting, padding and alignment; `Builder \| Star` and `Builder \| Static Mesh` |
| `Docs/PCGUtilsDynMesh/OffsetSurface.md` | `DynMesh \| Offset Surface`: growing or shrinking a mesh along its faces, per-direction flags |
| `Docs/PCGUtilsDynMesh/Displace.md` | `DynMesh \| Displace`: texture displacement, triplanar mapping, the per-vertex scale modifier |
| `Docs/PCGUtilsNiagara.md` | `Niagara \| Write User Parameters`: writing attribute values and arrays to Niagara components |
| `Docs/PCGUtils/CaptureRestorePointProperties.md` | Capture / Restore point properties, several per node |
| `Docs/PCGUtils/PathOffset.md` | `Path \| Offset`: Clipper2 offsets of closed paths, parallel paths and outlines of open ones, attribute inheritance |
| `Docs/PCGUtilsDynMesh/ExtrudeAlongPath.md` | `DynMesh \| Extrude Along Path`: profile and mesh sweeps, mitred corners, the side convention |
| `Docs/PCGUtils/BitPackAttributes.md` | Packing small attributes into one value for Per Instance Custom Data; the Step node's Multi Step |
| `Docs/PCGUtils/MiscMathNodes.md` | Small attribute maths nodes: Smooth Step, Step, Multi Step, Dominant Axis |
| `Docs/PCGUtils/AssignStaticMeshes.md` | `Param \| Assign Static Meshes`: assigning baked meshes to existing Static Mesh Components by label, clearing, regeneration safety |
| `Docs/Actor Bake Save Parameters.md` | `Param \| Write Save Parameters`: actor or node Bake Settings, Local / Global folder, derived names, labels, replacing the BakeMesh reference subgraphs |

Full node and API reference documentation is planned for a dedicated documentation site; this README is an
overview of what the plugin is and how its pieces fit together.

---

### Tests

The plugin ships without its test suite. The unit and integration tests live in a separate plugin,
[PCGUtilsTests](https://github.com/mharris382/PCGUtilsTests), with one test module per PCGKitchen module
(`PCGKitchenDynMeshTests` for `PCGKitchenDynMesh`, and so on). Put it beside PCGKitchen in a project's `Plugins`
folder to build and run them. Where a doc in `Docs/` names a file under `Private/Tests/`, that file is now
in the matching test module of that plugin.

## License, acknowledgements and support

PCGKitchen is released under the **MIT License** — see [LICENSE.md](LICENSE.md).

The Selector, Builder and Painter families follow the factory architecture pioneered by
[PCGExtendedToolkit](https://github.com/PCGEx/PCGExtendedToolkit) (Timothé Lapetite and contributors, MIT), and
the Builder fitting/justification maths and its inline enum icons are adapted from it with permission. There is
no runtime or compile-time dependency between the two plugins in either direction.

Dynamic Mesh processing is built on Epic's Geometry Script and `PCGGeometryScriptInterop`; the fracture module
builds on the Chaos Fracture and PlanarCut stack.

Issues and feature requests: <https://github.com/mharris382/PCGUtils/issues>
