# PCGUtilsFracture

Uses Unreal's Geometry Collection / Fracture stack as a **transient procedural modelling backend inside PCG**.

This is not a runtime Chaos destruction feature. Geometry Collections expose robust solid-mesh decomposition
that is genuinely hard to reproduce with Dynamic Mesh boolean/topology work; PCG is already good at producing
the spatial inputs that drive it. The module joins them, and nothing it creates ever becomes an asset, actor,
component or package.

```
Source DynMesh
      |
      v
DynMesh To GC ------------------------+
                                      |   Voronoi site points
                                      |          |
                                      |   Voronoi Fracture
                                      v          v
                              Fracture GC
                                      |
                              Fractured GC
                                      |
             +------------------------+------------------------+
             |                                                 |
      GC Bones To Points                                       |
             |                                                 |
      PCG / PCGEx filters                                      |
             |                                                 |
    Select Bones From Points --------> Prune GC <--------------+
                                          |
                                    GC To DynMesh
                                          |
                                    Result DynMesh
```

---

## Nodes

The palette is split under `PCGUtils | GC` into `Selection`, `Fracture`, `Edit`, `Conversion`, and `Dataflow`
subcategories. Titles retain the `GC | ` search prefix, so searching `GC` returns the whole module and
`GC Select` returns only bone-selection elements.

| Node | In | Out |
|---|---|---|
| **GC \| From Asset** | *(none)* - reads a Geometry Collection asset | `GC` |
| **GC \| Save Asset** | `GC` | `AssetPath` - Attribute Set containing the saved asset reference |
| **GC \| Get GC Data** | *(none)* - reads placed GC Components | `GC` (one per component) |
| **GC \| From DynMesh** (compact) | `DynMesh` | `GC` |
| **GC \| Fracture** | `GC`, `Fracture`, `Selection` (optional) | `GC`, `Result` (opt-in) |
| **Fracture \| Uniform Voronoi** | *(none)* | `Fracture` |
| **Fracture \| Voronoi From Points** | `Sites` (points) | `Fracture` |
| **Fracture \| Planar** | `Planes` (points, optional outside Bounds Relative mode) | `Fracture` |
| **Fracture \| Slice** | *(none)* | `Fracture` |
| **Fracture \| Brick** | *(none)* | `Fracture` |
| **Fracture \| Mesh** | `DynMesh`, `Points` (Static Mesh attribute) - either or both | `Fracture` |
| **GC \| Bones To Points** | `GC` | `Points`, `Edges` (cluster mode) |
| **GC \| Transform Bones** | `GC`, `Points`, `Selection` (optional) | `GC` |
| **GC \| Project Bones** | `GC`, `Target` (DynMesh, optional), `Selection` (optional) | `GC` |
| **GC \| Select \| Bones From Points** | `Points` | `Selection` |
| **GC \| Separate Selection** | `GC`, `Selection` | `Selected`, `Unselected` |
| **GC \| Prune** | `GC`, `Selection` | `GC` |
| **GC \| To DynMesh** (compact) | `GC` | `DynMesh` (one, or one per piece) |

Plus the selector family, which builds a `Selection` without ever touching the collection itself:

| Node | In | Out |
|---|---|---|
| **GC \| Select \| Pieces / Clusters / All Bones / No Bones / Root Bones / Bones At Level** | *(none)* | `Selection` |
| **GC \| Select \| Parent / Children / Siblings / Ancestors / Descendants** | `Selection` | `Selection` |
| **GC \| Select \| To Pieces / To Clusters / To Level / Same Level / Invert** | `Selection` | `Selection` |
| **GC \| Select \| Contact** | `Selection` | `Selection` |
| **GC \| Select \| AND / OR / XOR / Subtract** | `A`, `B` | `Selection` |
| **GC \| Select \| By Mesh Predicate (Any / All)** | `Selector` (DynMesh) | `Selection` |
| **GC \| Select \| With Exterior / With Interior** | *(none)* | `Selection` |
| **GC \| Select \| Random** | *(none)* | `Selection` |

`GC`, `Fracture` and `Selection` pins all use the fracture-domain colour `#2F7FA3`; the icon distinguishes the
type. A blue selection icon is a Geometry Collection bone selection, a purple one a DynMesh element selection.

---

