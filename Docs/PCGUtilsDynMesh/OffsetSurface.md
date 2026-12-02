# DynMesh | Offset Surface

Built 2026-11-30 at the designer's request: the mesh counterpart of `Voxel | Offset Surface`, with the same
`Directions` flags and `Amount Scale`. Source: `Elements/Deform/PCGDynMeshOffsetSurface.*` in `PCGUtilsDynMesh`.

## What it does

Every vertex moves along its outward normal. A positive `Amount` grows the mesh and a negative one shrinks it.
Topology, UVs, vertex colors, materials and PolyGroups stay as they were; only vertex positions change, plus normals
when `Recompute Normals` is on. The output is the input, mutated: `@Data` and every other metadata domain, tags and
the target actor are kept.

Input: DynMesh, DynMesh Selection or (with constant settings) a DynMesh Builder, plus the optional `Selector`. With a
selection, only the selected vertices move. Their direction still comes from every face around them, selected or
not, so selecting the top of a box and growing it moves the top corners outward on all three axes. Use `Directions`
to keep the top from widening.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `Amount` | 10 (`@Data` attribute `OffsetAmount`) | Distance in mesh units. Positive grows, negative shrinks. Input shorthand: a constant, or one number per input read from `@Data` (Integer32, Integer64, Float or Double). Required on every input in `@Data` mode; a missing or non-numeric value fails that input with an error and the constant is not used instead. |
| `Directions` | all six | +X, -X, +Y, -Y, +Z, -Z, as in the voxel node (same flag names and bit values; the enum is `EPCGUtilsDynMeshOffsetDirections`, because DynMesh does not depend on the voxel module). A vertex keeps the part of its offset along an axis only if the side its surface faces on that axis is on. +Z alone raises the top of a box, or lowers it with a negative Amount. The flags name the faces, not the direction of movement, as in the voxel node. |
| `Amount Scale` | (1, 1, 1) (`@Data` attribute `AmountScale`) | Multiplies the offset per axis. (1, 1, 0) leaves heights alone and a negative axis flips the offset along that axis. Input shorthand: a constant, or per input from `@Data` as a Vector (or a number used on all three axes). |
| `Mode` | Parallel Faces | **Parallel Faces**: a shell offset. Each vertex moves along the angle-weighted average of its faces' normals, lengthened so that each of those faces ends up `Amount` away and parallel to where it was. This is the engine's `SelectionTriNormalsAngleWeightedAdjusted` formula from `FOffsetMeshRegion`, the one `Extrude Faces`' Per Face Normal uses. A box grown by 10 is a box 20 bigger with square corners, which is the closest match to the voxel node's box offset. **Vertex Normals**: each vertex moves `Amount` along its angle-weighted vertex normal (unit length). Corners round off and faces tilt. |
| `Max Corner Stretch` (advanced) | 4 | Parallel Faces only. The longest push, as a multiple of Amount, used to keep faces parallel. A box corner needs 1.73 and a sharp fold needs more. Past the cap, those faces end up nearer than Amount. Must be 1 or more; a lower value is an error. |
| `Treat Coincident As One` | on | Vertices at the same position share one offset, worked out from the faces around all of them. Without this, a mesh with split vertices along its hard edges (a flat-shaded box, an imported mesh) tears open: each copy moves along its own face only. With a selection, a coincident group moves when any of its vertices is selected. |
| `Coincident Tolerance` (advanced) | 0.001 | Vertices closer than this, in mesh units, count as coincident. 0 means the exact same position. Must be 0 or more. |
| `Recompute Normals` | on | Recomputes the normal overlay on the triangles around moved vertices (hard edges stay hard), and per-vertex normals if the mesh has them. |
| `Mesh Stats` (group) | all off | Inline `DynMesh \| Properties` writes to `@Data`, as on other process nodes. |

**Axes.** The axes are the mesh's own coordinate space. DynMesh data is target-actor-local by convention, so on a
rotated actor +Z is the actor's up, not world up. Use `DynMesh | To World` first if you want world axes.

## How it differs from the voxel node

- No cells. The offset is continuous, so there are no Units, layers or part cells, and no Removed/Added Cells or
  Split Inner Corners.
- No compression and no Max Cells.
- No thinness clamp. **A shrink larger than the mesh's local thickness turns that part inside out**: the opposite
  faces pass through each other and the triangles flip. Nothing detects or prevents this.
- Amount and Amount Scale are one value per input (`@Data`), not per point. Vertex weight maps are not read.

## Limits

- Vertices only move. Nothing is added or removed, so a grown concave corner can overlap itself. An inside corner
  grown with Parallel Faces pushes its vertex inward along the diagonal, which is correct for a box offset, but
  sharp concave folds past `Max Corner Stretch` fall short.
- Where opposite faces share coincident vertices (a zero-thickness double-sided sheet with both sides welded by
  position), the normals cancel and those vertices do not move.
- Open boundaries are offset like any other vertex, along the faces they have.

## Tests

`PCGUtils.DynMesh.OffsetSurface.*` (`Private/Tests/PCGUtilsDynMeshOffsetSurfaceTests.cpp`): growing a box by 10 gives an exact
box offset (square corners, flat faces, same counts), and Vertex Normals moves a corner along the diagonal; +Z only
(grow and shrink), Amount Scale (1, 1, 0) and (1, 1, -1); a negative Amount shrinks; a vertex selection moves only
the selected vertices; a 24-vertex split box stays closed with Treat Coincident As One on and opens with it off;
`@Data` Amount is read and a missing attribute is an error; a Max Corner Stretch below 1 is an error; `@Data` and tags
survive.
