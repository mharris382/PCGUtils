# DynMesh | Subdivide

Status: built 2026-12-09, covered by `PCGUtils.DynMesh.Subdivide.*` headless tests, not yet seen in a live editor.

Makes a mesh denser. Pick how with **Method**:

| Method | What it does | Runs in a cooked game |
|---|---|---|
| Uniform (default) | Splits every triangle into flat smaller ones. The shape does not change. | Yes |
| PN Triangles | Splits like Uniform, then bends the new triangles into a smooth curve through the old corners. | Yes |
| Selective | Splits only the selected triangles, and fans the triangles next to them so the mesh stays closed. | Yes |
| Catmull-Clark | Smooth subdivision of the PolyGroup "cage": each PolyGroup is one polygon (usually a quad). Modeling Mode's SubD tool. | No (editor only) |
| Loop | Smooth subdivision of the triangles themselves. | No (editor only) |

Catmull-Clark and Loop use OpenSubdiv through an editor-only engine module. In a cooked game they stop the node with
one error telling you to use Uniform, PN Triangles or Selective.

Files: `Source/PCGUtilsDynMesh/Public/Elements/Topology/PCGDynMeshSubdivide.h`,
`Private/Elements/Topology/PCGDynMeshSubdivide.cpp`, tests in `Private/Tests/PCGUtilsDynMeshSubdivideTests.cpp`.

## Level

How much to subdivide. At least 1.

| Method | Level means | One triangle becomes |
|---|---|---|
| Uniform, PN Triangles | new vertices on each edge | (Level + 1)^2: 4, 9, 16, ... |
| Selective | new vertices on each edge, filled with rings | 6 at level 1, 13 at level 2 |
| Loop | passes | 4^Level |
| Catmull-Clark | passes | each polygon becomes 4^Level quads (two triangles each) |

Catmull-Clark and Loop allow at most 6 passes (each one makes four times the faces). Chain two nodes for more.

## Settings

