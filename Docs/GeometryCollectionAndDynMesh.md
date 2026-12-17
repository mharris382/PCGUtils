# Geometry Collections and Dynamic Meshes Together

How Geometry Collection (GC) data and DynMesh data work together in a graph: moving between them, what survives the
move, and how Selectors of the two kinds behave alone and combined. Written on 2026-12-13 after the module split, as
source material for user documentation.

How to read it:

- **Works today** sections describe behaviour that exists and is tested. They are taken from `PCGUtilsFracture.md`,
  `PCGUtilsSelectors.md` and the node headers; nothing in them was changed by the module split.
- **Planned** sections describe behaviour agreed for later phases of the shared tiers refactor. None of it is built.
- Two statements are marked **(inferred)**: they follow from the documented rules but have no test of their own yet.

Terms: a **bone** is any entry in a collection's transform tree. A **piece** is a bone that owns geometry (what
renders, converts and prunes). A **cluster** is a structural bone whose shape is the union of the pieces under it.

---

## 1. What the module split changed

For someone building graphs: nothing. Every node has the same name, pins, settings and behaviour. Saved graphs load
through redirects (`Config/DefaultPCGUtils.ini`).

For someone writing C++ against the plugin:

| Module | Holds | Depends on |
|---|---|---|
| `PCGUtilsDynMeshCore` | mesh services with no nodes: spaces, mesh identity, content hash, projection, shells, selection data, the mesh settings base | `PCGUtilsCore` |
| `PCGUtilsDynMesh` | mesh nodes, DynMesh Selectors and Builders | `PCGUtilsDynMeshCore` |
| `PCGUtilsGeometryCollection` | GC data, conversions, bone selections, bone edits | `PCGUtilsDynMesh` |
| `PCGUtilsFracture` | cutting (Voronoi, Planar, Mesh), fracture patterns, the Dataflow processor | `PCGUtilsGeometryCollection` |
| `PCGUtilsSelectors` | domain-free Selectors, the `Selector | To ...` nodes, every AND / OR / NOT node | both |

- A module that only needs GC data or bone selections now depends on `PCGUtilsGeometryCollection` and no longer pulls
  in the engine's cutting backends (PlanarCut, Dataflow engine).
- A module that uses symbols from `PCGUtilsDynMeshCore` or `PCGUtilsGeometryCollection` must list that module in its
  own build file. The dependency does not carry through at link time.
- The split is what makes section 6 possible: shared code can now sit below both mesh nodes and GC nodes.

---

## 2. Moving between the two (works today)

| From | To | Node | Inserted automatically |
|---|---|---|---|
| DynMesh | GC | `GC | From DynMesh` | yes, when a DynMesh wire is dropped on a GC pin |
| Builder | GC | `DynMesh | From Builder`, then `GC | From DynMesh` | yes |
| GC | DynMesh | `GC | To DynMesh` | only onto a pin that takes DynMesh alone |

**The automatic conversion limit.** The engine never inserts a conversion onto a pin that accepts several data types.
Most PCGUtils mesh nodes accept DynMesh, Selection and Builder on their main input, so a GC wire dropped there is
refused. Place `GC | To DynMesh` by hand.

### What survives GC to DynMesh

| Carried | Where | Use |
|---|---|---|
| Which piece each face came from | PolyGroup layer `GC_Bone` (Set Polygroup Per Bone, on by default) | `Select | PolyGroup` with that layer name selects one piece inside the combined mesh |
| Cut face or original face | PolyGroup layer `GeometryCollectionInternalFaces` (Tag Internal Faces, on by default) | `Select | PolyGroup` selects the surfaces a fracture created |
| The faces of one particular cut | the PolyGroup layer named on `GC | Fracture` (Name Interior Faces, off by default) | `Select | PolyGroup`, Group ID 2; still works after later fractures |
| Any other named PolyGroup layer the source mesh had | the same layer | `Select | PolyGroup` |
| Materials | the mesh's material list and material IDs, interior and exterior alike | nothing to do |
| The interior material set with `GC | Set Materials` | `@Data` attribute `GC_InteriorMaterial` (Keep Interior Material, on by default) | `GC | From DynMesh` reads it back, so later cuts still use it |
| Bone color and bone density | blended into the vertex colors (Blend Bone Color, Blend Bone Density), or `@Data` attributes per piece; all off by default | shading per piece |
| Collection identity, per piece | `@Data` attributes `GC_BoneIndex`, `GC_SourceId`, `GC_SourceRevision`, `GC_SourceStateId` (Per Piece output only) | tracing a piece mesh back to its collection |
| Hidden faces | dropped unless Include Hidden Faces is on | |