## Selecting bones

A selection is a set of bones, and it is built rather than configured. Every graph starts with a **base
selector** that answers "which bones", then moves that answer around with **decorators**:

```
Select Pieces  ──>  Select Contact  ──>  Prune GC
                         (grows the selection to touching pieces)

Select Pieces  ──>  Select Parent (All Children)  ──>  Select Children
    the pieces         the clusters they fill completely      back down again
```

The `Selector | ...` nodes (`Selector | In Bounds` and the like) put out a Selector that belongs to no domain. Drop
its wire on any `Selection` pin and `Selector | To GC` is inserted, whose output is a GC Selection
(`Docs/PCGUtilsSelectors.md`). They act as base selectors over pieces and select by points: the
To node's Conversion says what stands for a piece (the centre of its bounds, that centre with the bounds, the eight
corners of the bounds, or every vertex, with an Any / All / At Least Fraction rule), in the world. Invert gives the
other pieces, never clusters. `PCGUtilsGeometryCollectionElementPoints::BonesToPoints` is that conversion, public
for anything else that wants pieces as points. See `PCGUtilsSelectors.md`.

**Base selectors** take no input. Every GC selector also has **Invert Selection**; inversion happens in the
selector's meaningful candidate domain, so a piece-only predicate does not unexpectedly select structural
clusters. `Select Pieces` is the one to reach for: a *piece* is a rigid bone that owns
geometry, which is what renders, converts and prunes. `Select Clusters` gives the structural bones instead,
`Select Root Bones` the top of the tree, and `Select Bones At Level` everything at one depth. `Select All
Bones` includes clusters and roots, which is rarely what a spatial filter wants.

`With Exterior` and `With Interior` select pieces by face classification. **Match Any Face** keeps a piece when
at least one face has that surface class; **Match All Faces** requires every face to match. `Random` uses a
deterministic seed and selects either a percentage or an exact count from Pieces, Clusters, or All Bones.

**Decorators** take a selection and return another. Parent, Children, Siblings, Ancestors and Descendants walk
the tree; `Selection To Pieces` resolves anything down to the pieces that make up its shape; `Selection To
Level` lifts bones to their ancestor at a chosen depth; `Invert Selection` complements, optionally within the
pieces only. Each one **replaces** the selection, matching the Fracture Mode buttons they come from - tick
**Include Original** to grow instead.

`Select Parent` has the one setting worth knowing: **Any Child Selected** (the default, and what Fracture Mode
does) versus **All Children Selected**. The second is what turns a per-piece test into a per-cluster one - run
any selector over the pieces, then keep only the clusters it matched completely.

**Select Contact** grows a selection to the pieces that physically touch it, using the same precise proximity
as the cluster output. It is the expensive one: proximity is recomputed from the geometry each execution.
Raise **Iterations** to spread further rather than chaining several of these, since proximity is then computed
once for the whole walk.

**OR** has one multi-connection `Selection` pin and unions every selector attached to it. The other **GC
Selection Logic** modes keep two sides: AND keeps bones in both, XOR bones in exactly one, and Subtract removes
B from A - "the exposed pieces, except the ones I already damaged". Compact nodes show only `OR`, `AND`, `XOR`,
or `Subtract`; the longer `GC | Select | ...` labels exist only in the palette.

> Selections carry no collection of their own, so the same selector graph can be reused against any collection
> state. `Select Bones From Points` is the exception: it carries recorded bone indices and checks them against
> the collection's identity, which is what makes a stale selection an error rather than silent damage.

`GC | Separate Selection` resolves one selector once, expands selected clusters to their pieces, and outputs two
independent collections: the selected piece branches and their complement. Use it when both halves must continue
through the graph; use `GC | Prune` when only one side is needed.

`GC | Fracture` can expose an opt-in **Result** selector containing every bone created by its operation sequence
(**Output Result Selector**, in the **Settings > Selection Outputs** group). The pin is hidden while disabled. Result membership is stored by stable Bone ID and tied to the output GC lineage,
so it survives later bone reindexing without matching an unrelated collection.

---

## Building the V1 prototype graph

### 1. Source geometry

Any closed solid: a cube, stone block, rock, or thick wall. `Create Primitive` (Box) works fine. The mesh only
needs to be a watertight solid — the fracture backend cuts volume, not surfaces.