| Setting | Used by | Default | Meaning |
|---|---|---|---|
| Method | all | Uniform | See above. |
| Level | all | 1 | See above. |
| Recompute Normals | PN Triangles | on | Normals from the curved surface; off keeps interpolated normals. |
| PolyGroup Layer | Catmull-Clark | None | Which PolyGroups are the cage polygons. None uses the default PolyGroups; a name uses that extended layer. A missing name is an error that lists the layers the mesh has. |
| Smooth | Catmull-Clark | on | Off splits the cage the same way but keeps the shape (OpenSubdiv's Bilinear scheme). |
| Boundary | Catmull-Clark, Loop | Sharp Corners | Whether corners of open edges stay put or get rounded. |
| Normals | Catmull-Clark, Loop | Interpolated | Interpolate the input normals (keeps hard edges) or recompute them. |
| New PolyGroups | Catmull-Clark, Loop | off | Give every output polygon its own PolyGroup. |

Plus the topology base's settings: the Result pin and result PolyGroup, and Mesh Stats.

## Selections

Selections are in faces (other domains are converted).

- **Selective** splits exactly the selected triangles and fans their neighbours, so any selection works and nothing
  cracks.
- **Uniform, PN Triangles, Catmull-Clark and Loop** split every edge of the faces they work on. If a selected face
  shared an edge with an unselected one, that edge would be split on one side only and leave a crack. So these
  methods take the whole mesh, or a selection made of **whole parts** (no selected face shares an edge with an
  unselected one; for example one of several separate pieces). Any other selection is subdivided with **Selective**
  instead, with a warning that names the method, how many edges are shared, and that PN, Catmull-Clark and Loop lose
  their smoothing in that case (2026-12-10; it was an error before, so a Selector on the default Uniform method never
  worked). It never cracks.

The subdivided faces are the result (result PolyGroup layer). The **Result pin is off by default** (2026-12-10): the
result is the faces the node was given, subdivided, so the pin says nothing the Selector does not. Turn on Output
Result Selector to get it. Nodes saved on 2026-12-09 or 2026-12-10 before this change keep the pin.

## Catmull-Clark needs a cage

Every PolyGroup must be one polygon: one boundary loop with at least three corners. A closed part that is all one
group, a ring-shaped group, or a group with fewer than three corners is refused, with the exact reason. Builder |
Box's per-side groups are a good cage; a mesh with one group everywhere is not.

## What is kept

UV channels, normals, vertex colours, material IDs, default PolyGroups, extended PolyGroup layers and weight layers
are carried to the new faces, with their names, for every method (`AttributesPreserved` test). PCG metadata, tags and
the target actor are kept by the process base.

Notes on how: OpenSubdiv's result drops the names of extended PolyGroup and weight layers, so the node puts them back
by index. For a whole-part selection the node subdivides a copy of the parts and appends it, which copies attributes by
index; default PolyGroup IDs on those parts may be renumbered by the append. Skin weights and morph targets are carried
by the engine operators but are not tested here.

## Builders

Uniform, PN Triangles, Selective and Loop decorate Builders (the result equals realizing first; tested). Catmull-Clark
does too in the editor, but that path is not tested.

## Creases (not built)

Catmull-Clark and Loop smooth every edge; there is no way to keep an edge sharp yet. What adding it would take, from
reading the engine (UE 5.8):

- OpenSubdiv supports it: `Far::TopologyDescriptor` has `numCreases`, `creaseVertexIndexPairs`, `creaseWeights`
  (edge sharpness, 0 smooth to 10 infinitely sharp) and `numCorners`, `cornerVertexIndices`, `cornerWeights`
  (`Engine/Source/ThirdParty/OpenSubdiv/Deploy/OpenSubdiv-3.7.0/include/opensubdiv/far/topologyDescriptor.h`,
  lines 40 to 46). `Sdc::Options::SetCreasingMethod` picks uniform or Chaikin creases (`sdc/options.h`, line 87).
- Modeling's `FSubdividePoly` never fills those fields: it builds the descriptor inside `ComputeTopologySubdivision`
  (`Engine/Plugins/Runtime/MeshModelingToolset/Source/ModelingComponentsEditorOnly/Private/Operations/SubdividePoly.cpp`,
  descriptor at line 661, boundary option at 702, scheme at 707 to 713, refiner created at 717) and keeps the refiner
  behind a private `RefinerImpl` (`Public/Operations/SubdividePoly.h`, lines 124 and 132). So creases cannot be
  added from outside; it would mean our own copy of that code with the crease arrays filled in. For Catmull-Clark the
  descriptor's vertices are the cage's corners, so crease pairs would be pairs of corner indices along group edges.
- Linking is not the problem: the OpenSubdiv module is a plain external library (`Engine/Source/ThirdParty/OpenSubdiv/OpenSubdiv.Build.cs`),
  available on Windows, Mac and Linux with no editor restriction, and a Runtime module already links it
  (`Plugins/Runtime/USDCore/Source/USDUtilities/USDUtilities.Build.cs`, line 41). Our own copy could therefore
  also make Catmull-Clark and Loop run in cooked games. Only Release libraries are shipped (`osdCPU.lib`, no `_d`).
- Authoring options, in order of effort: hard normal edges become creases (no new settings); a PolyGroup layer
  boundary becomes a crease; an edge selection on a Crease pin with a sharpness value; a named weight layer for
  per-vertex corner sharpness.

## Try first in the editor

1. Builder | Box, then Subdivide Catmull-Clark Level 2: a rounded cube. Turn Smooth off: a dense cube.
2. A grid with a Select | In Bounds in the middle into Selective: only the middle gets dense, and the mesh stays
   closed. Switch to Uniform: the same result, with a warning that it fell back to Selective.
3. Turn on Output Result Selector and check the Result pin selects the new faces.
