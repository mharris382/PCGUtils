# Selectors

## The idea

Many ways of selecting things only need points: is this point in a box, near a spline, passed by a filter. A
**point selector** is that and nothing more. It is given a set of points and answers one bit per point.

Each domain (Voxel, DynMesh, GC) knows how to show its own elements as points, and has its own selector type on
its own pins. A **wrapper** joins the two: it is an ordinary selector of one domain that holds a point selector.

Since 2026-12-03 this is two nodes, not one:

1. A `Selector | ...` node (In Bounds, By Distance, By Painter, From Points, All, None, and `SelectorEx | By Filters` in the interop plugin) puts out a
   **Selector**: its own pin type (`FPCGUtilsSelectorDataTypeInfo`, neutral slate `8A94A6`) that belongs to no
   domain. Each is in the palette **once**.
2. A `Selector | To Voxel`, `Selector | To DynMesh` or `Selector | To GC` node turns Selectors into that domain's own
   selector (a Voxel Selector, a DynMesh Selector or a GC Selection), which plugs in wherever that domain's own
   selectors do and mixes with them by that pin's own rules. The node holds **Conversion**: how the domain's
   elements are shown to the selector as points. It is drawn compact, with the conversion arrow.

You rarely place the second node by hand. Drop a Selector wire on a Voxel Selector, DynMesh Selector or GC
Selection pin and the editor inserts the right one (see Automatic conversion nodes). One Selector can feed several
domains at once, each through its own To node with its own conversion.

Why: before this, every `Selector | ...` node had a Domain setting and was listed once per domain
(`Selector | In Bounds (Voxel)`, `(DynMesh)`, `(GC)`), which put three entries in the search menu for every node.
A pin that takes both a Selector and its own type was tried and rejected: the engine never offers a conversion
onto a pin of two types, so automatic insertion would have been lost (test
`PCGUtils.Selectors.Conversions.TwoTypePins`).

**Graphs saved before 2026-12-03.** A `Selector | ...` node saved with a Domain now puts out a Selector, so its old
wire to a domain pin no longer fits and is dropped on load. Reconnect it (the To node is inserted) and set the To
node's Conversion if the old node's was not the default.

## The pieces and who owns them

| Piece | Module | What it is |
|---|---|---|
| `FPCGUtilsElementPoints` | PCGUtilsCore (`Points/PCGUtilsElementPoints.h`) | "Elements as points": a flat list of points (world transform, local bounds; no bounds is the zero box) and, per element, the run of points that stand for it. Also the match rule and `Reduce`. |
| Conversion struct and function | each domain module | Fills an `FPCGUtilsElementPoints` from that domain's elements. Public, so anything else that wants a domain's elements as points can call it. |
| `UPCGVoxelSelectorData` | PCGUtilsVoxel (`Selectors/PCGVoxelSelector.h`) | The voxel domain's own selector type, "Voxel Selector" (pin colour `D2B48C`). Per cell: prepared against a grid, then `Test(Cell)` for any cell, filled or empty. |
| `UPCGUtilsPointSelectorData`, `FPCGUtilsPointSelectorOperation` | PCGUtilsSelectors (`Selectors/PCGUtilsPointSelector.h`) | The point selector, and the data on a Selector wire (type `FPCGUtilsSelectorDataTypeInfo`, pin label `Selector`). One job: `Select(Points, Context, OutMask)`. Carries Invert, which the To node copies into its domain's own flag. |
| The three wrappers | PCGUtilsSelectors (`Selectors/PCGUtilsPointSelectorWrappers.h`) | `UPCGVoxelPointSelectorData`, `UPCGUtilsDynMeshPointSelectorData`, `UPCGUtilsGeometryCollectionPointSelectorData`: each a selector of its domain holding a point selector and that domain's conversion settings. |
| `UPCGUtilsPointSelectorProviderSettings` | PCGUtilsSelectors (`Elements/PCGUtilsPointSelectorProvider.h`) | Base of every `Selector \| ...` node: the Selector output pin and Invert. No per-domain code. |
| `Selector \| To Voxel`, `To DynMesh`, `To GC` | PCGUtilsSelectors (`Elements/PCGSelectorConversions.h`) | `UPCGUtilsSelectorConversionSettings` and its three nodes: Selectors in, one domain selector out per input (input order, input tags). Each holds its domain's Conversion; To DynMesh also holds Priority. The module registers them as conversions at startup. |
| `Selector \| In Bounds` | PCGUtilsSelectors | The first point selector: data, operation, box maths and node. |
| `Selector \| By Distance` | PCGUtilsSelectors (`Elements/PCGSelectorByDistance.h`, `Selectors/PCGUtilsDistancePointSelector.h`) | Distance to the nearest target point; replaces the DynMesh `Select \| By Distance`. |
| `Selector \| All`, `Selector \| None` | PCGUtilsSelectors (`Elements/PCGSelectorConstant.h`, `Selectors/PCGUtilsConstantPointSelector.h`) | The constant point selector and its node: everything or nothing. |
| AND / OR / NOT of every family | PCGUtilsSelectors (`Compound/`) | The shared compound core and one typed node per family: DynMesh, GC, Voxel, Selector. See "Compound selectors". |

Dependencies run one way: PCGUtilsCore, then the domain modules, then PCGUtilsSelectors. No domain module knows
point selectors exist, and PCGUtilsCore holds no selector.

Every wrapper evaluates the same way: the domain's conversion makes the points, the point selector answers once
for all of them, the match rule reduces that to one answer per element. Invert is set on the `Selector | ...` node,
travels on the Selector, and is copied by the To node into the domain selector's own invert flag, so the domain
applies it once, over the same candidates.

## Conversion: how each domain shows its elements

These are the **Conversion** settings of the three `Selector | To` nodes. All points are in the world. DynMesh and
GC data are target-actor-local, so their conversions place points by the target actor transform.

| Domain (node) | Setting | Options |
|---|---|---|
| Voxel (`FPCGVoxelPointConversion`) | Cell Points | **Center With Bounds** (default): the cell centre with the cell's box. **Center**: the centre alone. |
| DynMesh (`FPCGUtilsDynMeshPointConversion`) | (vertex) | Always the vertex itself, no bounds. |
| | Edge Points | **Midpoint**, **Midpoint With Bounds** (default; the box round its two ends), **Vertices** (its 2 vertices). |
| | Triangle Points | **Center**, **Center With Bounds** (default; the box round its three corners), **Vertices** (its 3 vertices). |
| GC (`FPCGUtilsGeometryCollectionPointConversion`) | Bone Points | **Center** of the piece's bounds, **Center With Bounds** (default), **Bounds Corners** (8 points), **Vertices** (every vertex of the piece: exact, heavier). |