### 2. `DynMesh To GC`

Connect the DynMesh. Defaults are correct:

- **Merge Inputs Into One Collection** (on) puts every input DynMesh in one collection as its own bone.
- **Split Islands** (off) — only needed when a single mesh contains separate shells. If you already have
  separate DynMeshes, feed them separately instead; that is cheaper and more predictable.

The node always adds a cluster root above the geometry, so the geometry bones are always prunable.

### 3. Choose a fracture operation

Two nodes produce a `Fracture` operation. Both feed the same `Fracture GC` executor.

**`Fracture | Uniform Voronoi`** — start here. The direct equivalent of Fracture Mode's Uniform button: set
**Min/Max Voronoi Sites** and it scatters its own sites through the bounds of whatever it is fracturing. No
point input, no coordinate space to get wrong. Setting Min and Max to the same value asks for an exact piece
count.

| Setting | Notes |
|---|---|
| **Min / Max Voronoi Sites** | Count is chosen at random in this range. Set both equal for an exact count. |
| **Group Fracture** | On: one pattern spanning all targeted bones. Off: each bone fractured independently, with its own sites and seed. |
| **Random Seed** | Drives site placement, the count within the range, and Chance To Fracture. |
| **Chance To Fracture** | 1.0 fractures every targeted bone. |
| **Grout** | Gap between pieces. Start at 0. |
| **Split Islands** | On by default; splits a piece the cut left disconnected. |
| **Add Surface Noise** | Off by default. See the warning below before turning it on. |

**`Fracture | Voronoi From Points`** — when you want to *place* the cells rather than have them scattered for
you: one piece per point, so the fracture pattern follows a PCG/PCGEx scatter, a density field, or any filtered
point set. This is the Houdini-style primitive, and it is what makes fracture composable with the rest of PCG.
It takes everything above except Min/Max Sites and Group Fracture, plus:

| Setting | Notes |
|---|---|
| **Sites Are World Space** | On by default — PCG points are world-space, the collection is mesh-local. |

Scatter **30–100 points** through the volume of the mesh; `Create Points Grid` clipped to the mesh bounds, or
any PCG/PCGEx scatter, works. Sites outside the geometry contribute no cell, and the node says so if too few
land on the mesh.

**`Fracture | Mesh`** — cut with an arbitrary closed mesh, Fracture Mode's Mesh tool. Connect the cutter as
DynMesh data, as points carrying a Static Mesh attribute (one instance per point, at the point's transform — the
output of a Static Mesh Spawner works), or both. Everything connected is combined into one cutter and, with
**Self Union Input** on (the default), self-unioned so that overlapping inputs act as one volume instead of
leaving slivers along their internal faces.

| Setting | Notes |
|---|---|
| **Self Union Input** | On by default. Turn off only for inputs you know are disjoint, or open surfaces self-union would discard. |
| **Mesh Attribute** | The soft object path attribute on `Points` naming each point's Static Mesh. Defaults to `Mesh`. |
| **Convert Points To Local Space** | On by default. DynMesh cutters are never converted — they already share the collection's space. |
| **Cut Distribution** | Single Cut uses the cutter where it is. Uniform Random and Grid scatter copies of it through the target's bounds, positioning the cutter's own origin, as Fracture Mode positions a static mesh's pivot. |

There is no Grout or noise: the engine's mesh cutter supports neither, and Fracture Mode hides both for this
tool. Static meshes are read from their source mesh description in the editor; at runtime they are read from
render data, which needs **Allow CPU Access** on the asset.

### 4. Wire it up

> **Add Surface Noise is expensive, and not for the reason you would guess.** Unreal's fracture entry point has
> no way to disable noise — PlanarCut decides between its cheap and expensive meshing paths on whether a noise
> struct was supplied at all, not on the amplitude — so enabling noise also subdivides every cut face down to
> **Surface Resolution**, a target edge length in centimetres. On a 100cm object at the engine's 1cm default
> that is the difference between ~1,000 and ~550,000 triangles. With noise off, this module passes a
> no-subdivision spacing and the cuts stay planar and cheap. If you do want noise, start with a Surface
> Resolution around a tenth of the object's size and work down.

This node produces a `Fracture` *operation*; it does not fracture anything by itself.

