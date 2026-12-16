# Mesh nodes on Geometry Collections

Some DynMesh nodes take a Geometry Collection (GC) on their main input. The node then runs once on each piece of the
collection and outputs a GC. Nothing is converted to one mesh and back, so the result is still the same collection:
the same bones, hierarchy, transforms and attributes, one revision later.

Today these nodes do it:

| Node | Use on a GC |
| --- | --- |
| `DynMesh \| Smooth` | Round the pieces: worn stone, pebbles, softened masonry. |
| `DynMesh \| Displace` | Roughen or shift each piece's surface, or move whole pieces by a per-bone amount. |
| `DynMesh \| Offset Surface` | Push each piece's front out by its own amount, or shrink pieces apart: see [Offset Surface](OffsetSurface.md). |

A node qualifies when it only moves vertices. A node that adds or removes triangles could leave a piece open, so it
does not accept a GC; convert with `GC | To DynMesh` first.

## What you wire

- **In**: DynMesh data, GC data, or both. Each GC input gives one GC output.
- **Selector**: on these nodes the pin takes several wires.
  - Any number of **GC Selectors** choose the pieces (their union). With none, every piece is processed.
  - One **DynMesh Selector** chooses the elements the node changes, on each chosen piece.
  - Both together mean "these faces, on these pieces".

A piece's mesh carries the `GeometryCollectionInternalFaces` PolyGroup layer (1 = original surface, 2 = cut face), so
`Select | By PolyGroup` picks the cut faces or the outside of every piece.

A piece on which the DynMesh Selector chooses nothing is left as it was. A GC Selector on a node whose inputs are all
meshes chooses nothing, and the node warns.

## Settings that read an attribute

A setting in Attribute mode reads one value per piece. The value comes from:

1. the bone's own value of that attribute (the Bones domain, written by any attribute node or `GC | Apply Points By Bone`);
2. otherwise the collection's `@Data` value.

So a `Lift` attribute on the bones gives every piece its own displacement distance. If the same name exists on both
Bones and `@Data`, the bone's value is used and the node warns, naming the attribute. A name found on neither is the
setting's usual error.

## Space

A piece is handed to the node in the collection's own space, with its bone transform applied. That is the space
`GC | To DynMesh` outputs, so Actor Local, World and direction settings behave as they do on that mesh. The edit is
stored back in the bone's space; bone transforms are not changed.

## What happens at the seams

Each piece is processed on its own, so two neighbours no longer share an identical cut face after the edit: small
gaps and overlaps appear between them. That is expected, and often the point (gaps between stones). Two things follow:

- `GC | To DynMesh` with Interior Faces **By Internal Flag** needs matching cut faces. Use **Auto** or **By Union**;
  Auto detects the mismatch and unions.
- To keep the outside of the collection unchanged, select only the cut faces (PolyGroup 2 of the internal-faces layer).

## Rules and messages

- A piece may not come back with different triangles. The piece is refused, keeps its input geometry, and the error
  names the bone. One error is logged per input, with the first refused bone and how many more there were.
- A position that is not a finite number is refused the same way.
- If the first piece's operation fails, the rest are not run and that input has no output.
- Output Selection Data, output properties, Selector outputs, the mesh ID and Cache Result describe a mesh; they are
  not produced for GC inputs.
- Pieces are processed in parallel. Disable Parallel on the node makes it serial.

## For developers

The node side is `UPCGUtilsDynMeshProcessBaseSettings::AcceptsPieceInputs()` (return true on a migrated node whose
operation never changes triangles). The process base then calls a piece provider through the interfaces in
`PCGUtilsDynMeshCore/Public/Pieces/PCGUtilsDynMeshPieceProvider.h`: `Open` a session for the input, `Take` each piece
as DynMesh data, run the operation, `GiveBack`, then `Publish` once. `PCGUtilsDynMesh` does not depend on the GC module;
`FPCGUtilsGeometryCollectionPieceProvider` registers itself when `PCGUtilsGeometryCollection` starts.

On the GC side a piece is the cached piece view, welded so a hard corner moves as one vertex. Positions are written
back corner by corner (a welded triangle keeps its ID and corner order), which reaches every collection vertex of a
corner. Normals are recomputed per collection vertex, so hard corners stay hard. The result is published with
`PublishRevision` and a geometry-only mutation.

Operations run with `bIsIsland` set, so a per-run summary goes to the island report and is logged once per input.
