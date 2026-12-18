# PCGUtilsFracture

> Since 2026-12-13 the code is in two modules. `PCGUtilsGeometryCollection` holds the Geometry Collection data type,
> conversions, bone selections and bone edits. `PCGUtilsFracture` holds the nodes that cut (Voronoi, Planar, Mesh) and
> the Dataflow processor, and depends on the first. This page covers both; where it says `PCGUtilsFracture` for
> something other than cutting, the code is in `PCGUtilsGeometryCollection`. Saved graphs load through redirects.
>
> For how collections and meshes work together (conversions, Selector bridges, AND / OR / NOT across the two), see
> `GeometryCollectionAndDynMesh.md`.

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

The palette is split under `PCGKitchen | GC` into `Selection`, `Fracture`, `Edit`, `Conversion`, and `Dataflow`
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
| **Fracture \| Radial** | `Centers` (points, optional) | `Fracture` |
| **Fracture \| Planar** | `Planes` (points, optional outside Bounds Relative mode) | `Fracture` |
| **Fracture \| Slice** | *(none)* | `Fracture` |
| **Fracture \| Brick** | *(none)* | `Fracture` |
| **Fracture \| Mesh** | `DynMesh`, `Points` (Static Mesh attribute) - either or both | `Fracture` |
| **Fracture \| Path** | `Paths` (points in path order, or splines) | `Fracture`, `Cutter` (DynMesh) |
| **GC \| Bones To Points** | `GC` | `Points`, `Edges` (cluster mode) |
| **GC \| Pack** | `GC` | `Points`, each with its piece's mesh ([Pack and Unpack](PCGUtilsDynMesh/PackUnpack.md)) |
| **GC \| Seams To Paths** | `GC`, `Selection` (optional) | `Paths` (one point data per seam path) |
| **GC \| Seams To Cluster** | `GC`, `Selection` (optional) | `Points`, `Edges` (PCGEx cluster) |
| **GC \| Transform Bones** | `GC`, `Points` (From Points mode only), `Selection` (optional) | `GC` |
| **GC \| Apply Points By Bone** | `GC`, `Points`, `Selection` (optional) | `GC` (attributes, and bone transforms by default) |
| **GC \| Explode** | `GC`, `Selection` (optional) | `GC` |
| **GC \| Project Bones** | `GC`, `Target` (DynMesh, optional), `Selection` (optional) | `GC` |
| **GC \| Select \| Bones From Points** | `Points` | `Selection` |
| **GC \| Set Materials** | `GC`, `Selection` (optional) | `GC` |
| **GC \| Separate Selection** | `GC`, `Selection` | `Selected`, `Unselected` |
| **GC \| Prune** | `GC`, `Selection` | `GC` |
| **GC \| To DynMesh** (compact) | `GC` | `DynMesh` (one, or one per piece) |

Plus the selector family, which builds a `Selection` without ever touching the collection itself:

| Node | In | Out |
|---|---|---|
| **GC \| Select \| Pieces / Clusters / Root Bones / Bones At Level** | *(none)* | `Selection` |
| **GC \| Select \| Parent / Children / Siblings / Ancestors / Descendants** | `Selection` | `Selection` |
| **GC \| Select \| To Pieces / To Clusters / To Level / Same Level** | `Selection` | `Selection` |
| **GC \| Select \| Contact** | `Selection` | `Selection` |
| **GC \| Select \| AND / OR / NOT** (PCGUtilsSelectors) | `Selection` (multi; NOT exactly one) | `Selection` |
| **GC \| Select \| By Mesh Predicate (Any / All)** | `Selector` (DynMesh) | `Selection` |
| **GC \| Select \| With Exterior / With Interior** | *(none)* | `Selection` |
| **GC \| Select \| Random** | *(none)* | `Selection` |
| **GC \| Select \| By Size** | *(none)* | `Selection` |

In the palette the selectors that start a selection (By Size, Random, With Exterior / Interior, By Mesh Predicate,
Bones From Points, AND / OR / NOT) sit under `PCGKitchen > GC > Selection`. The ones about the cluster hierarchy
(Pieces, Clusters, Root Bones, Bones At Level, Parent, Children, Siblings, Ancestors, Descendants, To Pieces,
To Clusters, To Level, Same Level, Contact) sit one level down, under `Selection > Hierarchy`. All Bones, No Bones
and Invert are no longer offered there: use `Selector | All` / `Selector | None` (the older `GC | Selection | Constants | Always Pass` / `Always Fail` node is hidden since 2026-12-17) and
`GC | Select | NOT`. Nodes already placed keep working.

`GC`, `Fracture` and `Selection` pins all use the fracture-domain colour `#2F7FA3`; the icon distinguishes the
type. A blue selection icon is a Geometry Collection bone selection, a purple one a DynMesh element selection.

---

## Bone attributes (the Bones domain)

Added 2026-12-08. GC data carries PCG metadata in two domains:

- **`@Data`**: one value per collection.
- **`Bones`**: one entry per bone, entry key = bone index, root and clusters included. A bare attribute name
  (`Hardness`) means Bones; `@Bones.Hardness` says so explicitly.

Stock attribute nodes on Any pins read and write it and still output GC data, because they edit
`DuplicateData` (same collection state, copied metadata). Tested: Create Attribute, Attribute Math, Delete
Attributes, Sort Attributes. Copy Attributes and Attribute Noise go through the same path but are not tested
yet. A collection nobody annotated has an empty Bones schema, so existing graphs
behave exactly as before. The metadata is part of the data's CRC, so an edited duplicate is never served from
its input's cache.

**Carry across mutations.** Every mutating node publishes through the revision publisher, which rebuilds the
Bones domain for the new state:

| Bone in the output | Values |
|---|---|
| same bone id as a source bone | that bone's values |
| new (fracture piece, new cluster) | the values of its nearest ancestor that existed in the source |
| removed | dropped |

`@Data` is copied unchanged. Matching is by `PCGUtils_BoneId`, so reindexing by prune or fracture cannot shift
values. New lineages (From DynMesh, From Asset, Get GC Data) start with empty bone attributes. **GC | Dataflow
Processor** outputs are new lineages with new bone ids, so their bone attributes are dropped; the node warns
and names the attributes.

**Order guard.** Sort Attributes (and any other node that rebuilds entries in a new order) would silently give
each bone another bone's values, and a reorder leaves no trace in the metadata. So every published GC carries
`GC_BoneId` (Integer64, the folded bone id; the same name and value as Bones To Points' optional point
attribute) in its Bones domain. Every GC node that uses or carries bone values (Fracture, Prune, Separate,
Transform Bones, Project Bones, Bones To Points, Explode, Apply Points By Bone) checks it before running:

- entry count must equal bone count: `GC | Prune (GC input 0): the Bones domain has 11 entries but the
  collection has 10 bones ...`;
- each entry's guard must be that bone's id: `... Bones entry 0 holds GC_BoneId 123, which belongs to bone 9
  ... the Bones entries were reordered (for example by Sort Attributes) ...`.

Deleting the guard turns the order check off for that data; the next publish writes it again. GC | To DynMesh
and GC | Save Asset do not read bone values and do not check.

**Guard name.** The guard's name is chosen where a lineage starts: GC | From DynMesh, GC | From Asset, Get GC Data
and GC | Dataflow Processor each have **Bone Guard Attribute Name** (Advanced, default `GC_BoneId`, overridable).
The name is stored on the GC data (`GetBoneGuardAttributeName()`), carried by every revision and duplicate, and
part of the data's CRC; every node that writes, checks or carries the guard reads it from the data, never from a
constant. A user attribute that happens to be called `GC_BoneId` is just an attribute when the guard has another
name. A None or invalid name is an error on the starting node naming the setting. Coverage:
`PCGUtils.Fracture.BoneAttributes.GuardName`.

**Points round trip.** GC | Bones To Points copies every Bones attribute (except the guard) onto each bone's
point under the same name and type (**Copy Bone Attributes**, on by default; a name the node already writes is
skipped with a warning). **GC | Apply Points By Bone** writes point attributes back:

| Setting | Meaning |
|---|---|
| Bone Index Attribute Name | required Integer32 point attribute (`GC_BoneIndex`) |
| Apply Transforms | on by default: bones follow their points (position and rotation) |
| Points Are World Space | on by default; must match GC \| Bones To Points |
| Attribute Filter | `Existing Bone Attributes` (default: only names the bones already have), `All`, `Include`, `Exclude` |
| Attribute Names | the list for Include / Exclude |
| Validate Source Identity + Source Id / State Id / Revision names | the points must come from this exact state |

Since 2026-12-14 it also moves bones. **Apply Transforms** (on by default) moves each bone to where its point was
moved, position and rotation, through the same code as GC | Transform Bones in From Points mode with that node's
default options; **Points Are World Space** must match Bones To Points. So Bones To Points, any point node that moves
the points, Apply Points By Bone is a complete round trip. Points left where they were move nothing, and then (or with
Apply Transforms off) the output keeps the input's StateId. For scale, duplicate handling or a different pivot, turn
Apply Transforms off and use GC | Transform Bones. Errors name the failure: a missing or mistyped index
attribute, an out-of-range index (value, point and input index), two points naming one bone, stale points, a
type clash with an existing Bones attribute. Bones with no point keep their values.

**Other conversions (2026-12-16).** Every conversion from a GC keeps the bone and collection attributes; each has
**Copy Bone Attributes**, on by default, and a name the node itself writes is skipped with a warning:

| Node | Bones attributes | GC `@Data` attributes |
|---|---|---|
| GC \| Bones To Points | on each bone's point | on the points' `@Data` |
| GC \| Seams To Paths | on every point of the piece's paths, and on the path's `@Data` | on each path's `@Data` |
| GC \| Seams To Cluster | on each vertex and edge, from the piece it belongs to | on both data's `@Data` |
| GC \| To DynMesh, Per Piece | on that mesh's `@Data` | on that mesh's `@Data` |
| GC \| To DynMesh, Combined | not written: one mesh has no place for a value per bone | on the mesh's `@Data` |

A merged seam belongs to two pieces and takes the values of the first.

### Attributes a fracture writes (2026-12-16)

Every Fracture node has a **Bone Attributes** header. Each row is off by default and has its own name:

| Row | Type | On | Meaning |
|---|---|---|---|
| Has Exterior | Boolean | every operation | the piece has at least one face of the original surface |
| Operation Index | Integer32 | every operation | which operation on the GC \| Fracture node made the piece, from 0 |
| Is Grout | Boolean | Planar, Slice, Brick, Voronoi, Uniform, Radial, Path | the piece is grout |
| Inside Cutter | Boolean | Mesh, Path | the piece was inside the cutter |
| Site Index | Integer32 | Voronoi, Uniform | the site whose cell the piece came from; for Voronoi From Points, the point's place on the Sites pin |
| Site Seed | Integer32 | Voronoi, Uniform | a seed per site: the site point's own Seed, or one made from Random Seed |
| Distance To Site | Double | Voronoi, Uniform | cm from the middle of the piece's surface to its site |
| Center Index | Integer32 | Radial | the point's place on the Centers pin; 0 with no Centers |
| Ring, Wedge | Integer32 | Radial | the place in the pattern, from 0 at the centre and from 0 at Angle Offset |
| Distance To Center | Double | Radial | cm from the middle of the piece's surface to the centre, in the plane of the pattern |
| Radial Seed | Integer32 | Radial | a seed per centre, ring and wedge |
| Path Index | Integer32 | Path | the path's place on the Paths pin; the earliest when the piece is in several |
| Is Intersection | Boolean | Path | the piece lies in the cut of more than one path |

An operation writes its values on the pieces it makes and on nothing else. Two operations with different names give two
separate attributes; with the same name, the later one replaces the value on the pieces it makes. A bone no operation
wrote keeps what it carried in. Has Exterior is the exception: it is measured on every bone after the last operation,
because a later cut can bury part of a piece, and a cluster is true when any piece under it is.

**Where a value does not apply it is not written**, and the piece keeps the value of what it was cut from, or gets the
default (-1, or false). That is the case for the site and radial rows on grout, which is outside every cell, and for the
two path rows on what is left around the cut.

**Finding the site.** The engine does not report which site made a piece. A Voronoi cell is convex and the whole piece is
in it, so the middle of the piece's surface is too, and the nearest site is the right one, also after grout and island
splitting. With surface noise, a piece about as small as the noise amplitude can get a neighbour's site. The engine does
not report Uniform's random sites either, so `UPCGUniformVoronoiFractureFactoryData::DescribeCut` repeats its steps;
`PCGUtils.Fracture.Provenance.Uniform` checks every vertex against them and fails if the engine changes. With Group
Fracture off every bone has its own sites, so Site Index starts again in each.