DynMesh works on Triangle topology (vertices, edges, faces); Polygroup topology is not supported and says so. GC
candidates are pieces with valid bounds, never clusters; Invert gives the other pieces.

**Match** applies where an element stands as several points (Vertices, Bounds Corners): **Any** (default) selects
the element when at least one point is selected, **All** when every point is, **At Least Fraction** when at least
`Match Fraction` (0 to 1) of them are. An element that is one point ignores it. A Match Fraction outside 0 to 1 is
an error on the To node that owns it, and that node puts out nothing.

A point "with bounds" matters to selectors that test extent. In `Selector | In Bounds`, `Containment` (Center,
Any Part, Fully Inside) says how a point with bounds is tested; for a point without bounds all three are the same.

## On DynMesh: semantics and Selection Domain

Once a Selector becomes a DynMesh Selector (through `Selector | To DynMesh`) it follows the DynMesh selector rules
in `PCGUtilsDynMesh.md` ("How a selector is evaluated"):

| Question | DynMesh answer |
|---|---|
| Element type tested | The consumer's (vertices, edges or triangles); the To node's Conversion says which points stand for that element. |
| Invert | Applied once, per element, in the consumer's type, after conversion. |
| AND / OR / NOT | Per element in the consumer's type, each operand converted and inverted first. |
| Builder chain vs realized | Same mesh and same target-actor placement, so the same result. |

The DynMesh `Select |` nodes that can test more than one element type also have **Selection Domain** (Auto,
Vertices, Edges, Triangles): test that element type, then convert to the consumer's. `Selector | To DynMesh` does
not have it: its point selector already tests whichever element its Conversion stands up as points. To test a
point selector on a fixed element type, feed it through an `AND` with Selection Domain set.

