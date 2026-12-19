# Mesh Repair

`Select | Mesh Issues` locates problematic faces without changing the mesh. `DynMesh | Repair Mesh` repairs
small affected patches, and optionally removes redundant planar topology. Neither operation performs a global remesh.

## Checks

- **Intersections**: select both faces of each crossing or positive-area coplanar overlap, including folded
  neighbours that share vertices or an edge. Normal contact along a common boundary is excluded. Disconnected,
  geometrically coincident seam edges also count as normal contact when no face interiors overlap.
- **Degenerate Triangles**: select faces at or below **Minimum Area**. On by default.
- **Sliver Triangles**: select faces below **Minimum Quality**, including long-edged needles with appreciable area.
  Quality is `4 * sqrt(3) * area / sum(squared edge lengths)`: 1 for an equilateral triangle, approaching 0 as
  it collapses. Off by default because some thin faces are intentional. Try 0.01 first.

Intersection Tolerance and Planarity Tolerance are mesh-local distances; Minimum Area uses squared mesh-local
units. Normal Unreal meshes use centimetres. Thresholds support constant values and strict per-input `@Data`
attributes. Missing or mistyped attributes produce a graph error; they never silently use the constant.

## Inspect before repairing

Set `Select | Mesh Issues` to **Selection** representation and connect the mesh to **Candidates** to inspect
the detected triangle cluster. **Selector** representation produces the same predicate for another node's
Selector pin. Face membership adapts to vertex and edge consumers; inversion uses the shared selector rules.

For the first repair attempt, connect the whole mesh directly to Repair Mesh. A Selection or Selector is a hard
limit on edited faces. A narrowly selected set of bad faces may not include enough surrounding faces to repair
the patch. Expand that selection upstream if needed, or repair the whole mesh: only detected problem patches
are touched unless Planar Cleanup is enabled.

## Repair behaviour

Related intersections and adjacent bad faces form one repair cluster. The node tries its boundary first, then
up to **Maximum Expansion Rings** neighbouring rings (default 2), limited by **Maximum Patch Triangles** (256)
and any input selection. A successful patch must have one simple boundary and stay within **Planarity
Tolerance** (default 0.1) of its boundary plane. Its interior is retriangulated using the existing boundary
vertices. No boundary vertices move and no replacement vertices are added. Unused interior vertices are removed.

Each candidate is made on a copy. It is accepted only if the result retains the exact original mesh boundary
edges, has valid mesh/overlay structure, introduces no intersection involving the new faces, and leaves none of
the requested defects on the replacement faces. Unrelated triangles and their attributes remain unchanged.

**Preserve Attribute Seams**, **Preserve Materials**, and **Preserve Polygroups** default on. Internal UV,
normal, tangent and colour seams can therefore prevent a patch from being replaced. Material and group boundaries
are protected independently, including extended PolyGroup layers. Fully populated overlays retain their boundary
samples; entirely unset layers stay unset. Partially populated layers cause the patch to be skipped. New faces
interpolate their interior attribute values from the retained boundary corners; removal of interior vertices can
therefore change a nonlinear UV/color field inside the patch. Disabling a preservation option permits that kind
of boundary to be replaced. Material/group values then come from the lowest-ID source face of the patch.

The **Out** pin normally emits the repaired DynMesh, preserving PCG tags, metadata, materials and target actor
through the shared process executor. **Unresolved** always emits a Selection tied to that result, including an
empty selection when all requested issues were resolved. Enabling the inherited **Output Selection Data** makes
Out emit the same unresolved selection rather than bare mesh data. Unsafe patches remain unchanged and produce
a graph warning when detected issues remain. This node does not offer deferred Builder processing because its
Unresolved companion is tied to a concrete mesh.

This is a conservative repair for nearly planar surface defects, not a general reconstruction of intersecting
closed solids. Curved patches, intersecting independent surfaces, multiple boundary loops and ambiguous
boundaries can remain unresolved. A screenshot cannot establish which case a real mesh contains.

## Planar Cleanup

**Planar Cleanup** is separate and off by default. It uses the existing PCGUtils planar dissolve algorithm to
remove redundant interior topology from planar regions, with the preservation switches and **Planar Angle**
(default 0.1 degrees). It can affect the entire supplied mesh/selection, even where no defect was detected.
The pass is accepted only if the original boundary edges remain exact and the result has no intersections or
collapsed faces. Existing unresolved intersections therefore block this extra pass. To remove thin but valid
coplanar faces, enable Sliver Triangles; use Planar Cleanup when broader removal of redundant flat topology is
also desired.

## Cleanup steps (2026-12-18)

The **Cleanup** group holds Geometry Script's `MeshRepairFunctions` as optional steps. All are off by default, so a
saved node behaves as before. The steps that are on run **after** the patch repair and Planar Cleanup, in this
order, each with the engine function's own options:

| Step | Geometry Script function | Options |
| --- | --- | --- |
| Snap Open Boundaries | Snap Mesh Open Boundaries | `Snap Options`: Tolerance, Snap To Edges, Max Iterations |
| Resolve T-Junctions | Resolve Mesh T-Junctions | `T-Junction Options`: Tolerance |
| Weld Edges | Weld Mesh Edges | `Weld Options`: Tolerance, Only Unique Pairs |
| Split Bowties | Split Mesh Bowties | `Mesh Bowties`, `Attribute Bowties` |
| Repair Degenerate Geometry | Repair Mesh Degenerate Geometry | `Degenerate Options`: Mode, Min Triangle Area, Min Edge Length, Compact On Completion |
| Remove Small Components | Remove Small Connected Islands | `Small Component Options`: Min Volume, Min Area, Min Triangle Count |
| Remove Hidden Triangles | Remove Hidden Triangles | `Hidden Triangle Options`: Method, Samples Per Triangle, Shrink Selection, Winding Iso Value, Rays Per Sample, Normal Offset, Compact Result |
| Remove Unused Vertices | Remove Unused Vertices | none |
| Compact Mesh | Compact Mesh | none |

The steps always process the **whole mesh**. A Selection or Selector limits the patch repair only; with one
connected and a step on, the node says so in a warning. They are not conservative like the patch repair: Weld Edges
joins parts that only touch, Repair Degenerate Geometry may move or remove boundary vertices, and the Remove steps
delete geometry.

Compaction is done once, at the end, whether it is asked for by Compact Mesh, Compact On Completion or Compact
Result. **Unresolved** follows the cleaned mesh: triangles a step deleted leave it, and the rest are renumbered with
the compaction.

Left with their own nodes: filling holes is `DynMesh | Fill Holes` (Fill All Mesh Holes' fill types and more), and
welding vertices by distance is `DynMesh | Merge by Distance`. Weld Edges here is Geometry Script's edge weld, which
only joins matching open edges. Select Hidden Triangles From Outside is not exposed.

## Verification

Native coverage is under `PCGUtils.DynMesh.RepairMesh`: coplanar/folded and 3D crossings, split boundary contact,
collapsed and long-edged sliver detection, local repair with boundary/overlay retention, selection and planarity
limits, material protection, optional planar cleanup, selector domain adaptation/cache identity, and the PCG
Selector-to-Repair Mesh pipeline. The Cleanup steps are under `PCGUtils.DynMesh.RepairModes`: defaults off, weld of a
cube of loose triangles to 8 vertices, small island removal and compaction, unused vertices, bowties, a cube hidden
inside a cube, and Unresolved staying bound to the cleaned mesh. Synthetic fixtures do not establish the result on the mesh shown in a screenshot.