**Crossing paths come out as one piece.** Fracture | Path joins its paths into one cutter, so channels that cross are one
connected bone: the whole network takes the earliest Path Index and is marked Is Intersection, not only the crossing. To
keep crossing paths apart, give each its own Fracture | Path operation on the GC | Fracture node; the later one then cuts
the earlier one's channel, and Operation Index or a name per operation tells them apart.

**In code.** `DescribeCut` says what is known before the cut (bounds, Voronoi sites), and `ComputeBoneAttributes` fills
the wanted values after it. The executor does the rest, so an operation never touches PCG metadata.

A name that is None or invalid, that two rows of one node share, that has another type on an earlier operation or on
the incoming collection, or that is the guard's name is an error naming the attribute. That attribute is not written;
the fracture still runs.

### Grout is part of the bone

Apart from the attribute above, every bone carries whether it is grout, the way it carries exterior and interior faces.
Nothing has to be switched on: **GC | Select | Grout** selects it, and **Is Grout** on GC | Bones To Points and
GC | To DynMesh (Per Piece) writes it out. An operation with Grout sets it on the pieces it makes; an operation without
grout leaves pieces cut from grout as grout. For Fracture | Path, the channel is the grout; the piece a Filled loop cuts
out is not. Fracture | Mesh makes no grout. GC | Save Asset does not save the flag.

The engine does not say which piece is grout, but it writes it at a fixed place (first for planes and slices, last for
cells). So a cut with Grout runs with island splitting off, the grout is marked, and the islands are split afterwards
with the engine's own function (`PCGUtilsFractureGrout`). The pieces are those the engine gives; only
the order of islands that come from one piece can differ. `PCGUtils.Fracture.Grout.Labels` compares the two.

**Planar and Slice with Grout need Split Islands.** With it off the engine gives two pieces per bone, the grout and
everything else as one. The node warns.

**Inspect.** The Bones tab shows one column per Bones attribute (row cap unchanged), the Data tab
shows the `@Data` attributes with their values, and the Summary lists the names and types of both.

**Not supported.** `$`-properties on bones (`$Level`, `$Parent`...) are not registered: GC data has no property
accessors, so `$` selectors fail on it. Registering them would mean an `FPCGAttributeAccessorMethods` table for
the class through `RegisterMethods` in the module startup, with read-only accessors over the managed arrays.
Bones attributes are PCG metadata only: GC | Save Asset does not write them into the asset.

### Interior and exterior materials (2026-12-16)

**GC | Set Materials** has a tick and a material for the interior faces (made by cuts) and for the exterior faces (the
original surface). Each material is a constant or a path read from the GC's `@Data`. A side that is not ticked does not
change. With a Selection, only the selected bones and the pieces under them change.

- **The interior material also applies to later cuts.** The bones remember it, and every `GC | Fracture` after it gives
  it to the faces it cuts. One node before the first fracture is therefore enough. A later Set Materials replaces it. It
  wins over the engine's own choice (the bone's most common interior slot). The fracture's Override Internal Material
  still runs last and retags every interior face.
- **The exterior material replaces every slot of the outside.** Leave it off for a mesh with several materials.
- Materials already in the list stay there, and slot numbers do not change. A new material is added at the end.
- `GC | To DynMesh` and `GC | From DynMesh` carry it across a mesh (Keep Interior Material, on by default). Combined
  output with pieces that have different interior materials cannot: it warns, and Per Piece can.
- `GC | Save Asset` saves the faces' materials but not the remembered one.

Tests: `PCGUtils.Fracture.Materials.SetMaterials`, `PCGUtils.Fracture.Materials.RoundTrip`.

### Bone color and bone density (2026-12-16)