Edge-native DynMesh selectors hide Selection Domain: they always test edges and convert. `Select | PolyGroup Edges`
(2026-12-07) is one: it selects the edges between two PolyGroups (the modelling edges, never a quad's diagonal),
optionally from a named PolyGroup layer, with or without open boundary edges, or only the outline of one group or the
border between two. On a vertex or face consumer it gives the any-adjacent vertices or faces, then Invert. See
`PCGUtilsDynMesh.md`, "PolyGroup Edges" and the recipe "bevel the quad edges only".

**Title marks.** A placed selector node whose Invert (or Invert Selection) is on shows a flag in front of its title,
as PCGEx does for an inverted filter: `🚩 Select | In Bounds`. A DynMesh selector also shows the element domain it
outputs after its title: ▲ triangles, △ edges, ● vertices; nothing for Auto. That is its Selection Domain as a
Selector (only where the node shows that setting), or its Element Type as a Selection (only where the user can choose
one). Both read the saved values, so a setting driven by an override pin is not reflected; a renamed node shows only
its new name; the palette and its search text never carry either mark. One hook implements both:
`UPCGUtilsFactoryProviderSettings::GetDefaultNodeTitle`, which decorates `GetUndecoratedNodeTitle()` (the method a
selector overrides for its title) with the family base's `IsNodeTitleInverted()` and `GetNodeTitleDomainGlyph()`.

## Selector | In Bounds

Input pin `Bounds` (points, required). Selects what lies in the bounds of any point on it, each point's Bounds
Min / Max placed by its transform. `Expand` grows every bound in world units (negative shrinks; a bound shrunk
inside out is skipped with a warning). No points on the pin selects nothing (with Invert, everything).

`Priority` is a setting of `Selector | To DynMesh` only. It never changes what is selected, only the order selectors
are asked in. Selectors arrive from a pin lowest Priority first (`GetInputFactories`); the DynMesh consumers (Realize
Selection, `Select | AND / OR / NOT`) re-sort them highest first. Voxel and GC join several selectors on a pin as
"any of them", so their To nodes have no Priority. Since 2026-12-09 a compound selector's Priority is not part of its
cache identity (see "Compound selectors").

## Selector | By Distance

Replaces the DynMesh-only `Select | By Distance` (2026-12-11; that node and the DynMesh `Select | In Bounds` are
hidden from the palette, saved nodes still run). Node `UPCGSelectorByDistanceSettings`, selector data
`UPCGUtilsDistancePointSelectorData`. Measures from each point's position to the nearest target and selects when
`distance <Comparison> Distance` holds.

| Setting | Meaning |
|---|---|
| Comparison | The shared PCGUtils comparison (default Equal or Smaller). |
| Distance | World units, 0 or more (default 100). |
| Tolerance | Nearly Equal / Nearly Not Equal only; 0 or more. |
| Target Shape | Center (the target's position), Sphere Bounds (a sphere of radius = its scaled extents' length) or Box Bounds (its oriented bounds box). Targets with inside-out bounds are skipped with a warning when the shape reads bounds. |
| Overlap Is Zero | Sphere / Box only: inside a target is distance 0; off, the distance to its surface. |
| Metric | Euclidean, Manhattan or Chebyshev. |

**Pins:** `Targets` (points, required, world space). No target points selects nothing (with Invert, everything).

Differences from the DynMesh node: targets are always in world space, like every Selector (the To DynMesh node
places the mesh's elements in the world by its target actor), so there is no Convert Targets To Local Space; and a
point with bounds is measured from its position, never its box.

Tests: `PCGUtils.Selectors.ByDistance.*`.

## Selector | By Plane

Selects what meets a plane, or the slab between two parallel planes. Built 2026-12-14.

- **The plane** is `Origin` and `Normal` (world space), or every point on the optional `Planes` pin: the plane passes
  through the point and faces along its Z axis. With several planes, an element that meets any of them is selected.
- **Thickness** above 0 adds a second, parallel plane that far away, and the selector tests the slab between the two.
  **Slide** places the slab: -1 puts the second plane below the first, 0 centres the two on it, 1 puts it above.
- **Containment**: Any Part (the element reaches the plane or slab), Fully Inside (all of it lies between the two
  planes), Center (the middle of its points does). **Exclude Touching** (Any Part only) drops an element that only
  touches from outside, such as an edge that ends on the plane; use it when the plane sits exactly on a row of vertices.
- **Compare Angle** keeps only elements that meet the plane between Min Angle and Max Angle, 0 to 90 degrees. An edge's
  angle is between the edge and the plane (0 lies along it, 90 goes straight through). A triangle's is between the
  triangle and the plane (0 parallel, 90 square to it).

Its Domain starts on **Mesh (edges)**, not Any, with Edge Points and Triangle Points on Vertices, so an edge is tested
as the segment between its two vertices and the angle can be read. What each Domain supports:

| Domain | Plane or slab test | Compare Angle |
|---|---|---|
| Mesh (edges) | yes | yes |
| Mesh (tris) | yes | yes |
| Mesh (verts) | yes, by position | no: use Mesh (edges) and let the consumer convert |
| GC Bones | yes, by what stands for the bone (its bounds by default) | no |
| Voxels | yes, by the cell's box | no |

Compare Angle on a Domain that has no angle, or with Edge Points / Triangle Points not on Vertices, is an error that
names the setting. The selector answers per element from all of its points, so Match is not used.

On a triangulated quad strip, a plane across the strip selects the rungs and the diagonals between them. Compare Angle
(for example 80 to 90) keeps the rungs only, and so does Select | Checker.

## Selector | From Points

Turns points back into a selection of the elements they stand for, in any domain (built 2026-12-13). One point
selects one element: a mesh vertex, edge or triangle, a GC bone or a voxel cell. It is the general form of "convert
to points, filter the points with any PCG or PCGEx node, select what is left": the same node closes the loop for
`DynMesh | To Points`, `GC | Bones To Points` and a voxel set (which already is points).

| Setting | Default | Meaning |
|---|---|---|
| Find By | Automatic | Automatic, per point data: the ID attribute of the element type asked for; failing that another ID attribute the points carry, converted; failing that position. By ID: an ID attribute only, an error naming the point data and the attribute names looked for when there is none. By Position: ID attributes are never read. |
| Max Distance | 0 | By position on meshes and GCs: a point further than this from every element selects nothing. 0 is no limit. Voxel cells ignore it. |
| Vertex ID Attribute | `VertexIndex` (advanced) | Integer point attribute of mesh vertex IDs, as `DynMesh \| To Points` writes it. |
| Triangle ID Attribute | `TriangleId` (advanced) | Integer point attribute of mesh triangle IDs. |
| Bone ID Attribute | `GC_BoneIndex` (advanced) | Integer point attribute of GC bone indices, as `GC \| Bones To Points` writes it. |
| Mesh ID Attribute | `DynMeshID` (advanced) | Integer64 point or `@Data` attribute naming the mesh the points were made from. Point data that carries it gives each mesh only its own points, in every Find By mode. None turns it off. |
| Collection ID Attribute | `GC_DataId` (advanced) | The same for GCs. Points made from an earlier state of the GC whose bones have since changed are skipped. |
| Domain, Invert | Any, off | As on every `Selector \|` node. |

What each element type is found by, best first:

| Asked for | By ID | Converted from | By position |
|---|---|---|---|
| Mesh vertices | Vertex ID | Triangle IDs (the triangles' vertices) | Each point selects the nearest vertex |
| Mesh triangles | Triangle ID | Vertex IDs (triangles of the selected vertices) | Each point selects the triangle whose point is nearest |
| Mesh edges | none (no node writes edge IDs) | Vertex IDs, then triangle IDs | Each point selects the edge whose point is nearest |
| GC bones | Bone ID | none | Each point selects the nearest piece |
| Voxel cells | none | none | A cell is selected when a point lies in it, or when its centre lies inside a point's bounds |

Rules:

- A converted ID follows the conversion's **Match** setting (on `Selector | To DynMesh`, or the inline Domain
  settings): Any selects a triangle that has one selected vertex, All needs all three, At Least Fraction is between.
  The same holds for vertices from triangles and edges from either.
- By position on a mesh or GC is "each point selects the one element nearest to it", not "each element near a
  point". It assumes one point per selected element; two points nearest the same element select it once. The
  element's place is the point the domain's conversion gives it (a triangle's centre or corners, an edge's midpoint,
  a piece's bounds centre), so the conversion settings change what "nearest" means.
- Voxel cells are tested one at a time and empty cells are asked about too (Add patterns, Extrude), so there is no
  "nearest cell" rule: a point with no bounds selects the cell it lies in; a point with bounds (a voxel point, a chunk)
  selects every cell whose centre its bounds hold, with a tolerance of 1% of the cell. A chunk therefore selects all
  its cells. Voxel points are not matched by point index: an index stops meaning anything once a filter has removed
  points, and position costs the same.
- Each point data on the pin is decided on its own, so data with IDs and data without can be mixed.
- An ID the target does not have (stale, or from other data) is ignored and counted in one warning. When the points
  carry a Mesh or Collection ID and none of them names the data asked about, they select nothing on it and a
  warning says so.
- No points selects nothing. A consumer that has no elements (a plain point filter) gets the position rule: each
  point selects the nearest point asked about.

**Palette entries.** The node is listed six times: `Selector | From Points` (Domain Any), and once per domain with
Domain already set, in that domain's own family: `Select | Vertices From Points`, `Select | Triangles From Points`,
`Select | Edges From Points`, `GC | Select | From Points`, `Voxel | Select | From Points`. They are the same node: the
title and palette category follow Domain, so changing Domain on any of them gives the others. The domain entries are
thin subclasses (`UPCGSelectVerticesFromPointsSettings` and so on) because the palette takes its category and search
keywords from the class.

**What it replaces.** `Select | From Vertex IDs`, `Select | From Triangle IDs` and the old `GC | Select | From
Points` node (`UPCGGeometryCollectionSelectionFromPointsSettings`) are hidden from the palette since 2026-12-13 and
marked deprecated. Saved nodes still load and run as before; they are not upgraded automatically. One difference
to know when replacing a saved GC node by hand: the old node stops with an error when its points come from a
stale collection state, the new one skips those points and warns.

The ID attribute names are exposed (advanced) because the nodes that write them expose them; with the plugin's
defaults on both sides nothing needs setting. The painter counterpart is `Painter | From Points`
(`PCGUtilsPainter.md`).

Code: `UPCGSelectorFromPointsSettings`, `UPCGUtilsFromPointsPointSelectorData` (it overrides `SelectElements`; element
sets say what they are through `FPCGUtilsElementPoints::Kind`, `SourceData` and `SourceMesh`). Tests:
`PCGUtils.Selectors.FromPoints.*`.

## Selector | By Painter

Turns a Painter into a Selector (`UPCGSelectorByPainterSettings`, selector data `UPCGUtilsPainterPointSelectorData`).
The Painter is evaluated at every point the selector is shown, the way `Point | Paint` evaluates it at Point Position:
the point's position, its up axis as the normal, Local and World positions the same. A point is selected when
`value <Comparison> Threshold` holds.

| Setting | Default | Meaning |
|---|---|---|
| Comparison | Greater or Equal | The shared PCGUtils comparison: Equal, Not Equal, Greater or Equal, Less or Equal, Greater, Less, Nearly Equal, Nearly Not Equal. |
| Threshold | Constant 0.5 | The value compared with. A constant, or an attribute (default name `PainterThreshold`) read from the data the selector is evaluated on. See below. |
| Tolerance | 0.001 | Nearly Equal / Nearly Not Equal only; 0 or more. A constant. |
| Color Channel | R | A color Painter is read through this channel; a channel it leaves undefined reads 0. A scalar ignores it. |
| Domain, Invert | Any, off | As on every `Selector \|` node. |

The placed node shows its comparison under the title: `>= 0.5`, or `>= PainterThreshold`.

**Pins:** `Painter` (required, one Painter). Override pins: `Comparison`, `Threshold` (the constant),
`ThresholdAttribute` (the attribute name), `Tolerance`, `Channel`.

**Threshold as an attribute.** The toggle on the Threshold row switches between Constant and Attribute. The attribute
must be a number (Integer32, Integer64, Float or Double). It is read from the data the selector is evaluated on, never
from the Painter:

| Evaluated on | What is read | Write it as |
|---|---|---|
| DynMesh (vertices, edges, triangles) | One value per mesh, from the mesh's `@Data` domain | `PainterThreshold` or `@Data.PainterThreshold` |
| Geometry Collection | One value per bone, from a Bones attribute | `PainterThreshold` |
| | One value per collection, from `@Data` | `@Data.PainterThreshold` |
| Voxel cells | Nothing: voxel cells reach a Selector with no data behind them | Constant only |

- The constant is never a fallback. A missing attribute, a wrong type, a property (`$Density`) on a mesh, or a value
  that is not a finite number is an error that names the setting, the attribute, the expected type and the data, for
  example `Selector | By Painter: Threshold: attribute 'Limit' was not found in the input's @Data domain. Threshold
  reads a number (Integer32, Integer64, Float or Double): one value from the @Data domain of the data selected on
  ('PCGDynamicMeshData_3').` The selector then selects nothing and the consumer reports its own failure.
- Attribute mode on voxel cells is an error that says so, and asks for Constant.
- A per-vertex threshold on a mesh is not possible: DynMesh data has no per-element PCG attributes. Paint the
  varying part into the Painter itself (`Painter | Blend`) and compare with a constant.
- A GC piece shown as several points (Bounds Corners, Vertices) gives every one of them the bone's threshold.

**How it maps to the PCGEx noise filter** (`Filter : Noise`, whose comparison is `FPCGExCompareSelectorDouble`):

| PCGEx | Here |
|---|---|
| Comparison (==, !=, >=, <=, >, <, ~=, !~=) | Comparison, the same eight (`EPCGUtilsComparison`) |
| Input (Constant / Attribute) | The toggle on the Threshold row |
| Constant (0.5 on the noise filter) | Threshold, constant (0.5) |
| Attribute (`OperandB`) | Threshold, attribute (`PainterThreshold`) |
| Tolerance, a constant, shown for ~= and !~= | Tolerance, the same |
| The comparison shown in the node title | The line under the title |
| Priority (advanced) | Priority on `Selector \| To DynMesh`, or here when Domain is a mesh domain |
| Initialization Failure Policy (Error / Pass / Fail) | Not offered. A Threshold attribute that cannot be read is always an error |
| Missing Data Policy | Not offered (PCGEx hides it on this filter too) |

PCGEx has no remap or invert on this filter. Invert here is the one every `Selector |` node has.

**Saved nodes.** Threshold was a plain number until 2026-12-14. A node saved before then loads its number as the
constant, and its `Threshold` override pin keeps its label, so nothing needs redoing.

**What the Painter sees** depends on the conversion: a voxel cell's centre, a DynMesh triangle's centre or its three
vertices, a GC piece's centre or corners. Bounds are not used: a point with bounds is sampled at its position. A
Painter that needs triangles or DynMesh vertex IDs (By Vertex ID, Random Value By Mesh Island, Selection Switch, Blur
with Keep Islands Separate) fails with its own error, then this node's, as on `Point | Paint`. The sample points carry
no `@Data`, so a Painter with a setting in `@Data` mode fails the same way.

**One Painter, several selectors.** A Painter's values at one set of sample points are kept and shared
(`PCGUtilsPainter::EvaluatePainterAtPoints`, PCGUtilsPainter). Two By Painter nodes fed by the same Painter and
combined with AND or OR resolve the Painter once per target, whichever AND or OR it is (`Selector | AND`, or the
DynMesh, GC or Voxel one after the `Selector | To` nodes). The second node only compares.

- Shared means the same Painter wire and the same sample points. Two Painter nodes with equal settings are two
  Painters. Two `Selector | To` nodes with different Conversion settings show different points.
- A result is kept for the very Painter object and the exact positions and normals it was made for, so it cannot be
  handed out for anything else. It does not keep the Painter alive. The least recently used results are dropped past
  512 results or 128 MB.
- A failed evaluation is not kept, nor is one on a node that already shows a warning or an error.
- Console: `pcgutils.PainterPointValues.Enabled 0` makes every selector resolve its Painter itself (use it to rule the
  sharing out when a selection looks wrong), `.MaxEntries`, `.MaxMegabytes`, `.Clear`.
- Not shared yet: a Painter used twice inside one Painter chain (both inputs of `Painter | Blend`, say) still builds
  and prepares its operation once per use. See `PCGUtilsPainter.md`, "Shared results".

**Auto-insert:** dropping a Painter wire on a Selector pin inserts this node; on a Voxel, DynMesh or GC selector pin,
this node and the matching `Selector | To` node, chained. Or set Domain on this node.

Tests: `PCGUtils.Selectors.ByPainter.*` (every comparison, constant and attribute thresholds per domain, the errors,
older nodes, and `SharedPainter.*`, which counts how often the Painter is resolved).

## Random picks and the domain-only decorators

`Utilities/PCGUtilsRandomSubset.h` (2026-12-11): `FPCGUtilsRandomSubsetSettings` (Mode Count / Percent, Count,
Percent, Seed) and `PCGUtilsRandomSubset::Pick`, the one seeded random pick every node that picks at random uses.
The pick depends on the candidates as a set, the seed and the step, never on the order the candidates were found in.
`Validate` reports an out-of-range Count or Percent on its own ("Random Count is -1; expected 0 or more.").

Users, each still a node of one domain only, kept in a folder named for it:

| Node | Folder | Random means |
|---|---|---|
| `Select \| Expand`, `Select \| Contract` | `DynMesh/` (moved from PCGUtilsDynMesh) | each step changes only a random pick of what it would add / remove |
| `Select \| Random` (new) | `DynMesh/` | a random Count / Percent of the mesh's elements |
| `GC \| Select \| Contact` | `GC/` (moved from PCGUtilsFracture) | each step adds only a random pick of the bones it reaches first |
| `GC \| Select \| Parent` ... `To Level` | `GC/` (moved from PCGUtilsFracture) | only a random pick of the bones the operation brings in |
| `Voxel \| Select \| Expand`, `Voxel \| Select \| Contract` (2026-12-14) | `Voxel/` | each step changes only a random pick of the cells it would add / remove |

They moved here only for the shared settings; they are not general Selectors. Direction, distance and min / max
filters on these steps are deferred (TODO, see PCGUtilsDynMesh.md): they can now be written once on the shared
neighbour graph below.

### Select | Checker

A DynMesh selection decorator (Blender's Checker Deselect), built 2026-12-14. It keeps a repeating pattern of the
incoming selection and drops the rest: **Selected** elements kept, then **Deselected** dropped, repeated. **Offset**
shifts where the pattern starts; with 1 and 1, Offset 1 keeps the other half.

Selected elements that touch form a group: vertices that share an edge, edges that share a vertex, triangles that share
an edge. Each group is walked outward from its lowest element ID, and an element's place in the pattern is how many
steps it is from that start. So the result depends only on the mesh and the selection, but which half is kept is not
something to predict: flip Offset. Elements that touch nothing else selected are each their own group and are kept.

Like Expand / Contract it works as a Selection or a Selector, and Selection Domain sets the element type it works in.
The palette name leaves out "Deselect" because a selection node's name may not contain "select".

### Select | Contract: Min Thickness

Added 2026-12-15. **Min Thickness** (Contract only, 0 = off) stops a contract before any part of the selection gets
thinner than that many elements. Thin parts stop early while wide parts keep contracting by every Iteration, so a
contract can clear the wide areas without wiping out the thin bands that connect or border them.

How it works: the node first measures each element's **depth**, how many plain contract steps remove it (1 for the
outline, 2 for the ring inside it, and so on). Climbing from an element to its deepest neighbour, again and again,
ends on the ridge in the middle of the part it belongs to. A part whose ridge is R deep is about 2R elements wide,
so it may lose at most `R - ceil((Min Thickness + 1) / 2)` elements from each side, capped by Iterations. Every element
deeper than that is kept.

- The width is counted in elements (vertex rings, edge rings, triangle rows), not in distance, so on uneven
  triangulation it is approximate. A kept band is Min Thickness wide or up to two elements wider, because the middle of
  a band can be one element or two.
- Where a thin part joins a wide one, the thin part's end can still be cut back as far as the wide part contracts.
- Random contracts apply the limit after the random steps: it only ever puts elements back.

Tests: `PCGUtils.DynMesh.Contract.MinThicknessKeepsThinPartsThick`.

### Select | Change Element (➔ ●, ➔ △, ➔ ▲, ➔🦴)

Added 2026-12-15. A compact node whose only job is to convert a Selector to another element type. Its title is the
target: `➔ ●` vertices, `➔ △` edges, `➔ ▲` triangles. It evaluates its input Selector in the consumer's element type
and does nothing else; the conversion is the one every DynMesh selector with a fixed Selection Domain uses (see
Conversion above), so **Allow Partial Inclusion** (advanced) decides whether an element is selected when any of its
parts is or only when all of them are. Triangles ➔ ● gives the triangles' corners; ● read back as triangles gives
every triangle touching a selected corner.

It works as a Selector (the default) or, like the other selection operations, on a DynMesh Selection. Palette entries:
`Select | Change Element ➔ ●`, `➔ △`, `➔ ▲`.

`GC | Select | Change Element ➔🦴` (`UPCGDynMeshChangeElementToBonesSettings`) turns a DynMesh Selector into a GC bone selection. It is
`GC | Select | From DynMesh` with a compact title, and has its variants: `➔🦴 All`, `(ex)`, `(in)`.

Tests: `PCGUtils.DynMesh.ChangeElement.ConvertsToTargetType`, `.NodeTitlesAndPresets`.

## The shared neighbour graph

`FPCGUtilsAdjacency` (PCGUtilsCore, `Adjacency/PCGUtilsAdjacency.h`, 2026-12-14) is one domain's connectivity as flat
arrays: elements 0 to N - 1 and, for each, the elements it touches. A domain exports it once; the algorithms in
`PCGUtilsAdjacencyOps` then work for every domain.

| Part | Where | What |
|---|---|---|
| `FPCGUtilsAdjacency` | PCGUtilsCore | `Offsets`, `Neighbours`, optional `Boundary` bits (the element lies on the edge of its domain). `BuildFromPairs` makes it from undirected pairs. |
| `PCGUtilsAdjacencyOps::Expand` | PCGUtilsCore | Each step selects every unselected element with a selected neighbour. |
| `PCGUtilsAdjacencyOps::Contract` | PCGUtilsCore | Each step deselects every selected element with an unselected neighbour. From Boundary also deselects elements marked `Boundary`. |
| `PCGUtilsAdjacencyOps::LabelComponents` | PCGUtilsCore | Connected parts, numbered by their lowest element. |
| `Lengths` | PCGUtilsCore | Optional length per connection (`BuildFromPairs` takes one per pair). Without them every connection counts as 1. |
| `PCGUtilsAdjacencyOps::SplitIntoChains` | PCGUtilsCore | Unbranched runs between ends and junctions, plus closed rings. Every connection is in exactly one chain; the order is fixed. For turning a graph into paths. |
| `PCGUtilsAdjacencyOps::DistanceFromSeeds` | PCGUtilsCore | Shortest distance along the graph from any seed, with an optional limit and the seed each element was reached from. |
| `PCGUtilsAdjacencyOps::GroupByComponent` | PCGUtilsCore | The elements of each connected part, for running one unit of work per part. |
| `PCGUtilsWorkUnits::Run` | PCGUtilsCore (`Helpers/PCGUtilsWorkUnits.h`) | Runs one body per independent part: the first alone (a failure all would repeat is reported once), the rest in parallel. The DynMesh island executor uses it. |
| Cluster writer | PCGUtilsCore (`Data/PCGUtilsClusterInterop.h`) | `WriteVtxData`, `MakeEdgesData`, `TagVtx`, `TagEdges`: the PCGEx-compatible cluster format written in one place. Degrees are counted from the edges emitted. `GC \| Bones To Points` uses it; the voxel nav grid still writes its own. |
| Step filter | PCGUtilsCore | Expand and Contract hand each step's changes (sorted) to an optional function that may drop some. The random steps are this plus `PCGUtilsRandomSubset::Pick`. |
| `PCGUtilsDynMeshAdjacency::BuildVertexAdjacency` | PCGUtilsDynMeshCore | Mesh vertices joined by an edge. Element = vertex id. |
| `PCGVoxel::BuildCellAdjacency` | PCGUtilsVoxel | Filled cells that touch under a Connectivity (6, 18 or 26). Element = index in the grid's cells. Fills `Boundary`: a cell with an empty neighbour. |

Who uses it today:

- `Select | Expand` and `Select | Contract` on **vertices**. The result is the same as before (tested against the
  engine's vertex selection for 1 to 3 steps). Triangles and edges still call Geometry Script: its triangle rules
  treat mesh borders specially (Contract also shrinks from the mesh border, Expand has a face-neighbours-only
  mode), and they have not been restated as a graph yet.
- `Voxel | Select | Expand` and `Voxel | Select | Contract` (new).

### Voxel | Select | Expand and Voxel | Select | Contract

One node (`UPCGVoxelExpandContractSelectorSettings`), two palette entries. Pin `Seed Selectors` takes Voxel
Selectors (a general Selector wire gets its `Selector | To Voxel` node inserted); several select a cell when any of
them does. The output is a Voxel Selector.

| Setting | Default | What it does |
|---|---|---|
| Iterations | 1 | Steps, one ring of neighbouring cells each. 0 passes the seed selection through. |
| Contract | by palette entry | Shrink instead of grow. |
| Connectivity | Faces | Which filled cells are neighbours: Faces (6), Edges (18), Corners (26). |
| Contract From Surface | off | Contract only. Off: a step removes selected cells with an unselected filled neighbour, so a selection covering a whole island does not shrink. On: cells with an empty cell next to them are removed too. |
| Random | off | Each step changes only a random Count or Percent of the cells it would change. |
| Invert | off | Select every cell the result does not. |

Rules:

- Only filled cells are in the graph, so growth never crosses a gap and never selects an empty cell.
- A voxel selector is also asked about empty cells (Add patterns, Extrude). An empty cell gets the seed selectors'
  own answer, unchanged.
- The seed selection and the result are worked out once per voxel set, when the selector is prepared.

Tests: `PCGUtils.Selectors.Random.*`, `PCGUtils.Fracture.Selectors.RandomSteps`.

## Compound selectors: AND, OR, NOT

One node per selector family, all on one shared core (`Compound/PCGUtilsCompoundSelectors.h`, 2026-12-09). The
pins are hard typed: each family's node takes and puts out only its own family's selector, and the editor refuses a
wire from another family. The exception is a Selector (a spatial selector of no domain) dropped on a DynMesh, GC or
Voxel compound's pin: the matching `Selector | To` node is inserted, as on any pin of that type.

| Family | Palette entries | Node (class) | Input pin | Output |
|---|---|---|---|---|
| DynMesh | `Select \| AND`, `Select \| OR`, `Select \| NOT` | `UPCGDynMeshCompoundSelectorSettings` | `Selectors` | DynMesh Selector (or a Selection, with Candidates, in the Selection representation) |
| GC | `GC \| Select \| AND`, `OR`, `NOT` | `UPCGGeometryCollectionCompoundSelectorSettings` | `Selection` | GC Selection |
| Voxel | `Voxel \| Select \| AND`, `OR`, `NOT` | `UPCGVoxelCompoundSelectorSettings` | `Selectors` | Voxel Selector |

| Selector | `Selector \| AND`, `OR`, `NOT` | `UPCGUtilsCompoundPointSelectorSettings` | `Selectors` | Selector |

The rules every family shares:

- AND and OR take any number of selectors on their one multi-connection pin. NOT takes exactly one. Anything else
  is an error that names the node, the pin and the count, for example `Selector | NOT: NOT takes exactly one
  selector on its 'Selectors' pin; 2 are connected. Use AND or OR to combine several, then NOT the result.` and
  the node puts out nothing.
- Each input's own Invert is applied before the inputs are combined; the node's Invert (where it has one) after.
- Evaluation is lazy. Per element (DynMesh, Voxel) an element stops being asked about as soon as its answer is
  known. Per set (GC, Selector) the inputs are evaluated one after another and the rest are skipped once the whole
  result is settled (AND already empty, OR already everything). A skipped input's own errors are then not reported.
- A compound's cache identity is its mode and its inputs' identities, in order. Priority is not part of it
  (`PriorityAffectsResult()` is false): it can never change a compound's answer.

Family details:

- **DynMesh** (moved from PCGUtilsDynMesh with redirects, see below) keeps everything it had: Selection Domain,
  Invert, the Selection representation with its Candidates pin, bound compositors (a gold output when an input is
  bound), Builder parity, and the old preset indices. It tests per element in the consumer's type.
- **GC** sees each input as a bone set and combines the sets. NOT is the complement over every bone of the
  collection, clusters and root included, as an inverted GC selection is. Subtract is `AND(A, NOT(B))`.
- **Voxel** tests per cell, filled or empty. Its node has Invert and Priority.
- **Selector** combines per element of whatever domain it is converted to: each input is reduced to one answer per
  element with the To node's match rule and its own Invert first, then combined. So `Selector | AND` over two
  Selectors answers like the domain's own AND over the same two, converted. When every input has a constant answer
  (`Selector | All / None`) the compound has one too.

What the consumers do with several selectors on one pin is unchanged:

| Consumer pin | Several selectors mean |
|---|---|
| DynMesh (Realize Selection) | all must pass (AND) |
| GC (every executor's Selection pin) | union (OR), through `EvaluateAndUnion` |
| Voxel (every Selector pin) | any of them (OR) |
| Selector compound | as its mode says |

**Deprecated: `GC | Select | Logic`** (`UPCGGeometryCollectionSelectionLogicSettings`, PCGUtilsFracture). Hidden from
the palette since 2026-12-09. Saved nodes still load and run exactly as before, A/B pins, XOR and Subtract
included; they are not upgraded automatically. Rebuild with the GC compounds: Subtract is `AND(A, NOT(B))`, XOR is
`AND(OR(A, B), NOT(AND(A, B)))`.

**Redirects** (`Config/DefaultPCGUtils.ini`): the DynMesh node was `UPCGDynMeshSelectionFactoryGroupProviderSettings`
in PCGUtilsDynMesh, its data `UPCGDynMeshSelectionFactoryGroupData`, its enum
`EPCGUtilsDynMeshSelectionFactoryGroupMode`; all three redirect to the PCGUtilsSelectors names, and the enum values
(And, Or, Not) are the same. Code outside PCGUtilsSelectors that described the old group reads it through
`UPCGUtilsDynMeshSelectionFactoryData::GetCompositionLabel()` and `GetChildSelectors()`.

The Selector pin wears the same selector icon as the DynMesh and Voxel Selector pins (registered by PCGUtilsEditor);
its colour stays the neutral slate.

Tests: `PCGUtils.Selectors.Compound.*` (Selector and Voxel truth tables, NotArityError, HardTypedPins,
CacheIdentity, Redirects, Palette, DynMeshInPainterSwitch, SelectorPinIcons), `PCGUtils.Selectors.GC.Compound`,
and the DynMesh semantics, Bind and parity tests, which moved here with the node under their old names
(`PCGUtils.DynMesh.SelectorSemantics.*`, `PCGUtils.DynMesh.BindSelection.*`,
`PCGUtils.DynMesh.BuilderParity.DesignerStarBevelDeleteExtrude`, `.BoundSelectors`).

## Selector | All and Selector | None

One node (`UPCGSelectorConstantSettings`), listed twice: `Selector | All` and `Selector | None`. `Selects` (All or None, overridable) says which, and the title follows it. No input pins. Use it to switch a
selector input off and on from a graph parameter, or as a stand-in while building a graph. Invert swaps the two.

The point selector reports a constant answer (`GetConstantAnswer`), so every wrapper answers each element directly
and converts nothing to points: the To node's Conversion and match rule never apply.
What it means on each domain's pins, once converted, given how each combines selectors and treats an empty pin:

| Domain | Several selectors on a pin | All | None |
|---|---|---|---|
| Voxel | a cell is selected when **any** selects it; an unconnected pin means every cell | every cell, filled or empty | no cell: alone it really selects nothing (unlike an unconnected pin); beside others it adds nothing |
| DynMesh | an element must pass **every** selector (Realize Selection; a process takes one selector) | every vertex, edge or triangle; beside others it changes nothing | nothing; beside others nothing is left. A process given it gets an empty selection |
| GC | selections are **joined** (`EvaluateAndUnion`) | every piece (never a cluster), including pieces with no valid bounds | nothing; beside others it adds nothing |

The older `DynMesh | Selection | Constants | Always Pass / Always Fail` node did the same for DynMesh alone; it is hidden from the palette since 2026-12-17 and saved nodes still load.

Tests: `PCGUtils.Selectors.Constant.Voxel` (alone and beside In Bounds, any cell, through the node onto Voxel |
Extrude's Selector pin, the two palette entries), `.DynMesh`, `.GC`.

## Writing a new point selector

1. Derive a data class from `UPCGUtilsPointSelectorData`. Give it its settings as properties, add them in
   `AddToCrc`, do one-time work in `Prepare`, and return an operation from `CreateOperation`.
2. Derive the operation from `FPCGUtilsPointSelectorOperation` and implement `Select`: set `OutMask` to one bit
   per point. Read `Points.GetTransforms()` and `GetLocalBounds()` when that is enough. Call
   `Points.GetOrBuildPointData(Context)` only when real point data is needed (attributes, an engine or PCGEx
   filter); it is made on the first call and kept. `Select` is const and may run on several threads.
3. Derive the node from `UPCGUtilsPointSelectorProviderSettings`. Override `CreatePointSelector` (build the data
   from the node's settings and pins; call `AddDataDependency` for any pin data it holds), `GetDefaultNodeTitle`
   (`Selector | [NAME]`), the tooltip and `InputPinProperties`. Write no per-domain code and add no palette
   entries per domain: the node puts out a Selector, and the three To nodes do the rest for every selector.
4. Add the node to `PCGUtils.Palette.SearchContract` (its counts) and test it on a point set, as
   `PCGUtils.Selectors.InBounds.Points` does.

A selector in another plugin follows the same steps and depends on PCGUtilsSelectors; everything above is
exported. `SelectorEx | By Filters` in PCGUtilsPCGExInterop (PCGEx filters as a Selector) is one.

Default point data (`GetOrBuildPointData` without a builder) carries each point's transform, bounds and a `$Seed`
from its position (`PCGHelpers::ComputeSeedFromPosition`, as PCG seeds new points), so seed-based filters vary per
element. Test: `PCGUtils.Selectors.ElementPoints.Seeds`.

## Automatic conversion nodes

Dropping a wire onto a selector pin of another type can insert a node that converts it, the way PCG inserts
conversion nodes between its own types. The four selector pin types (Selector, Voxel Selector, DynMesh Selector, GC
Selection) consult a registry in PCGUtilsCore (`Conversions/PCGUtilsConversionRegistry.h`) from their
`SupportsConversionFrom` and `AddConversionNodesFrom`.

Two kinds of registration use it:

- **PCGUtilsSelectors itself** registers Selector to each domain's selector type, with the matching `Selector | To`
  node. This is what makes a Selector wire dropped on a domain pin work.
- **Another module** registers its own data to the Selector type, without PCGUtils depending on it. The interop
  plugin registers PCGEx filters to Selector, with `SelectorEx | By Filters`.

**Chains.** When nothing converts the dropped type straight into the pin's type, the registry looks for two
registrations that do it through a middle type and inserts both nodes. So a PCGEx filter dropped on a DynMesh
Selector pin gets `SelectorEx | By Filters` and then `Selector | To DynMesh`. A direct conversion always wins, and
chains are never longer than two (`FindConversionChain`, `HasConversion`).

A module registers an `FPCGUtilsConversion` at startup and unregisters its handle at shutdown:

- `FromType`: the incoming data type. `bExactFromType` limits it to that exact type; otherwise child types match
  too (exact is safer when a child type cannot be converted, as PCGEx cluster filters cannot).
- `ToType`: the selector pin type it converts to.
- `SettingsClass`: the node inserted. Its **first input pin** receives the dropped wire and its **first output
  pin** feeds the selector pin (`FPCGSubgraphHelpers::SpawnNodeAndConnect`).
- `ConfigureNode` (optional): sets up the new node before its pins are built, given the target type, so one node
  class can serve several pin types. Nothing uses it today.
- `Message`: the hint shown while dragging.

The first matching registration wins. A new selector pin type joins by adding
`PCGUTILS_DECLARE_REGISTERED_CONVERSIONS(API)` to its type info and `PCGUTILS_DEFINE_REGISTERED_CONVERSIONS(Type)`
next to its `PCG_DEFINE_TYPE_INFO`.

Tests: `PCGUtils.Selectors.Conversions.Registry` (matching, exact vs child types, refusal of an incomplete
registration, unregistering), `PCGUtils.Selectors.Conversions.AutoInsert` (for each domain: a Selector dropped on
the pin gets the To node; points with a stand-in conversion to Selector get both nodes, wired in a chain; emulating
the editor schema's drop) and `PCGUtils.Selectors.Conversions.TwoTypePins` (what the engine does with a pin of two
types, and why selector pins are not made that way).

## Domain: converting inline

Every Selector | node has a **Domain** dropdown at the top of its Settings. It saves the `Selector | To` node when you
already know where the selector goes.

| Domain | Output pin | Settings shown | Same as |
|---|---|---|---|
| Any (default) | Selector | none | today: the `Selector \| To` node is inserted when you wire it |
| Mesh (tris) ▲ | DynMesh Selector | Triangle Points, Match | `Selector \| To DynMesh`, testing triangles |
| Mesh (edges) △ | DynMesh Selector | Edge Points, Match | `Selector \| To DynMesh`, testing edges |
| Mesh (verts) ● | DynMesh Selector | none | `Selector \| To DynMesh`, testing vertices |
| GC Bones 🦴 | GC Selection | Bone Points, Match | `Selector \| To GC` |
| Voxels ■ | Voxel Selector | Cell Points | `Selector \| To Voxel` |

- **Match** and **Match Fraction** show only where an element stands as several points (Triangle or Edge Points set
  to Vertices, Bone Points set to Bounds Corners or Vertices). A hidden Match never reaches the conversion, so a
  stale value there cannot fail the node.
- **The mesh domains fix what is tested.** Mesh (tris) tests triangles whatever the consumer asks for, then converts
  the answer to the consumer's element type (the DynMesh Selection Domain, set on the wrapper). The advanced
  **Allow Partial Inclusion** says how: on, a vertex is selected when any triangle round it is; off, only when every
  one is. **Priority** (advanced) is the DynMesh Selector's Priority. `Selector | To DynMesh` instead tests whatever
  element type the consumer asks for.
- **Changing Domain changes the output pin's type.** The pin keeps its label, so a wire that the new type can still
  feed stays connected; one it cannot is reported by the graph.
- **The title carries the domain's glyph** after it ("Selector | In Bounds ▲"), the same marks the DynMesh selectors
  use. The glyphs are `PCGUtilsSelectorGlyphs` in `Selectors/PCGUtilsPointSelector.h`; the enum's display names carry
  them too, so the dropdown explains them.

Inside, the node calls the same `PCGUtilsSelectorConversions::WrapForVoxel / WrapForDynMesh / WrapForGC` the To nodes
call, so for the same settings the output is identical (same Crc). The Invert of the node is carried into the
domain's own invert flag, as always.

Tests: `PCGUtils.Selectors.InlineDomain.OutputPinAndTitle`, `.WrapsLikeTheToNode` (each mesh domain's settings and
Selection Domain; GC and Voxel Crc-equal to the To node), `.MatchFraction` (exact error when in use, ignored when
hidden).

## How a new domain joins

1. Give the domain its own selector type and pins, if it has none.
2. In the domain's module, add a conversion struct and one public function that fills an `FPCGUtilsElementPoints`
   (one `BeginElement` per element, then its points; set `Match` and `MatchFraction`). It may call
   `SetPointDataBuilder` to make its points carry attributes; none of the three does today.
3. In PCGUtilsSelectors, add a wrapper deriving from the domain's selector class, a `Selector | To [Domain]` node
   deriving from `UPCGUtilsSelectorConversionSettings` that holds the conversion struct, and its registration in
   `PCGUtilsSelectorConversions::RegisterConversions`. No existing selector node changes.

Tests: `PCGUtils.Selectors.*` (element points, In Bounds on points, each wrapper, the node, All / None per domain),
`PCGUtils.Selectors.VoxelCompare.*` for Voxel | Select | Numeric Compare and Bool Compare, and `PCGUtils.Voxel.SelectorPin.*` for the
optional Selector pin of Voxel | Extrude, Compress and Offset Surface (`Docs/PCGUtilsVoxel.md`, 4p).

## Debugging selections and Builders

DynMesh Selection data, DynMesh Selectors and Builders show in the editor with A (inspect: data viewport plus a
Summary and an Elements table) and D (debug: drawn in the level). Bound Selectors (a topology node's Result pin) are
gold and are drawn on the meshes they came with; rule Selectors stay yellow and show a summary of their rule.
**Select | Bind** binds any DynMesh rule Selector to a mesh or Builder so it can be inspected; AND / OR / NOT and the
Selector decorators stay bound when fed a bound Selector. A bound Selector selects exactly what its rule selects. See
`Docs/PCGUtilsDynMesh.md`, "Debugging selections and Builders".

## The Selected output

Every DynMesh process node with a Selector input has a gold **Selected** output (2026-12-09), last among its pins:
the Selector it received, bound (as by Select | Bind) to the data on its main input. Inspect it, or wire it into a
Debug node, to see exactly what the node worked on. Wire it into the next node's Selector to work on the same
elements. It lives in the process base (`UPCGUtilsDynMeshProcessBaseSettings::SelectedOutput`, a
`FPCGUtilsDynMeshSelectorOutputSettings` with an optional Tag), so every process node gets it without code of its own.
The base element emits it in `PostExecuteInternal`, whichever executor ran.

- **Bound to the input.** The Selector was evaluated on the input, so that is what it is bound to: the meshes, a
  selection's mesh, or the Builders on the main input. Like every bound Selector, a consumer evaluates the rule on the
  mesh it is handed. Used after a node that changed the mesh, it selects what the rule selects there.
- **Selection inputs.** For a DynMesh Selection input the node used the selection intersected with the Selector.
  Selected carries only the Selector, bound to that selection's mesh, not the intersection.
- **No Selector, nothing emitted.** Downstream that reads as no Selector (the whole mesh), which is what the node used.
- **Cost.** Binding evaluates nothing. Unwired, the output costs one small object per execution and no geometry work.
- **Which nodes.** Nodes whose `InputPinProperties` include the Selector pin. **DynMesh | Separate Selection** already
  has an output named Selected (the separated mesh) and so does not offer it (`OffersSelectedOutput`).
- **Defaults.** Off for new nodes (2026-12-10): it only means something once a Selector is wired, so you turn it on
  when you want it. It was on by default from 2026-12-09. The base's `Serialize` puts back what the save never wrote,
  before saved properties are read, for real loads only (never duplication or undo): nodes saved before
  `FPCGUtilsCustomVersion::SelectorOutputsOnByDefault` load with it off, nodes saved from then until
  `SelectorOutputsMeaningfulDefaults` load with it on, so no saved node's pin list changes. Rule for the library: a new
  node shows at most one bound Selector output, and only when its output is a meaningful new region (a topology node's
  **Result**: Extrude, Inset, Bevel, Extrude To Paths, Fill Holes; not Subdivide). See `Docs/PCGUtilsDynMesh.md`,
  "Processes that produce topology".

Why every node rather than only when the Selector input is wired: PCG 5.8 rebuilds a node's pins from its settings
(`UPCGNode::UpdatePins` calls `OutputPinProperties`). Nodes with dynamic pins are refreshed again when an edge
changes (`PropagateDynamicPinTypes`), so an output that follows an input wire is technically possible: the settings
can read their node's pins. But unwiring the Selector would then delete the Selected pin and its downstream wires.
So the pin follows the setting only.

Coverage: `PCGUtils.DynMesh.SelectedOutput.*` (every process class, binding, Builder chains through Selected, saved
nodes keep their pins, unwired Result does no work) and `PCGUtils.DynMesh.Visualization.BoundSelectorWireframe`.