`GC_Bone` values are bone indices of that collection state. Pruning renumbers bones, so the layer is valid for
cross-referencing within one state, not as a lasting identity.

**Interior Faces** (Combined output) decides whether the pieces come out as separate shells or one solid:

| Method | Result | Use when |
|---|---|---|
| Keep (default) | every piece keeps its cut faces | you want to select or treat pieces separately afterwards |
| By Internal Flag | cut faces removed, seams welded | pieces still sit exactly where they were cut |
| By Union | a self-union of all pieces | pieces were moved, exploded, edited or overlap |
| Auto | tries the flag method, falls back to union, logs which | you are not sure |

### What does not survive DynMesh to GC

- **The collection is a new lineage.** Bone selections recorded against another collection are rejected.
- **Faces count as exterior, unless the mesh says otherwise.** `GC | From DynMesh` reads the PolyGroup layer
  `GeometryCollectionInternalFaces` back as the interior flag, so a mesh that came from `GC | To DynMesh` with Tag
  Internal Faces on keeps its cut faces. Any other mesh has no record of cuts, and `With Interior`, the Interior surface
  target and the By Internal Flag method have nothing to work with until it is cut.
- **Bone attributes start empty.**

So a round trip GC, To DynMesh, mesh edits, From DynMesh keeps the geometry, the materials and the interior flags, and
loses the hierarchy and the bone IDs. Section 6 exists to remove the need for that round trip.

### One mesh per bone, and meshes on points

`GC | To DynMesh` with **Output Mode: Per Piece** gives one DynMesh per piece, each with its bone index in `GC_BoneIndex`
on `@Data`. `GC | Pack` goes one step further and puts each piece's mesh on its bone point. See
[Pack and Unpack](PCGUtilsDynMesh/PackUnpack.md).

---

## 3. The Selector families (works today)

| Family | Wire carries | Answers | Pin |
|---|---|---|---|
| DynMesh Selector | a recipe evaluated against a mesh | one bit per vertex, edge or triangle | `Selector` / `Selectors` on mesh nodes |
| GC Selection | a recipe evaluated against a collection | a set of bones | `Selection` on GC nodes |
| Selector (domain-free) | a recipe evaluated against points | one bit per point | `Selector`, neutral slate colour |
| Voxel Selector | a recipe evaluated against a grid | one bit per cell | on voxel nodes |

Pins are hard typed. A DynMesh Selector cannot be wired to a GC `Selection` pin, or the reverse. There are exactly
three bridges.

### Bridge 1: a domain-free Selector into either domain

`Selector | In Bounds`, `By Distance`, `By Painter`, `From Points`, `All`, `None` put out a Selector that belongs to no domain. Drop
it on a DynMesh Selector pin and `Selector | To DynMesh` is inserted; drop it on a GC `Selection` pin and
`Selector | To GC` is inserted. **One Selector can drive both at once**, each through its own To node.

The To node's **Conversion** says which points stand for an element:

| Domain | Element | Points that stand for it |
|---|---|---|
| DynMesh | vertex | the vertex |
| DynMesh | edge | midpoint, midpoint with bounds (default), or its 2 vertices |
| DynMesh | triangle | centre, centre with bounds (default), or its 3 vertices |
| GC | piece | centre, centre with bounds (default), 8 bounds corners, or every vertex |

Where an element stands as several points, **Match** decides: Any (default), All, or At Least Fraction.