Every bone has a color (the engine's own bone color) and a density (1 unless something sets it), like a point. Cuts pass
both on to the new pieces. `GC | Bones To Points` and `GC | Pack` write them to the points' Color and Density.

`GC | To DynMesh` can blend them into the vertex colors: **Blend Bone Color** into all four channels (Multiply by
default), **Blend Bone Density** into one channel (Replace in alpha by default), in that order. In Per Piece mode they
can also be written to `@Data` as `GC_BoneColor` (Vector4) and `GC_BoneDensity` (Float). Density is not saved with an
asset. Test: `PCGUtils.Fracture.BonePaint.ToDynMesh`.

## Clustering

**GC | Cluster** (2026-12-15) is Fracture Mode's Cluster tool group as one node. **Operation** picks the tool, and
each one has its own palette entry: `GC | Auto Cluster`, `GC | Cluster`, `GC | Merge Clusters`,
`GC | Cluster Magnet`, `GC | Flatten`, `GC | Uncluster`, `GC | Move Up A Level`. Each calls the engine function
the Fracture Mode button calls (`FFractureEngineClustering`, `FGeometryCollectionClusteringUtility`) and applies
the same selection rules first. So the hierarchy is the one the editor would make.

Only the hierarchy changes. Every piece keeps its place in the world; child transforms are re-expressed under
their new parent. The result is a new state, so selections made before it must be re-evaluated (it adds and
removes bones).

| Operation | Selection | What it does |
|---|---|---|
| Auto Cluster | optional; empty = every piece | Groups the children of each target cluster by position (K-means). A selected piece stands for its parent cluster. |
| Cluster | required | Puts the selected bones under one new cluster. |
| Merge Clusters | required | Merges the selected clusters into one; a piece stands for its parent. |
| Cluster Magnet | required | Clusters each selected bone with its touching neighbours, out to **Magnet Iterations** rings. |
| Flatten | optional; empty = every root | Moves every piece under each selected cluster straight beneath it and removes the clusters in between. |
| Uncluster | required | Removes the selected clusters (a piece stands for its parent; the root is never removed). |
| Move Up A Level | required | Moves the selected bones to their grandparent; a bone whose ancestor is also selected is left to the ancestor. |

Auto Cluster's settings match Fracture Mode's:
- **Cluster Size Method**: By Number (Cluster Sites), By Fraction Of Input, By Size (Cluster Size, in cm) or By Grid
  (Grid, Drift Iterations).
- **Minimum Size**, **Enforce Cluster Connectivity**, **Enforce Site Parameters** and **Avoid Isolated**.
- **Prefer Convexity** and **Concavity Tolerance**, under Advanced.

Cluster Size defaults to 100 cm rather than Fracture Mode's 1, because the count is the collection's bounds volume
divided by a cube of that side. The result is deterministic: K-means here has no random start.

If an operation changes nothing, the node warns and passes the input through. Examples: a root picked for Cluster,
a cluster with a single child, or Flatten on a piece. If an operation that needs a Selection gets none, that is a
graph error and nothing is emitted.

## Exploding

**GC | Explode** pushes bones away from a centre like Fracture Mode's Explode slider, but changes the real
bone rest transforms and publishes a new state (the input is emitted mutated: same lineage, every Bones and
`@Data` value and every tag kept).

Each moving bone `i` gets `(Center_i - Center) x Amount_i x Axis Scale` added to its collection-space
translation. `Center_i` is computed as in Fracture Mode
(`FFractureEngineFracturing::GenerateExplodedViewAttribute`): a piece uses its bounds centre, an embedded bone
its parent's, a cluster the mean of its children's.

| Setting | Default | Meaning |
|---|---|---|
| Amount | Constant 0.5 (attribute `ExplodeAmount`) | shorthand: a constant, a Bones attribute (one value per bone, read from the moving bone) or `@Data.ExplodeAmount` |
| Axis Scale | (1, 1, 1) | per-axis multiplier |
| Explode Level | Pieces | `Pieces` (leaf pieces move, clusters stay), `All Levels` (every bone by its own offset, Fracture Mode's -1), `Level` (bones at Level move and carry their subtree, shallower bones stay) |
| Center | Bounds Center | `Bounds Center`, `Moving Bones Average` (Fracture Mode's choice), `Custom` |
| Selection (pin) | | a bone moves only if it or an ancestor is selected |

Amount 0 everywhere (or nothing selected) passes the input itself through: same object, same StateId.
Fracture Mode's slider is a display offset ("ExplodedVector", not saved) and clamps 0..1; this node accepts any
value, and a negative one pulls pieces in.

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

`Grout` selects the pieces a fracture marked as grout (see *Grout is part of the bone*). Invert Selection gives the
other pieces.

`By Numeric Attribute` and `By Bool Attribute` (one node, two palette entries) compare a Bones attribute of each piece
with a constant or with another attribute. **Operand A** is the attribute, **Comparison** the test, **Operand B** the
constant or attribute; numbers also have **Tolerance** for Nearly Equal. `@Data.Name` reads one value for the whole
collection. A missing attribute or the wrong type is an error naming the operand, the attribute and its type. Only pieces
are tested.

`By Size` selects pieces by how big they are. **Measure** is Bounds Size (the bounding box diagonal), Bounds
Volume, Bounds Area, Volume (enclosed by the piece's own faces) or Surface Area; for Surface Area, **Surface
Faces** chooses Exterior And Interior, Exterior only, or Interior only. **Mode** is Largest or Smallest, which
rank the pieces and keep **Count** of them, or At Least / At Most, which compare each piece against **Threshold**.
Ranking needs no retuning between meshes. To find grout, use `Grout` instead. Bounds measures use each piece's own box, so turning a piece does not change them. Equal pieces
are kept in bone order. Invert Selection gives the other pieces, never clusters.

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

**Compact, Random, and where they live (2026-12-11).** The decorators (`GC | Select | Parent / Children / Siblings /
Ancestors / Descendants / To Pieces / To Clusters / Same Level / To Level` and `GC | Select | Contact`) draw as
compact nodes titled with their name. Both have **Random** (a toggle plus Mode Count / Percent, Count, Percent,
Seed; the shared `FPCGUtilsRandomSubsetSettings` of PCGUtilsSelectors):

- Contact: each step adds only a random pick of the bones it reaches for the first time, and only those spread on
  the next step, so several Iterations creep outward unevenly. A bone the walk reaches back (the starting bone, two
  steps on) is still reported, as before.
- Hierarchy: of the bones in the result that were not in the input, a random pick is kept; bones already selected
  that the operation keeps stay.

Their classes moved from PCGUtilsFracture to PCGUtilsSelectors (`Public/GC/`), so they can use that module's shared
step settings; they are still GC-only nodes. `Config/DefaultPCGUtils.ini` redirects the classes and their three
enums, so saved graphs load unchanged. `PCGUtilsGeometryCollectionHelpers::GatherContactNeighbors` takes an
optional per-step filter for this. Test: `PCGUtils.Fracture.Selectors.RandomSteps`.

**GC | Select | AND / OR / NOT** (2026-12-09) are the GC member of the compound selector family in PCGUtilsSelectors
(`PCGUtilsSelectors.md`, "Compound selectors"): one multi-connection `Selection` pin; AND keeps bones every input
selects, OR bones any input selects, NOT (exactly one input) every other bone of the collection, clusters and root
included. Each input's own Invert applies first. Subtract, "the exposed pieces, except the ones I already damaged",
is `AND(A, NOT(B))`. Compact nodes show only `AND`, `OR` or `NOT`.

**Deprecated: GC | Select | Logic** (`UPCGGeometryCollectionSelectionLogicSettings`, this module): the older node with
OR on one pin and AND / XOR / Subtract on `A` and `B`. Hidden from the palette since 2026-12-09; saved nodes still
load and run exactly as before and are not upgraded automatically. XOR is `AND(OR(A, B), NOT(AND(A, B)))`.

> Selections carry no collection of their own, so the same selector graph can be reused against any collection
> state. `Select Bones From Points` is the exception: it carries recorded bone indices and checks them against
> the collection's identity, which is what makes a stale selection an error rather than silent damage.

`GC | Separate Selection` resolves one selector once, expands selected clusters to their pieces, and outputs two
independent collections: the selected piece branches and their complement. Use it when both halves must continue
through the graph; use `GC | Prune` when only one side is needed.

`GC | Fracture` can expose an opt-in **Result** selector containing every bone created by its operation sequence
(**Output Result Selector**, under the **Selections** header). The pin is hidden while disabled. Result membership is stored by stable Bone ID and tied to the output GC lineage,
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
  separate DynMeshes, feed them separately instead; that is cheaper and more predictable. Since 2026-12-10 it is
  one row: the checkbox on the row header is the toggle (`bSplitIslands`, an inline edit condition), and
  expanding the row shows what counts as connected (`FPCGUtilsGCSplitIslandsSettings`: Connect Islands By Vertex
  Overlap, Connect Vertices Threshold, Vertex To Surface Bridge Distance), so the collapsed row already shows
  whether the node splits. All four stay overridable with exactly their old pin labels (`bSplitIslands`,
  `bConnectIslandsByVertexOverlap`, `ConnectVerticesThreshold`, `VertexToSurfaceBridgeDistance`): PCG labels a
  struct member's override by its own property name, so saved override edges keep their pins and no pin rename
  is needed. Older saves keep their values: the old top-level properties are `_DEPRECATED` members (their saved
  tags still load into them), and for nodes saved before `FPCGUtilsCustomVersion::GCSplitIslandsToggle`
  `PostLoad` copies every non-default one into the struct (`MigrateDeprecatedSplitIslandsSettings`). The node's
  `Serialize` registers the PCGUtils custom version so newer saves skip this. Behaviour is unchanged. Tests:
  `PCGUtils.Fracture.AutoConvert.SplitIslandsRow` (row metadata and override labels) and
  `PCGUtils.Fracture.AutoConvert.SplitIslandsMigration`.

The node always adds a cluster root above the geometry, so the geometry bones are always prunable.

**Automatic conversion (2026-12-10).** Dropping a DynMesh wire on a GC pin inserts `GC | From DynMesh`; dropping a
Builder wire inserts `DynMesh | From Builder` and then `GC | From DynMesh`; dropping a GC wire on a pin that
takes DynMesh alone inserts `GC | To DynMesh`. The GC type info provides all three: the first two through the
PCGUtilsCore conversion registry (registered in `FPCGUtilsGeometryCollectionModule::RegisterConversions`), the third through
its own `SupportsConversionTo`. **Limit:** the engine never converts into a pin that accepts several types, and
most PCGUtils DynMesh processes take DynMesh, Selection and Builder on their main input, so a GC wire dropped on
one of those is still refused; insert `GC | To DynMesh` by hand there (`FPCGDataTypeRegistry::IsCompatible`, the
"composition" branch). Tests: `PCGUtils.Fracture.AutoConvert.*`.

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

**`Fracture | Radial`** — rings of wedges round a centre, like an impact: Fracture Mode's Radial tool. It lays out
Voronoi sites in Radial Steps rings of Angular Steps sites each (the engine's RadialScatterPoints v2, ported, so one
pattern matches the tool for the same seed) and cuts them as Voronoi From Points does. With nothing on **Centers**,
one pattern sits on the target's bounds centre plus **Center Offset**, in the plane normal to **Axis** (both in
the collection's space). Connect points to Centers to place patterns instead: each point adds one, centred on the
point and lying in its X/Y plane (the point's Z is the axis). All the patterns are cut together as one Voronoi
diagram, so where two overlap their wedges meet along the cell boundaries rather than cutting through each other.

| Setting | Notes |
|---|---|
| **Radius**, **Angular Steps**, **Radial Steps** | The outer ring's radius; wedges per ring; rings. |
| **Radial Step Exponent**, **Radial Min Step** | Ring spacing follows (ring + 1) ^ exponent; rings never closer than Min Step. |
| **Angle Offset**, **Angular Noise**, **Radial Noise** | Rotate the pattern; jitter each wedge (all rings alike) and each ring. |
| **Radial / Angular / Axial Variability** | Per-site jitter outwards, round the axis and along it. |
| **Convert To Local Space** (top of the panel, Space header) | On by default, like Sites Are World Space: center points are world space, the collection is mesh-local. |
| **Scale Radius By Point Scale** | Off by default; on multiplies each pattern's Radius by its point's largest scale component. |

**`Fracture | Mesh`** — cut with an arbitrary closed mesh, Fracture Mode's Mesh tool. Connect the cutter as
DynMesh data, as points carrying a Static Mesh attribute (one instance per point, at the point's transform — the
output of a Static Mesh Spawner works), or both. Everything connected is combined into one cutter and, with
**Self Union Input** on (the default), self-unioned so that overlapping inputs act as one volume instead of
leaving slivers along their internal faces.

| Setting | Notes |
|---|---|
| **Self Union Input** | On by default. Turn off only for inputs you know are disjoint, or open surfaces self-union would discard. |
| **Mesh Attribute** | The soft object path attribute on `Points` naming each point's Static Mesh. Defaults to `Mesh`. |
| **Convert To Local Space** (top of the panel, Space header) | On by default: Points are converted from world space into the collection's space. DynMesh cutters are never converted — they already share the collection's space. |
| **Cut Distribution** | Single Cut uses the cutter where it is. Uniform Random and Grid scatter copies of it through the target's bounds, positioning the cutter's own origin, as Fracture Mode positions a static mesh's pivot. |

There is no Grout or noise: the engine's mesh cutter supports neither, and Fracture Mode hides both for this
tool. Static meshes are read from their source mesh description in the editor; at runtime they are read from
render data, which needs **Allow CPU Access** on the asset.

**`Fracture | Path`** — cut along paths. The node builds a closed cutter along every path and cuts with it the way
`Fracture | Mesh` does: cracks, grooves, trenches and potholes drawn as paths. Connect point data whose points are in
path order, or splines. Every path adds to one cutter, so paths that cross make one cut.

| Setting | Notes |
|---|---|
| **Closed Path Mode** | Boundary (default) cuts a channel along a closed loop and leaves the material inside it as one piece. Filled cuts out everything the loop encloses, down to Depth. Open paths always cut a channel. |
| **Cross Section** | Rectangle, V or Round: the channel's shape seen along the path. Not used by a Filled loop. |
| **Width** | The channel's full width at the path, in cm. A constant, or a number attribute read from each path point (default name `CutWidth`) and blended between points. Must be more than 0. Not used by a Filled loop. |
| **Depth** | How far the cut goes below the path, in cm. A constant, or a point attribute (default `CutDepth`). Must be more than 0. To cut right through, give a depth larger than the material. |
| **Surface Offset** | How far the cutter rises above the path, with straight sides. A path lying exactly on a surface needs some, so the cutter's top is clear of the surface. Default 5. |
| **Cut Direction** | Path Down (default) cuts opposite each point's up axis, so a path laid on a surface cuts into it. Fixed uses one **Fixed Direction** for every path. |
| **Smooth Point Paths** | Off, a point path runs straight from point to point with mitred corners. On, it curves through the points. Splines always follow their curve. |
| **Curve Subdivisions** | Extra cross-sections inside each curved segment. |
| **Path Closed Attribute Name** | The optional `@Data` Boolean that marks a point path closed. Default `IsClosed`. |
| **Convert To Local Space** (top of the panel, Space header) | On by default: paths are world space, the collection is in its source mesh's space. |
| **Self Union Input** | On by default. Resolves crossing paths, and a path that overlaps itself on a tight bend, into one volume. |

The cut partitions; it does not remove. The material inside the cutter becomes its own pieces, so a shallow channel
gives two pieces (the channel and the rest) and a channel deeper than a slab gives three (the channel and both
sides). To leave a visible crack, select the channel pieces and prune them: the **Cutter** output is the cutter
as DynMesh data in the collection's space, for looking at and for picking the pieces inside it.

What it checks, each with its own message naming the path input (and the point, for a per-point value): a path with
too few points, a width or depth that is not more than 0, a spline with Width or Depth set to Attribute (a spline has
no points), a zero Fixed Direction, a Filled loop with no area or one that crosses itself seen along the cut
direction. One bad path stops the whole operation, so a pattern is never cut with part of itself missing.

Limits:

- A Filled loop is triangulated once, seen along the cut direction (the average of the points' up axes in Path Down
  mode). It must not cross itself in that view. Depth may vary per point; the floor uses the same triangles as the top.
- A Filled loop on a strongly curved surface is cut from a flat-topped outline, so raise Surface Offset to clear the surface.
- Corners are mitred up to a stretch of 4; a sharper corner thins out. A bend tighter than half the width makes the
  channel overlap itself, which Self Union Input resolves.
- Width and Depth are blended in a straight line between points. Zero is refused, so taper to a small value, not to 0.
- There is no noise and no profile curve yet; the three cross sections are built in.
- For a path that should follow an uneven surface, route it onto the mesh first so its points and their up axes lie on the surface.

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
always:   GC_BoneIndex  GC_DataId  GC_SourceId  GC_SourceRevision  GC_SourceStateId
opt-in:   GC_DataId on @Data (Output Data Id On Data Domain)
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

**Points must come from the collection they are applied to.** Each point carries `GC_DataId`, so points from
several GCs can be filtered and merged into one point data: each GC takes only its own points (see
[Collection identity](#collection-identity)). If you fracture or prune again between steps 6 and 8, the old
points match nothing on the new GC; they are ignored, with one warning giving the count. Re-run
`GC Bones To Points` on the collection you actually intend to select on.

Points with no `GC_DataId` (made before it existed, or with **Data Id Attribute** set to a name they lack) are
checked against `GC_SourceStateId` as before, and a mismatch is an error naming both revisions.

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

**Interior Faces** (Combined only, default `Keep`; added 2026-12-08) turns the touching pieces into one solid:

| Method | What it does | Correct when | Loses |
|---|---|---|---|
| `Keep` | nothing (the old behaviour) | always | nothing |
| `By Internal Flag` | deletes faces whose `GeometryCollectionInternalFaces` value is internal, splits T-junctions and welds the open seams (`Seam Weld Tolerance`, advanced, 0.001) | pieces sit where they were cut | only the internal faces; exterior faces keep PolyGroups, materials, UVs and colours untouched (attributes are welded along the merged seams) |
| `By Union` | DynMesh \| Self Union with its default options, with seams welded before and after | always, including moved, exploded or overlapping pieces | cut faces and any face with solid on both sides; faces along new seams are re-triangulated and inherit attributes from the face they were split from |
| `Auto` | tries the flag method and keeps it if the result is as closed as the pieces were, otherwise unions; logs which and why | always | as the method it picked |

The flag method warns precisely when it is not safe: no internal-face layer, no face flagged internal while
there are several pieces (a collection not cut by a fracture node, or one made from a mesh without that layer), or `N open edges remain after removing M internal faces` (a moved, exploded or
missing piece, or cuts triangulated differently). Per Piece output ignores the setting with a warning.

**Remove Bubbles** (off) then deletes closed shells lying entirely inside another closed shell: shell C goes when
another closed shell D has a larger enclosed volume, contains C's bounds, and every sampled vertex of C (up to 8)
has a winding number of magnitude at least 0.5 with respect to D. That removes enclosed voids (inward-facing
cavity surfaces, including a carved cavity) as well as enclosed solids. Open shells and closed shells outside
every other shell (separate exterior islands, one sitting in a torus hole) are always kept. Both live in
PCGUtilsDynMesh as shared functions (`PCGUtilsDynMeshShells::SelfUnion`, `WeldOpenSeams`,
`RemoveEnclosedShells`); nothing equivalent existed before.

### Expected result

An irregular cavity in the solid, with valid fracture-generated interior surfaces around it — the thing that
would otherwise take significantly more complex DynMesh boolean/topology work.

---

## Mesh nodes that run on a GC

`DynMesh | Smooth`, `DynMesh | Displace` and `DynMesh | Offset Surface` take a GC directly and output a GC: they run once per piece, keep the
bones and attributes, and can read their settings per bone. GC Selectors on their Selector pin choose the pieces.
See [Mesh nodes on Geometry Collections](PCGUtilsDynMesh/PieceInputs.md).

## Fracture seams as paths and clusters

A seam is where a piece's original surface meets a surface a cut made: the line you would see as a crack on the
outside of the object. `GC | Seams To Paths` and `GC | Seams To Cluster` find the same seams and differ only in what
they put out. An unfractured collection has no cut surfaces, so it gives nothing; these nodes never return a mesh's
own outline.

- **Seams To Paths** puts out one point data per run of seam that does not branch. Loops are marked closed with the
  `@Data` Boolean `IsClosed`. Points are in path order, face along the seam, and have the original surface's normal
  as their up axis. That is the orientation `Fracture | Path` reads in Path Down mode, so seam paths can drive a
  second cut into the surface along an existing crack, and any path sweep or spawner can follow them.
- **Seams To Cluster** puts out the seam points and the edges between them as a PCGEx cluster (plain point data with
  the PCGEx attributes and tags, as `GC | Bones To Points` does). Use it when junctions and connectivity matter.

`Selection` limits the output to the selected bones; a selected cluster stands for every piece beneath it.

| Setting | Notes |
|---|---|
| **Merge Coincident Seams** | Off (default): every piece keeps its own seams, so the seam between two touching pieces comes out twice, once per piece. On: seams of different pieces that coincide within **Merge Tolerance** are joined into one, owned by both. Pieces that have moved apart are not joined; this does not find the middle of a gap. |
| **Weld Tolerance** | Corners of one piece closer than this are one seam point. A piece stores a corner on a hard edge as several vertices, so some welding is always needed. |
| **Visible Faces Only** | Ignore faces the collection marks hidden. |
| **Output To World Space** | On by default. Off keeps the collection's own space. |

Attributes (every name is a setting):

| Attribute | Where | Notes |
|---|---|---|
| `GC_BoneIndex`, `GC_SourceId`, `GC_SourceRevision`, `GC_SourceStateId`, `GC_DataId` | points | Always written, so seam points can select their bone with `GC | Select | Bones From Points`. `GC_BoneIndex` is also on a path's `@Data` and on cluster edges. |
| `GC_OtherBoneIndex`, `GC_SeamBoneCount` | points and path `@Data`; cluster edges (count also on cluster points) | Only when merging. The second owner (-1 if one) and the number of owners. A count above 2 means the two bone attributes do not name them all. |
| `SeamNormal` | points | The original surface's unit normal at the seam point. |
| `SeamDegree` | points, off by default | Seam edges meeting at the point: 2 along a seam, 3 or more at a junction. |
| `IsClosed`, `SeamIndex` | path `@Data` | Closed loop flag, and the path's number within its GC input. |
| `SeamLength` | cluster edges, off by default | Edge length in the output space. |

How paths are cut up: a path ends where the seam branches or stops, and, when merging, where its owners change, so a
path always has one set of owners. Every seam edge is in exactly one path; a junction point is in each path that
meets it. Order and direction are fixed for the same input but carry no meaning (the surface is not always on the
same side).

Limits: seams between two cut surfaces (inside the object) are not found, only original-to-cut ones. There is no
adjacent-piece or gap-width attribute without merging.

## Re-entering the DynMesh ecosystem

The two PolyGroup layers from step 10 are the payoff, and both are readable by the existing
**Select by PolyGroup** node via its **Group Layer Name** field:

| Layer | Selects |
|---|---|
| `GC_Bone` | one specific fracture piece, by its source bone index |
| `GeometryCollectionInternalFaces` | fracture-generated interior surfaces vs. original exterior ones |

So "assign a different material to the walls of the cavity I just carved" is a `Select by PolyGroup` +
`Set Material` away, with no fracture-specific node involved.

### Naming the faces of one cut

The built-in layer is one flag for every cut so far, so after a second fracture it no longer tells the first cut's
faces from the rest. Turn on **Name Interior Faces** on the `GC | Fracture` whose faces matter later and give the layer
a name. The GC keeps it through later fractures, pruning, bone transforms, `GC | To DynMesh` and `GC | From DynMesh`.

| Value in the layer | Meaning |
|---|---|
| 2 | cut by a `GC | Fracture` that writes this layer |
| 1 | already there when the layer was made |
| 0 | cut later, by a fracture that does not write it |

To paint only those faces at the end of a chain: `Select | PolyGroup` (Group Layer Name = your name, Group IDs = 2) ->
a painter -> `DynMesh | Paint Vertex Color`. Two fractures may share a name; the layer then marks both cuts.

Every named PolyGroup layer of a mesh entering `GC | From DynMesh` is kept the same way, so a layer made with mesh nodes
also survives fracturing (faces a cut makes get 0). Unnamed extended layers and the default PolyGroup IDs are not kept.

`GC | To DynMesh` can also rename the built-in layer (**Internal Faces Layer Name**). A renamed layer is an ordinary
named layer from then on: `GC | From DynMesh` keeps it, but no longer reads it as the GC's interior flag.

Layers are not saved with a Geometry Collection asset. Mesh nodes that rebuild the surface from scratch, such as
`DynMesh | Voxel Wrap`, give the new faces 0 in every layer.

---

## Inspecting Geometry Collections

GC data, GC Selectors and Fracture operations have their own entry in the engine's data visualization registry
(`PCGUtilsEditor`, `DataVisualizations/PCGUtilsGeometryCollectionDataVisualizations`), the same way the DynMesh
selections and Builders do (`PCGUtilsDynMesh.md`, "Debugging selections and Builders"). The usual PCG keys:

- **A (Toggle Inspection)**, then click a `GC` output pin: the data viewport draws the collection's **leaf pieces at
  rest**, each in its own colour (stable per bone index, so the same piece keeps its colour from run to run), with
  wireframe on. The viewport toolbar has a one-line status. The attribute list has three tabs:
  - **Summary**: collection id / revision / state, bones, pieces, clusters, hierarchy depth, bones and pieces per
    level, vertex and triangle totals, bounds, materials, one row per attribute group with its element count and
    attribute names, what the preview shows, shown pieces and triangles, the caps, and a status.
  - **Data**: the GC's own `@Data` attributes and their values, as on any other PCG data (2026-12-16).
  - **Bones**: one row per bone - index, parent, level, type (Piece, Cluster, Root Cluster, Embedded, Empty),
    vertex and triangle count, and bone-local bounds size.
- **D (Toggle Debug)**: the same coloured pieces in the level, through the engine's DynMesh debug display, at the
  target actor (collection space is the source DynMesh's local space). Only the node's first connected output pin is
  debug-drawn (an engine rule).

**The geometry is exactly what `GC | To DynMesh` emits with its defaults** (Combined, collection space, hidden faces
skipped, welded). Both call `PCGUtilsGeometryCollectionMeshPresentation::PresentCollectionPieces`, which reads each
piece through the data's shared piece-mesh cache, so a piece converted for the preview is not converted again by the
node, and the two cannot disagree. Clusters are not drawn: their shape is the union of the pieces under them, and the
hidden pre-fracture geometry a cutter leaves on them is skipped, as everywhere in this module.

**Exploded view**: the console variable `pcgutils.GCPreview.Explode` (default 0) moves each piece away from the
collection centre by that fraction of its offset, for the preview only (0.5 is a clear exploded view). It is read
when a GC is first inspected; re-inspect after changing it.

**Cost and caps.** Nothing runs during graph execution. The display is built once per data object when it is first
inspected or debugged and kept while it stays inspected, never per repaint. The preview draws at most 4096 pieces or
1,000,000 triangles (checked on the collection's own face counts before anything is converted); the Bones tab lists
at most 2000 bones. Both caps are stated in the Summary (`Preview Cap`, `Shown Pieces`, `Bone Rows`) and in the
status line when they bite. A GC with no collection (a failed node) shows Status = No collection; an empty one shows
Status = Empty; neither draws anything.

**GC Selectors and Fracture operations** are rules with no collection of their own, so nothing is drawn: the Summary
lists the rule and its settings (like a DynMesh rule Selector). A **Fracture Result** selector also shows its
lineage and how many bones it holds; the bone ids themselves are counted, not listed.

**There is no collection-bound GC selection.** Unlike DynMesh (Select | Bind, Result pins), the Fracture module has
no data type that carries a selection together with its collection: every GC Selector, including Fracture Result, is
resolved inside the node that consumes it. The display layer can already draw one
(`PCGUtilsGeometryCollectionDisplay::BuildSelectionDisplay`: the pieces under each selected bone orange, the rest
grey, Summary counts of selected bones, pieces and clusters, one Bones row per selected bone), and the tests use it,
but nothing in the graph reaches it until such a type exists.

Tests: `PCGUtils.Fracture.Visualization.*` (registration, the sliced-box counts in the display and Summary, preview
equal to `GC | To DynMesh`, selection highlighting, rule displays, empty and failed collections).

---

## Moving bones at random: Transform Bones' Random Ranges mode

`GC | Transform Bones` has two modes (**Mode**). **Random Ranges** is the default for new nodes (2026-12-09): no
Points pin, and every bone it targets gets a random offset, rotation and scale drawn from ranges on the node. It is
PCGEx Transform Points for bones, with the same setting names and meanings:

| Setting | Default | Meaning |
| --- | --- | --- |
| Offset Min / Offset Max | (0, 0, 0) / (0, 0, 0), attributes `OffsetMin` / `OffsetMax` | random offset per axis, cm |
| Absolute Offset | off | offset along the collection axes instead of the bone's own rotated axes |
| Snap Position, Offset Snap | No snapping, (100, 100, 100) | round the random offset (Snap Variation) or the resulting pivot position (Snap Result) to the step |
| Reset Rotation | off | start from no rotation before adding the random one |
| Rotation Min / Rotation Max | (0, 0, 0) / (0, 0, 0), attributes `RotationMin` / `RotationMax` | random Pitch / Yaw / Roll, degrees |
| Absolute Rotation | none | axes whose random angle replaces the bone's angle instead of adding to it |
| Snap Rotation, Rotation Snap | No snapping, (90, 90, 90) | as for position, in degrees |
| Reset Scale | off | start from scale 1 before multiplying |
| Scale Min / Scale Max | (1, 1, 1) / (1, 1, 1), attributes `ScaleMin` / `ScaleMax` | random scale factor per axis, multiplies the bone's scale |
| Uniform Scale | off | one factor for all axes, from the X range |
| Snap Scale, Scale Snap | No snapping, (0.1, 0.1, 0.1) | as for position |
| Pivot | Bone Center | what the bone rotates and scales about: its centre (a piece's bounds centre, a cluster's mean of its children's centres, the same centre GC \| Explode uses) or its origin |
| Seed | the node Seed | combined with each bone's identity |

The six Min / Max ranges are point shorthands: a constant, a Bones attribute (one range per bone) or an `@Data`
attribute (one per collection). Zero ranges with nothing reset or snapped change nothing, and the input itself
is passed on (same state, so downstream selections still resolve).

**Which bones move.** Without a Selection, every piece. With one, exactly the selected bones, clusters included;
if it selects a bone and its ancestor, **Nested Bone Handling** decides as in From Points mode (`Topmost` lets the
ancestor's move carry the bone).

**Repeatable.** Each bone's random stream is seeded from the Seed and the bone's rest centre relative to its root
bone (rounded to 0.01 cm) plus its hierarchy level. The collection's own bone ids are fresh Guids every execution
and bone indices change when other bones are pruned, so neither could give a repeatable result. With this key the
same collection and Seed give the same result, removing or adding other bones does not reshuffle a bone, and moving
the source actor does not either. A bone that something upstream already moved draws a new value.

**Order and space.** As in PCGEx: offset, then rotation, then scale, all applied to the bone's pivot frame in
collection space (the bone's orientation and scale at the pivot); the bone keeps its placement relative to that
frame. Rotations combine as Pitch / Yaw / Roll components, as PCGEx does, which for a bone that already has a large
rotation is not the same as turning about its own axes. A factor of 0 on any scale axis cannot be stored and leaves
that bone unchanged with a warning.

**Not ported from PCGEx Transform Points:** the per-range Scaling multipliers, the point-bounds options (Apply Scale
To Bounds, Reset Point Center) and the point filters (the Selection pin is the bone filter). Snap steps are plain
properties, not shorthands.

Nodes saved before this change load in **From Points** mode with their Points wires (save version
`TransformBonesRandomRanges`), so existing graphs are unchanged.

## Moving bones: the points round trip

`GC | Bones To Points` and `GC | Transform Bones` (in **From Points** mode) are the two halves of one round trip.
Everything in between is ordinary PCG:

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

A bone index from one GC applied to another does not fail on its own; it silently addresses a different piece.
Two ids guard against it:

- **`DataId` (int64, written as `GC_DataId`)** names a bone index space. It is a deterministic hash of the
  collection's lineage and of everything bone indices depend on: transform and geometry counts, the hierarchy,
  which geometry each bone owns, and the geometry itself. Bone transforms are not part of it. So:
  - a regeneration gives the same `DataId` (`StateId` is a new Guid every run);
  - a transform-only revision (Transform Bones, Explode, Project Bones) and an attribute-only revision (Apply
    Points By Bone) keep it, because the bone indices still mean the same pieces;
  - Fracture, Prune and Separate Selection give a new one, because they reindex;
  - two identical GCs from one node still differ, because the lineage seed includes the input index (or the
    component, or the Dataflow batch and output) and the node path.
- **`StateId`** names one exact state. It is the legacy check, used only for points without a `DataId`.

**When `GC_DataId` matters:** whenever one consumer sees several GCs. `GC | Fracture` with
**Merge Inputs Into One Collection** off, `GC | Get GC Data` over several components and `GC | From DynMesh`
with several meshes all give several GCs with overlapping bone indices (each starts at 0). Their points can now
be filtered and merged freely.

Consumers (`GC | Select | Bones From Points`, and through it Prune, Separate Selection, Fracture's target,
Explode, Project Bones and Transform Bones Random; `GC | Transform Bones` From Points; `GC | Apply Points By
Bone`) read the attribute named by **Data Id Attribute** (default `GC_DataId`), per point first and then on
`@Data`, and pair points with GC inputs like this:

| Points carry `GC_DataId`? | GC inputs | Result |
|---|---|---|
| No | 1 | As before: every point is checked against `GC_SourceStateId`; a mismatch is an error. |
| No | 2 or more | As before (every point is offered to every GC and checked against its state), plus one warning naming **Data Id Attribute**. |
| Yes | any | Each point goes to the GC input with the same `DataId`. Points of another input on the same node are skipped quietly. Points that match no input are ignored, with one warning giving the count. No state check. |

Set **Data Id Attribute** to None to switch routing off. An attribute of a type other than Integer64 is an error
naming the attribute, the Points input index and the type found. Leave **Validate Source Identity** on.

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