### 5. `Fracture GC`

`GC` from step 2, `Fracture` from step 3. Leave `Selection` unconnected — everything is targeted and the
backend narrows to leaves.

With `Uniform Voronoi Fracture` the minimum working graph is just three nodes: a DynMesh source,
`DynMesh To GC`, and `Fracture GC`.

The log line reports before/after bone counts. Expect roughly one bone per site that landed inside the mesh.

> **Keep Hidden Source Geometry** (advanced, off) is worth knowing about even though you will rarely change it.
> Unreal's cutters do not delete the shape they replaced — they mark every one of its faces invisible and leave
> it on the bone that was cut, which is now a cluster. Nothing downstream can use it: `GC To DynMesh`,
> `GC Bones To Points` and every selector read *pieces* (rigid bones with geometry) and skip clusters. Left in
> place it would simply be carried along, and a second fracture level would stack another hidden copy on top,
> so this node discards it by default. Turn the setting on only if you specifically need the pre-fracture
> surface still present in the collection.

### 6. `GC Bones To Points`

Fractured `GC` in. One point per fracture piece, at the piece's centre, carrying the piece's bounds and
orientation, plus:

Every attribute has its own toggle and its own name field in the details panel, so what this node can produce
is visible without running the graph. They sit in three groups inside the **Settings** header: **Output**
(hierarchy and size, plus the identity names under its advanced fold), **Surface**, and **Cluster**. Only
identity is written unconditionally - it is the contract with `Select Bones From Points`, which cannot resolve
a selection without it:

```
always:   GC_BoneIndex  GC_SourceId  GC_SourceRevision  GC_SourceStateId
opt-in:   GC_ParentIndex  GC_HierarchyLevel  GC_GeometryIndex  GC_BoundsVolume
opt-in:   GC_IsExterior  GC_ExposureRatio
          GC_ExteriorArea  GC_InteriorArea
          GC_ExteriorFaceCount  GC_InteriorFaceCount
```

Names shown are defaults; rename any of them in the details panel to avoid a collision. Leaving every surface
toggle off skips the per-face pass entirely.

The surface attributes split each piece's faces into surface it inherited from the source mesh and surface a
fracture cut created. The collection tracks this per face, so it is exact rather than inferred.

| Attribute | Meaning |
|---|---|
| `GC_IsExterior` | the piece has at least one original-surface face |
| `GC_ExteriorArea` / `GC_InteriorArea` | surface area of each set, in collection space |
| `GC_ExteriorFaceCount` / `GC_InteriorFaceCount` | face counts of each set |
| `GC_ExposureRatio` | `ExteriorArea / TotalArea`, in [0,1] |

**Prefer `GC_ExposureRatio` for choosing pieces.** It is scale-invariant, so a threshold that works on one mesh
works on the next: 0 is fully buried, a value near 1 is a piece the fracture barely touched, and the middle is
a chunk with real exposure. An absolute `GC_ExteriorArea` threshold has to be retuned per mesh size.

Before any fracture every face came from the source mesh, so every bone reads as fully exterior; the breakdown
only becomes interesting after the first cut.

`Output To World Space` is on by default so the points compare correctly against world-space PCG geometry.

> `GC_BoundsVolume` is bounding-box volume, not true mesh volume. The collection's real `Volume` attribute
> requires convex-hull generation, which is far too heavy for a points node.

The conversion itself lives in `PCGUtilsGeometryCollectionBonePoints`, not in this node: the placement rules
and the attribute set are shared so that anything reasoning about bones as points produces *the same* points.
That is what lets a filter written against this node's output mean the same thing when a bone is tested
without ever being emitted - see `GC | Select | By Filter` below.

### 6c. `GC | Select | By Filter` (sibling plugin)

`PCGUtilsPCGExInterop` ships one node that collapses the whole round trip below into a single wire:
`GC | Select | By Filter` takes PCGEx point filters in and hands back a `Selection`. It runs the same
bone-to-points conversion internally, tests each bone against the filter stack, and discards the points - the
collection is never converted and no bone index ever leaves the node.

Use it when the filtering is all this module needs from PCG. Keep the explicit three-node flow when the points
themselves are wanted downstream - to spawn something at each piece, to feed PCGEx cluster nodes, or to pass
through anything that is not a filter.