Practical consequence: the same box selects differently in the two domains. On a mesh, the default tests each
triangle's own small box; on a collection, the default tests each piece's whole bounding box. A box that clips the
corner of a large piece selects that piece on the GC side with In Bounds set to Any Part, while on the mesh side it
selects only the few triangles in the corner. To make the GC side as strict as the mesh side, set the To GC
Conversion to Vertices with Match All.

### Bridge 2: a DynMesh Selector into a GC Selection

`GC | Select | By Mesh Predicate (Any / All)` takes a DynMesh Selector and gives a GC Selection: "the pieces whose
surface satisfies this mesh test". It is the one place the two families meet today.

- It evaluates **pieces only**. Clusters, the root and bones without geometry never pass.
- **Any Element** selects a piece when at least one eligible element passes; **All Elements** when every one does.
- A piece with no eligible elements is never selected, under either mode.
- **Surface Target** limits what the test may look at: All, Exterior Only (original surface), Interior Only (cut
  surface). Hidden faces are never eligible. "Pieces whose original surface faces up" is Exterior Only with a
  normal-direction Selector.
- To turn the per-piece answer into a per-cluster one, follow it with `GC | Select | Parent` set to All Children
  Selected.

Every geometric DynMesh Selector (bounds, normal, colour, occlusion, PolyGroup) therefore works on collections
without a GC version of it.

### Bridge 3: a GC Selection into a mesh selection

There is no node that converts a GC Selection into a DynMesh Selector. The route is through data:

1. `GC | To DynMesh` (Combined, Interior Faces: Keep).
2. `Select | PolyGroup` on layer `GC_Bone` for specific pieces, or on `GeometryCollectionInternalFaces` for cut
   surfaces.

To carry a value per bone across (a colour or a weight for each piece), use `Painter | From Points` (was `Painter | By Vertex ID`) with Find By on Automatic or set
to PolyGroup IDs: it paints each piece of the converted mesh from the point of its bone (`PCGUtilsPainter.md`). Its
defaults are the names `GC | Bones To Points` and `GC | To DynMesh` write.

To carry "the bones I selected" across, prune or separate first (`GC | Prune`, `GC | Separate Selection`) so the
selection becomes which geometry is present, or write an attribute on the bones and read it after conversion.

---

## 4. AND, OR and NOT (works today)

One node per family, all on one shared core. Each takes only its own family's Selectors. A domain-free Selector
dropped on a DynMesh, GC or Voxel compound gets the matching To node inserted.

| | DynMesh `Select | AND / OR / NOT` | GC `GC | Select | AND / OR / NOT` | `Selector | AND / OR / NOT` |
|---|---|---|---|
| Combines | per element, in the consumer's element type | bone sets | per element of whatever domain it is later converted to |
| Each input's Invert | applied first | applied first | applied first |
| NOT gives | every other element of that type | every other bone, **clusters and root included** | every other candidate element of the domain |
| Subtract | `AND(A, NOT(B))` | `AND(A, NOT(B))` | `AND(A, NOT(B))` |
| NOT with 2 inputs | error naming the node, pin and count | same | same |

Shared rules: AND and OR take any number of inputs on one pin; NOT takes exactly one; evaluation is lazy, so an input
that cannot change the answer is skipped and its own errors are then not reported.

### The rule that differs between the families

Wiring several Selectors straight into a consumer's pin, with no compound node, means different things:

| Consumer pin | Several Selectors mean |
|---|---|
| DynMesh node | all must pass (**AND**) |
| GC node `Selection` pin | any may pass (**OR**, a union) |
| Voxel node | any may pass (**OR**) |

This is the easiest mistake to make when working in both domains: two wires into a mesh node narrow the selection,
the same two wires into a GC node widen it. Use an explicit AND or OR node whenever the meaning matters, in either
domain.

### Combining mesh and bone tests today

Because pins are hard typed, a mixed condition is always built on one side:

- **On the GC side** (the result is bones): convert each mesh test with `By Mesh Predicate`, then use GC compounds.
  "Pieces that are exposed AND whose original surface faces up" is
  `GC | Select | AND( With Exterior, By Mesh Predicate(Any, Exterior Only, <normal up>) )`.
