# DynMesh | Offset Surface

Built 2026-11-30 at the designer's request: the mesh counterpart of `Voxel | Offset Surface`, with the same
`Directions` flags and `Amount Scale`. Source: `Elements/Deform/PCGDynMeshOffsetSurface.*` in `PCGUtilsDynMesh`.

## What it does

Every vertex moves along its outward normal. A positive `Amount` grows the mesh and a negative one shrinks it.
Topology, UVs, vertex colors, materials and PolyGroups stay as they were; only vertex positions change, plus normals
when `Recompute Normals` is on. The output is the input, mutated: `@Data` and every other metadata domain, tags and
the target actor are kept.

Input: DynMesh, DynMesh Selection, a Geometry Collection (see below) or (with constant settings) a DynMesh Builder, plus the optional `Selector`. With a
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
| `Surface` | All | Which faces move, on a mesh made of fractured pieces: **All**, **Original Surface** (what the source had before it was fractured) or **Cut Faces**. With a Selection or Selector too, only faces both choose move. |
| `Internal Faces Layer Name` | `GeometryCollectionInternalFaces` | Shown when Surface is not All. The PolyGroup layer that marks the faces: 1 original, 2 cut. Required then; an input without it is an error. A GC's pieces always have it, and `GC \| To DynMesh` writes it with Tag Internal Faces on. |
| `Unmoved Faces` | Follow | Parallel Faces only, and only when some faces do not move. **Follow**: the rim of the moved faces moves with every face around it, so the faces next to it tilt. **Keep Their Planes**: the rim slides along those faces until the moved ones are Amount away, so they only get longer or shorter. |
| `Plane Tolerance` (advanced) | 15 degrees | Keep Their Planes: unmoved faces around a vertex closer in direction than this count as one plane, so the bumps of a noisy cut do not pin the rim. Above 0 and below 90. |
| `Max Corner Stretch` (advanced) | 4 | Parallel Faces only. The longest push, as a multiple of Amount, used to keep faces parallel. A box corner needs 1.73 and a sharp fold needs more. Past the cap, those faces end up nearer than Amount. Must be 1 or more; a lower value is an error. |
| `Treat Coincident As One` | on | Vertices at the same position share one offset, worked out from the faces around all of them. Without this, a mesh with split vertices along its hard edges (a flat-shaded box, an imported mesh) tears open: each copy moves along its own face only. With a selection, a coincident group moves when any of its vertices is selected. |
| `Coincident Tolerance` (advanced) | 0.001 | Vertices closer than this, in mesh units, count as coincident. 0 means the exact same position. Must be 0 or more. |
| `Recompute Normals` | on | Recomputes the normal overlay on the triangles around moved vertices (hard edges stay hard), and per-vertex normals if the mesh has them. |
| `Mesh Stats` (group) | all off | Inline `DynMesh \| Properties` writes to `@Data`, as on other process nodes. |

**Axes.** The axes are the mesh's own coordinate space. DynMesh data is target-actor-local by convention, so on a
rotated actor +Z is the actor's up, not world up. Use `DynMesh | To World` first if you want world axes.

## On a Geometry Collection (2026-12-16)

A GC on the main pin gives a GC out, with each piece offset on its own ([Mesh nodes on Geometry
Collections](PieceInputs.md)). GC Selectors on the Selector pin choose the pieces: to leave out the grout, use
`GC | Select | Grout` inverted.

The palette entry **`DynMesh | Offset Original Surface`** is the same node set up for this: Surface is Original Surface
and Unmoved Faces is Keep Their Planes.

- **Bricks in a wall.** Use that entry, with Amount in `@Data` mode and an `OffsetAmount` attribute on the bones. Each
  brick's front moves by its own amount and the bricks keep their width. On a corner brick both outer faces move.
- **A gap between pieces.** Surface Cut Faces, Keep Their Planes and a negative Amount shrinks every piece away from its
  neighbours and leaves the outside where it was.
- **Amount per fracture result.** Any attribute a fracture writes can be the amount or feed it, such as Distance To
  Center from Fracture | Radial.

Original Surface means the surface of what was fractured, not what is visible now: a piece uncovered by removing its
neighbour still shows cut faces. Where the source was curved or bumpy, its original surface moves as one shell. UVs do
not change, so the faces that get longer stretch theirs. Normals are always recomputed on a GC.

**Keep Their Planes in detail.** A vertex with only moving faces around it goes to where every one of them is its distance
away. Follow's average falls short of that at a corner of unequal faces (by 6% of Amount on the irregular pieces in the
tests), so Keep Their Planes is also the exact choice when every face moves. On the rim, the planes of the unmoved faces leave a plane, a line or nothing to move in; within that the shortest move that puts the
moving faces their distance away is used, up to Max Corner Stretch times that distance. With unmoved faces in three
directions the vertex stays. Where an unmoved face lies in the same plane as a moving one (half of a flat top, say),
their shared vertices stay and the moved part gets a slope at its edge. Directions and Amount Scale set each face's
distance; on a slanted face that is the share of its direction that lies on the chosen axes.

## How it differs from the voxel node

- No cells. The offset is continuous, so there are no Units, layers or part cells, and no Removed/Added Cells or
  Split Inner Corners.
- No compression and no Max Cells.
- No thinness clamp. **A shrink larger than the mesh's local thickness turns that part inside out**: the opposite
  faces pass through each other and the triangles flip. Nothing prevents this; the node counts the faces whose direction
  reversed and warns, once per input, with how many pieces they are on.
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
on a GC (`PCGUtils.Fracture.OffsetSurface.*`) every face of bricks and of irregular pieces is checked against its old plane;
`@Data` Amount is read and a missing attribute is an error; a Max Corner Stretch below 1 is an error; `@Data` and tags
survive.