Enable on that node whichever `GC_` attributes the filters read; point properties (`$Position`, `$Bounds`,
`$Rotation`, `$Scale`, `$Density`, `$Color`) are always available. It lives in the sibling plugin because it
needs a PCGEx dependency, and `PCGUtilsFracture` must not have one.

### 6b. Random damage, safely

The surface attributes exist to make this workflow correct. Pruning a *buried* piece is doubly wrong: nothing
visible changes, and interior faces nobody will ever see are left behind. So filter them out first:

```
GC Bones To Points                         (tick Is Exterior + Exposure Ratio)
  -> filter GC_IsExterior == true          (exclude buried pieces)
  -> filter GC_ExposureRatio > ~0.15       (exclude pieces that merely graze the surface)
  -> random subset of N points
  -> Select Bones From Points
  -> Prune GC
```

The middle filter is what separates believable damage from a piece vanishing with almost no visual effect. On a
4x4x4 fracture of a cube, 56 of 64 pieces are exterior and 8 are buried, so a naive random pick has a ~12%
chance of doing nothing at all.

### 7. Filter the points

Ordinary PCG/PCGEx. This is the whole point of the design — no GC-specific filtering node exists or is needed.
Bounds overlap against a volume, distance from a point, `Difference`, an attribute filter on
`GC_BoundsVolume`, or any PCGEx filter. To carve a localised cavity, select the pieces near a chosen location.

### 8. `Select Bones From Points`

Filtered points in. Duplicate, negative and out-of-range indices are dropped with a warning.

**Points must come from the same collection state being selected against.** If you fracture again between
steps 6 and 8, the indices become meaningless and the node fails with an error naming both revisions rather
than silently selecting the wrong pieces. Re-run `GC Bones To Points` on the collection you actually intend to
select on.

### 9. `Prune GC`

If its Selection resolves successfully but contains no bones, Prune is a silent no-op and passes the original
GC state through unchanged. This keeps optional/conditional pruning chains composable.

Fractured `GC` plus the `Selection`. The selected bones and their children are genuinely removed —
this is not a visibility flag or a conversion-time filter.