- **On the mesh side** (the result is faces, edges or vertices): convert the collection, then use DynMesh compounds
  with PolyGroup Selectors. "Cut faces of piece 12" is
  `Select | AND( PolyGroup(GC_Bone = 12), PolyGroup(GeometryCollectionInternalFaces) )`.

### Where to put a compound on a domain-free Selector

`Selector | AND` over two Selectors, then converted, answers the same as the domain's own AND over the same two
converted separately. The same holds for OR. Combining before conversion is cheaper to wire and lets one compound
feed both domains.

**NOT is the exception on the GC side (inferred).** `Selector | NOT` followed by `Selector | To GC` gives the other
*pieces*, because a converted Selector's candidates are pieces. `Selector | To GC` followed by `GC | Select | NOT`
gives every other *bone*, clusters and root included. For pruning the difference rarely shows, since pruning acts on
pieces; for anything that walks the hierarchy afterwards (Parent, Children, To Level) it does. When in doubt, use
`GC | Select | To Pieces` after a GC NOT.

**Mixing a compound's inputs across element types on a mesh (from the Selector doc).** A DynMesh compound tests per
element in the consumer's type, each input converted first. A point Selector has no Selection Domain of its own; to
pin it to a fixed element type, feed it through a DynMesh `AND` with Selection Domain set.

---

## 5. Identity and stale selections (works today)

- A GC Selection normally carries no collection: the same Selector graph can be reused against any collection state.
- `GC | Select | From Points` is the exception. It carries recorded bone indices and checks them against the
  collection's identity, so a stale selection is an error, not silent damage.
- `GC | Fracture`'s Result Selector stores membership by stable bone ID tied to the output lineage, so it survives
  later reindexing and does not match an unrelated collection.
- A mesh's identity is `DynMeshID` plus `DynMeshOpCount`. A collection's is `GC_SourceId`, `GC_SourceRevision` and
  `GC_SourceStateId`. The attribute names stay separate. The matching of points to the data they were made from is
  shared since 2026-12-13 (`FPCGUtilsElementReferenceRouter` in PCGUtilsCore): GC nodes route bone points with it,
  and `Selector | From Points`, `Painter | From Points` and the older `Select | From Vertex IDs / From Triangle IDs`
  match points to meshes with it.
- Voxel cells need no identity: `Selector | From Points` finds a cell by where the point is.

---

### Points that name elements by ID: the same rule in every domain (2026-12-13)

| Node | Element ID on the point | Which data a point belongs to | Without that ID |
|---|---|---|---|
| `GC \| Apply Points By Bone`, `GC \| Transform Bones`, the older `GC \| Select \| From Points` node | `GC_BoneIndex` | `GC_DataId` | every point offered to every GC, checked by source state |
| `Select \| From Vertex IDs / From Triangle IDs` (hidden from the palette 2026-12-13) | `VertexIndex` / `TriangleId` | `DynMeshID` (Mesh ID Attribute) | every point used on every mesh |
| `Painter \| From Points` (was By Vertex ID) | `VertexIndex`, or a PolyGroup ID (`GC_BoneIndex` on layer `GC_Bone`); with neither, each vertex takes its nearest point | `DynMeshID` (Mesh ID Attribute) | datasets paired with meshes in order |
| `Selector \| From Points` (any domain) | `VertexIndex`, `TriangleId` or `GC_BoneIndex`, whichever serves the element type asked for; voxel cells by position | `DynMeshID` for meshes, `GC_DataId` for GCs | every point used on every data; with no element ID either, each point selects the nearest element |

- `Selector | From Points` is the general node (`PCGUtilsSelectors.md`, "Selector | From Points"). The palette lists
  it once per domain as well: `Select | Vertices / Triangles / Edges From Points`, `GC | Select | From Points`,
  `Voxel | Select | From Points`. The older per-domain nodes are hidden from the palette and still load.
