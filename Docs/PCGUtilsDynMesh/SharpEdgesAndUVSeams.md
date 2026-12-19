# DynMesh | Set / Clear Sharp Edges, Set / Clear UV Seams

Status: built 2026-12-09. Covered by the `PCGUtils.DynMesh.EdgeSeams.*` headless tests. Not yet seen in a live editor.

One node with four palette entries:

| Palette entry | Target | Operation | What it does to the chosen edges |
|---|---|---|---|
| `DynMesh \| Set Sharp Edges` | Sharp Edges | Set | Splits the normal overlay, then recomputes the normals there, so the two faces shade separately (hard edge). |
| `DynMesh \| Clear Sharp Edges` | Sharp Edges | Clear | Welds the normal overlay, then recomputes the normals there, so the faces shade smoothly across the edge. |
| `DynMesh \| Set UV Seams` | UV Seams | Set | Splits the chosen UV channel along the edges. UV values are not changed. |
| `DynMesh \| Clear UV Seams` | UV Seams | Clear | Welds the chosen UV channel across the edges. Where the two sides had different UVs, the merged element keeps one side's value. |

Every palette entry shows only its own settings. Changing Target or Operation in Details turns the node into another
entry; the title follows.

Files:

| What | Where |
|---|---|
| Node | `Source/PCGUtilsDynMesh/Public/Elements/Attributes/PCGDynMeshEdgeSeams.h`, `Private/Elements/Attributes/PCGDynMeshEdgeSeams.cpp` |
| Tests | `Source/PCGUtilsDynMesh/Private/Tests/PCGUtilsDynMeshEdgeSeamsTests.cpp` |

## Engine APIs used

No custom seam code. `FDynamicMeshEditor::CreateSeamsAtEdges` and `RemoveSeamsAtEdges` (`DynamicMeshEditor.h`) do the
split and the weld on any float overlay: the primary normal overlay or a UV layer. After a normal change,
`FMeshNormals::RecomputeOverlayElementNormals` recomputes every normal element at the changed edges' end vertices, so
a welded edge gets an averaged normal and a split one gets per-side normals. A mesh with no normals first gets
per-vertex normals (`FMeshNormals::InitializeOverlayToPerVertexNormals`). That is the same smooth start Geometry
Script uses.

Tangents are not recomputed. Run **DynMesh | Compute Tangents** afterwards if a normal-mapped material uses the mesh.

## Which edges

- **No Selector, no selection input:** every edge.
- **Edge selection:** those edges.
- **Face selection** (Blender's Shade Flat / Shade Smooth): **Set** uses every edge of the selected faces, the outline
  included. **Clear** uses only edges whose two faces are both selected, so the outline of the selection keeps
  whatever it had. A PolyGroup face selection means every triangle of those groups.
- **Vertex selection:** edges whose two ends are both selected.

The Selector input is evaluated in **Edges** by default (Selections > Selector Domain). A face
rule such as By Normal then picks the edges of the matching faces, as the Selector's own domain conversion does.

**Angle Threshold** (optional, off by default) filters the chosen edges by the angle between their two faces:

- **Clear** keeps edges flatter than the threshold, so creases stay sharp.
- **Set** keeps edges at least that sharp. This is Blender's auto smooth.

An open edge has one face and no angle, so the filter drops it. The threshold must be 0 to 180 degrees. Any other
value is an error naming the value, and the input is not emitted.

A UV channel the mesh does not have is an error naming the channel and the valid range. The input is not emitted.

## Recipe: make Disc -> Extrude shade like Builder | Cylinder

Builder | Disc -> Extrude gives a side wall that is sharp at every vertical edge (each quad has its own normals).
Builder | Cylinder has a smooth wall and sharp rims. Either of these makes the first match the second:

1. **Clear Sharp Edges** with **Angle Threshold** on at 60 and no Selector. The vertical edges between wall quads
   (22.5 degrees apart on the Disc's default 16 sides) are cleared. The rim edges (90 degrees) stay sharp.
2. **Clear Sharp Edges** with a Selector that picks only the vertical side edges: **Select | By Normal**,
   Selection Domain **Edges**, Reference Direction (0, 0, 1), Comparison **Less or Equal**, Unsigned on, value
   **0.1**. An edge's normal is the average of its two faces' normals. A vertical wall edge has a horizontal normal
   (|dot Z| about 0). A rim edge's normal is 45 degrees up or down (|dot Z| about 0.7). Cap edges point straight up
   (1). So only the vertical wall edges pass.

Both give the cylinder's look: 0 of the vertical edges sharp, every rim edge sharp, every wall normal radial. The test
checks each one as a realised node and as a Builder chain, and checks that the two agree
(`PCGUtils.DynMesh.EdgeSeams.DiscExtrudeShadesLikeCylinder`).

## Normals target (2026-12-18)

`Target` **Normals** turns the node into Geometry Script's normals functions, chosen by `Normals Mode`. The palette
has one entry per mode: `DynMesh | Recompute Normals`, `Flip Normals`, `Auto Repair Normals`, `Set Per Vertex
Normals`, `Set Per Face Normals`, `Compute Split Normals` and `Discard Tangents`. `Operation`, `UV Channel` and
`Angle Threshold` are not read by this target.

- **Recompute** (Recompute Normals): new values for the normals the mesh has; its sharp edges stay. `Calculate
  Options` weights each face by its corner angle and/or area. A mesh with no normals gets per-vertex normals. With a
  Selection or Selector it is Recompute Normals For Mesh Selection: a vertex or edge selection recomputes the normals
  at those vertices, a face selection those of the faces.
- **Flip** (Flip Normals): reverses the triangles and negates their normals. With a Selection or Selector only the
  selected triangles (Flip Triangle Selection Normals). `Flip Triangle Orientation` and `Flip Normal Direction`
  choose either half; both are on by default.
- **Auto Repair** (Auto Repair Normals): makes each connected part consistently oriented, then facing outward.
- **Per Vertex** (Set Mesh To Per Vertex Normals): one smooth normal per vertex, no sharp edges.
- **Per Face** (Set Mesh To Facet Normals): every triangle flat shaded.
- **Compute Split** (Compute Split Normals): rebuilds the sharp edges from `Split Options` (edges whose faces meet at
  more than `Opening Angle Deg`, and/or the borders of the PolyGroups in `Group Layer`), then recomputes with
  `Calculate Options`. The difference from Set Sharp Edges with an Angle Threshold: this replaces every sharp edge
  the mesh had; Set Sharp Edges only adds to them.
- **Discard Tangents** (Discard Tangents): removes the tangent overlays. `DynMesh | Compute Tangents` makes them.

Auto Repair, Per Vertex, Per Face, Compute Split and Discard Tangents always process the whole mesh. Given a Selection
or Selector they warn and ignore it. An Opening Angle Deg outside 0 to 180, or an extended Group Layer the mesh does
not have, is an error naming the value, and the input is not emitted. Coverage: `PCGUtils.DynMesh.NormalsModes`.

## Pins and outputs

`In` (DynMesh, DynMesh Selection or Builder), then `Selector` (optional). `Out` is the input, mutated: attributes,
@Data and tags are kept. `Selected` (on by default) is the Selector it used, bound to its input (see
`Docs/PCGUtilsSelectors.md`, "The Selected output").

The node supports Builder chains: a Builder in gives a Builder out, with the same result once realised
(`PCGUtils.DynMesh.BuilderParity.Sweep` includes it).