Root bones are never deleted (Epic's `DeleteBranch` refuses). If the node warns that it removed nothing from a
non-empty selection, you selected only root/cluster bones; select the geometry-bearing children instead.

### 10. `GC To DynMesh`

Pruned `GC` in. Defaults are what you want:

- **Set Polygroup Per Bone** writes each source bone index into the named PolyGroup layer `GC_Bone`.
- **Tag Internal Faces** keeps the engine's `GeometryCollectionInternalFaces` layer.

**Output Mode**, the first setting in the panel, chooses how many meshes come out:

- **Combined** (default) appends every piece into one mesh. This is the round-trip form — one solid with a real
  cavity in it — and the `GC_Bone` layer is what keeps the individual pieces selectable inside it.
- **Per Piece** emits one DynMesh per fracture piece. Each output carries, on its data domain, the bone it came
  from plus the collection's identity (`GC_BoneIndex`, `GC_SourceId`, `GC_SourceRevision`, `GC_SourceStateId`),
  so a piece can still be traced back to the collection it was cut from (identity names are in the advanced
  fold of the **Settings > Output** group, which only shows in Per Piece mode). Opt-in attributes add
  `GC_GeometryIndex`, `GC_ParentIndex`, `GC_HierarchyLevel`, `GC_IsExterior` and `GC_ExposureRatio` — the
  surface values are measured the same way `GC Bones To Points` measures them, so the two nodes always agree
  about a given piece.

  **Space** applies to Per Piece only: `Collection` leaves each piece where it sits, `Piece Local` re-centres
  each on its own bone origin, which is what you want when the pieces are about to be placed somewhere else.

**Include Hidden Faces** (advanced, off) emits faces the collection marks hidden and keeps the
`GeometryCollectionVisibleFaces` layer so they can be told apart. Normally hidden faces are surface nothing is
meant to see, and leaving this off is right.

> Both modes read the same cached per-piece conversion, so a graph that converts, selects against the
> geometry, and converts again does the mesh work once rather than once per node.

### Expected result

An irregular cavity in the solid, with valid fracture-generated interior surfaces around it — the thing that
would otherwise take significantly more complex DynMesh boolean/topology work.

---

## Re-entering the DynMesh ecosystem

The two PolyGroup layers from step 10 are the payoff, and both are readable by the existing
**Select by PolyGroup** node via its **Group Layer Name** field:

| Layer | Selects |
|---|---|
| `GC_Bone` | one specific fracture piece, by its source bone index |
| `GeometryCollectionInternalFaces` | fracture-generated interior surfaces vs. original exterior ones |

So "assign a different material to the walls of the cavity I just carved" is a `Select by PolyGroup` +
`Set Material` away, with no fracture-specific node involved.

---

## Moving bones: the points round trip

`GC | Bones To Points` and `GC | Transform Bones` are the two halves of one round trip. Everything in between is
ordinary PCG:

```
GC -> GC | Bones To Points -> [ move / rotate / randomise / filter the points ] -> GC | Transform Bones -> GC
```

Four things are worth knowing before using it.

**Only the difference is applied.** A point does not sit at its bone's origin - it sits at the centre of the
piece's bounds, carrying the bone's rotation and scale. So the node never treats the incoming transform as the
bone's transform. It recomputes the transform that bone *would* emit right now and applies only the difference,
which is why a round trip that changes nothing moves nothing.

**Moving a cluster moves everything under it.** Bone transforms are stored relative to their parent, so writing
a cluster's transform carries its whole subtree rigidly, with every internal relationship preserved exactly. If
points name both a cluster and pieces inside it, **Nested Bone Handling** decides what that means: `Topmost`
(the default) lets the cluster's move carry the pieces, `Independent` gives every bone exactly the transform its
own point asked for, and `Error` refuses.

**Bones with no point are not touched.** Filtering the points *is* the selection mechanism. The optional
`Selection` pin narrows it further, for when it is easier to say which bones may move than to filter the points.

**Scale is off by default.** A non-uniform scale on a bone with rotated children produces shear, which a
transform cannot represent, so the result would quietly differ from what the points asked for. Safe on leaf
pieces; think before enabling it on a cluster.

Two points naming the same bone is a graph error by default, because the alternatives all silently discard one
of the two transforms; **Duplicate Bone Handling** offers `First`, `Last` and `Average` for when the duplicate
was deliberate.

The operation changes no geometry, so the output keeps the converted piece meshes the input had already built.

---

## Settling fragments without simulation

`GC | Project Bones` is the reason the transform layer exists. Fracture a wall, prune part of it, and the
remaining fragments keep the positions they held inside the intact solid - so they hang above the sand and grass
they should be lying on. Simulating that is slow, non-deterministic and awkward to author against; tracing each
fragment down onto whatever is below it gets most of the visual result for a fraction of the cost.

```
GC | Fracture -> GC | Prune -> GC | Project Bones -> GC | To DynMesh
```

**A unit rests on its first contact.** Each sample reports how far it could travel; the unit stops as soon as one
of them lands. That is what makes a slab rest on its leading corner instead of sinking until its trailing corner
touches. Travel is signed, so a fragment that starts *inside* the surface is pushed back out by its deepest
penetration rather than ignored - which is what **Start Offset** is for, since the trace has to begin behind the
sample for the contact to be found at all.

**Resolution is the performance dial.** It decides what counts as one rigid unit:

| Resolution | Traces | Result |
|---|---|---|
| `Selection` with a cluster selected | one set for the whole group | the group settles together, keeping its internal arrangement |
| `Selection` with nothing connected | one set per piece | every piece settles on its own |
| `Pieces` | one set per piece | descends through any selected cluster to its fragments |

Selecting a cluster is the cheap, visually-grouped answer for a wall section that should stay a wall section;
`Pieces` is the right answer for rubble, where fragments have no real dependence on one another.

**Accuracy decides how much of each shape is considered.** `Pivot` traces one point per unit and is right for
small rubble at high counts; `Bounds` traces the leading corners of each piece's oriented bounds and is the
default. `Bounds` is conservative by construction - a piece can float slightly where its bounds are much larger
than its geometry, but it never sinks into the surface. On flat ground the two agree; on a slope they do not,
which is exactly where it matters.

**What it traces against.** Connect a `Target` DynMesh and it is traced directly, with no physics scene involved
at all - which is also how the automated tests exercise the whole feature with no world. Leave `Target` empty and
it traces level collision instead, with the usual channel and complex-trace controls. The two differ in space:
a Target mesh shares the collection's own space (both are target-actor-local by PCG convention), while world
collision only exists in world space, so **Direction** is read in whichever of the two is being traced.

Nothing here resolves overlaps between fragments. Overlapping pieces are legal in a collection and harmless to
render; correcting them is a separate problem and would make the cheap paths not cheap.

---

## Transform space

The canonical space is **the source DynMesh's own local space**, entered at identity and never re-pivoted.
Nothing in the round trip recentres the mesh.

The only conversion is on incoming PCG spatial data, which PCG authors in world space — Voronoi sites and bone
points both handle this through the target actor transform, the same convention `PCGUtilsDynMesh` uses. This
is why the graph works at translated, rotated and scaled source transforms rather than only at identity.

---

## Collection identity

Every `GC` data carries `CollectionId` (the lineage), `Revision` (a counter for diagnostics) and `StateId`
(unique per exact state). Fracture and Prune both publish a new state, because both reindex bones.

`StateId` is the authoritative check. A bone index from one state applied to another does not fail on its own —
it silently addresses a different piece — so `Select Bones From Points` treats a mismatch as a graph error.
Leave **Validate Source Identity** on.

---

## Cluster output: expanding a selection to neighbouring pieces

Tick **Output Cluster** on `GC Bones To Points` and it also emits the bone adjacency graph - which fracture
pieces actually touch - on an `Edges` pin beside the points. Together the two pins satisfy the convention
PCGEx uses to recognise a cluster, so its entire cluster library becomes available on a fractured Geometry
Collection:

```
GC Bones To Points  (Output Cluster on)
  Points ──> PCGEx  Vtx
  Edges  ──> PCGEx  Edges
                 |
          Flood Fill / Pathfinding / Refinement / connectivity filters
                 |
          Select Bones From Points  ──>  Prune GC
```

"Expand my selection to adjacent pieces" is a flood fill seeded from the selected vertices - and PCGEx's
heuristics library drives *how* it spreads.

**The vertex id is the bone index.** PCGEx's reader maps vertex id to point index, so any unique id is legal;
using the bone index means the cluster's vertex id and `GC_BoneIndex` are the same number. A selection that has
been through PCGEx cluster nodes still resolves through `Select Bones From Points` with no conversion step and
no changes to that node.

Adjacency comes from the engine's *precise* proximity - touching vertices, or touching coplanar opposite-facing
triangles - which is exactly what fracture cuts produce.

### Edge weights

**Output Contact Area** and **Sharp Contact Width** measure how much surface each pair of pieces shares. Fed to
a PCGEx heuristic, that turns flood fill from "spread to neighbours" into "spread along strong joins first",
which is far closer to how damage really propagates; sharp-contact width separates a face-to-face join from a
corner touch. Both need convex hulls for every piece, so they are markedly slower than adjacency alone and are
off by default.

### No dependency in either direction

`PCGUtilsFracture` does not link against PCGExtendedToolkit. The entire cluster contract is two int64
attributes and three tags, so it is reproduced in `PCGUtilsClusterInterop` (PCGUtilsCore, `Data/PCGUtilsClusterInterop.h`, shared with Voxel | Build Nav Grid since 2026-11-16) rather than depended upon:

| | Vtx (Points pin) | Edges pin |
|---|---|---|
| tags | `PCGEx/Vtx`, `PCGEx/Cluster:<id>` | `PCGEx/Edges`, `PCGEx/Cluster:<same id>` |
| attribute | `PCGEx/VData` = `(BoneIndex << 32) \| Degree` | `PCGEx/EData` = `(BoneA << 32) \| BoneB` |

Both halves are **ordinary point data on ordinary Point pins**. What makes them a cluster is the tags and
attributes, not the data class - so the vertices remain usable by every other point node in the graph, and can
be filtered, sampled or transformed like any other points before being handed to PCGEx. PCGEx declares its own
cluster pins the same way, inputs and outputs alike.

`PCGUtils.Fracture.Cluster.MatchesPCGExContract` decodes the output the way PCGEx's own reader does, so a
change on either side of the convention shows up as a test failure rather than as PCGEx quietly not seeing a
cluster. It also asserts the two halves stay plain point data.

---

## Troubleshooting Fracture GC

Unreal's fracture backend reports every failure the same way — a bare `INDEX_NONE` — so `Voronoi Fracture`
checks each condition itself, before calling it, and names the one that actually applies. If you see a generic
message, that is a bug worth reporting.

| Message | Cause | Fix |
|---|---|---|
| *needs at least 2 sites to define a cut* | One site. A Voronoi diagram of a single site has no dividing planes at all. | Scatter one point per piece you want, or use Fracture | Uniform Voronoi. |
| *the sites are in the wrong coordinate space* | The sites miss the geometry as interpreted, but would hit it under the other interpretation. | Toggle **Sites Are World Space**, as the message says. |
| *only N of M site(s) inside the geometry* | Sites genuinely miss the mesh in both spaces. Bounds for both are printed. | Scatter sites through the mesh's volume. |
| *missing the attribute(s) it requires* | A malformed collection reached the node. `DynMesh To GC` validates its own output, so this should be impossible from a normal graph. | Report it — it is a bug, not a setting. |
| *cut nothing … produced no new pieces* | Inputs were all valid but the cut still yielded nothing: sites clustered nearly on top of each other, or a Grout large enough to consume every piece. | Spread the sites out, or lower Grout. |

The minimum input that fractures anything is **two sites inside the geometry**.

---

## Known limitations

- **Noise cannot be cheap.** Surface displacement and surface tessellation are the same switch in the engine
  API, so noised cuts are always dense. See the warning in step 4.
- **Internal face UVs are unscaled.** `FInternalSurfaceMaterials::GlobalUVScale` defaults to 1 and the engine's
  own fracture entry point never calls `SetUVScaleFromCollection`. Same for us.
- **Internal material override is a post-pass.** `Fracture GC`'s `Override Internal Material` retags *every*
  face marked internal, including any produced by an earlier fracture in the same chain. The fracture backend
  exposes no internal-material parameter at all.
- **Fracture cannot be time-sliced.** A large Voronoi cut is one non-interruptible call and occupies a PCG
  worker for its whole duration. Correctness over parallelism for V1.
- **Three deep copies per fracture.** Ours, plus the two `FFractureEngineFracturing::VoronoiFracture` performs
  internally (`NewCopy<FGeometryCollection>` and the assign-back). Not avoidable without forking engine code.
- **`GC_Bone` values are post-prune indices.** Pruning reindexes bones, so the layer written by `GC To DynMesh`
  refers to the collection state it converted, not the pre-prune one.
- **`GC_GeometryIndex` is not stable across operations.** It indexes the collection's geometry group, which is
  compacted whenever hidden source geometry is discarded and renumbered whenever bones are pruned. Use it for
  cross-referencing within one collection state, never as an identity. `GC_BoneIndex` plus the source
  state id is the identity, and it is what `Select Bones From Points` checks.
- **Chained fracture drops an authored selection.** If a second `Fracture` operation runs on the same node
  after the first changed the bone count, the authored `Selection` no longer addresses the new collection, so
  the second operation targets everything and warns.

## Not in V1

Plane / Slice / Radial / Brick fracture, clustering tools, hierarchy editing beyond prune cleanup,
GC-specific distance/bounds/volume selectors, runtime Chaos simulation, Geometry Collection
assets/actors/components, and the cross-domain `PCGUtilsSelections` bridge.

Most of those are small: every `FFractureEngineFracturing` cutter has the same signature shape as Voronoi and
drops in as a new `Fracture` operation with no executor change, and `FCollectionTransformSelectionFacade`
already implements bounds/sphere/plane/volume/size selection for future selectors - which now slot in beside
the hierarchy decorators as ordinary base selectors over pieces, needing no hierarchy handling of their own.

The staged plan behind all of this is in `PCGUtilsFractureArchitectureInvestigation.md` at the project root.

## Experimental Dataflow processor

`GC | Dataflow Processor` hosts a Dataflow asset with named GC/point inputs, GC outputs, inline variables and
optional parameter-data overrides. Inputs pair N:N or broadcast N:1. Execution is editor-only and uncached;
every GC output starts a new lineage. See [the processor guide](PCGUtilsDataflowProcessor.md) for setup and limits.