- The data ID may sit on each point or once on `@Data`; per point wins. It must be Integer64.
- With the ID, the points of several meshes or collections can be filtered and merged freely; each data takes its own.
- The two mesh nodes got this on 2026-12-13. Nodes saved before then load with Mesh ID Attribute set to None, so
  saved graphs behave as they did. On a new node, a mesh that none of the points name gets nothing (an empty
  selection, or no paint) and a warning that gives the mesh's ID and the attribute.
- A mesh keeps its ID through every PCGUtils process node. A mesh that passes a node which drops `@Data` attributes
  gets a new ID, and points made before that node no longer match; set Mesh ID Attribute to None in that case.

---

## 6. Planned: mesh nodes that accept a Geometry Collection

Not built. Agreed direction as of 2026-12-13; details may change when the first node is tried.

**The idea.** Chosen mesh nodes accept a GC on their main input and put out a GC of the same lineage: a new revision
with the same bone IDs, so bone selections stay valid. The node runs its operation once per chosen piece, in
parallel. The GC, To DynMesh, edit, From DynMesh round trip of section 2, and the losses that come with it, are no
longer needed.

**Which nodes.**

| Fit | Nodes | Why |
|---|---|---|
| Best | Smooth, Displace, Offset Surface | vertices move, counts do not; writing back is cheap |
| Wanted | Bevel | per-brick and per-block edge wear |
| Repair tools | Remesh, Simplify | mainly for fixing a collection |
| Awkward, not early | Inset, Extrude | |
| Never | any operation that can leave a piece open | see the rule below |

**The no-holes rule.** An operation acting on a GC may not leave a piece open. An operation that can leave holes does
not accept a GC. Each edited piece is checked, and a failure names the bone.

**Gaps and overlaps.** Gaps between pieces are allowed and are often the point (chipped bricks, jointed rock).
Overlaps are tolerated inside a collection and are resolved by a planned `GC | Repair` node, or on the way out by
`GC | To DynMesh` with Interior Faces set to By Union. By Internal Flag stops applying once pieces have been edited,
because the two sides of a cut no longer coincide.

**How Selectors will combine.** A bone Selector answers "which pieces"; a geometry Selector answers "which faces,
edges or vertices within a piece". On a mesh node given a GC:

- A bone Selector alone: the operation runs on the whole of each selected piece.
- A geometry Selector alone: it is evaluated on every piece's own mesh.
- Both: these faces, on these pieces. The two levels always intersect.
- The two kinds stay two kinds. They share a factory base and one pin, but a bone Selector is not a mesh Selector.

Open decision, with a proposed answer: section 4 shows the two families already disagree about several Selectors on
one pin (mesh: AND, GC: OR). On a pin that takes both kinds, the proposal is to keep each family's own rule within
its level and intersect across levels: bone Selectors union with each other, geometry Selectors must all pass, and
the result is their intersection. This keeps every existing habit true, but it must be stated on the pin's tooltip
and is the first thing to verify with users.

**Interior and exterior.** Each piece mesh already carries interior/exterior and visibility as PolyGroup layers, so
the existing `Select | PolyGroup` Selector addresses them with no new node. Painters will be able to target interior
or exterior faces (darkening crevices), and bones may carry two colour or two float attributes, one per side, that
pass to the mesh on conversion.

**Per-piece settings.** Constant-or-attribute settings on mesh nodes will resolve once per piece. A bare attribute
name will read the bone's own value, so each piece can have its own bevel width or displacement amount; `@Data` keeps
meaning the whole collection. The chain is Bones To Points, any point maths, Apply Points By Bone, then the mesh
node. There is no silent fallback between the two, and an error names the attribute, the bone and the expected type.

**Result selection.** "Which bones changed" will be available as a bone selection. "Which faces changed" needs a new
form, probably a face attribute on the collection; not designed yet.

---

## 7. Checks still owed

- Opening a saved fracture graph in the editor against the split modules. The redirect tests pass
  (`PCGUtils.Modules.AuthoringRedirects`, `PCGUtils.Modules.RedirectTargetsExist`), but no real graph has been loaded.
- A test for the NOT difference described in section 4.
- Whether a fracture or contact-based selection misbehaves on a collection whose pieces overlap.
