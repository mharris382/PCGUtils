# Pack and Unpack: meshes carried by points

Built 2026-12-16. Three nodes put whole meshes on points and take them off again, so anything that works on points can
filter, move or simulate geometry.

| Node | In | Out |
|---|---|---|
| `DynMesh \| Pack` | any number of DynMesh data | one point data, one point per mesh |
| `GC \| Pack` | Geometry Collections | one point data per GC, one point per piece |
| `DynMesh \| Unpack` | packed points | one DynMesh per point |

## What a packed point holds

| On the point | Value |
|---|---|
| `PackedMesh` (Mesh Attribute Name) | Soft Object Path to a `UDynamicMesh` |
| Transform | world space. The mesh's vertices are relative to it, so vertex in world = point transform x vertex |
| Bounds | the mesh's bounds, relative to the point |
| Other attributes | from a DynMesh: its `@Data` attributes, such as `GC_BoneIndex`. From a GC: the attributes of `GC \| Bones To Points`, and the bone's own |
| Color, Density | `GC \| Pack` only: the bone color and bone density |

Any library that can resolve a Soft Object Path to a `UDynamicMesh` can read the points. It needs nothing from PCGUtils,
and PCGUtils needs nothing from it. This is how physics placement in another plugin is meant to connect:

1. `GC | Pack` or `DynMesh | Pack`.
2. The other plugin builds a body per point from the mesh, simulates, and writes the new point transforms.
3. `GC | Transform Bones` (From Points) moves the bones of the original GC, or `DynMesh | Unpack` gives moved meshes.

Such a plugin must treat the mesh as read-only: meshes with the same geometry and materials are stored once and shared.

## Back to bones

`GC | Pack` puts each point exactly where `GC | Bones To Points` does, with the same identity attributes, so every node
that takes bone points takes packed points. Transform Bones has Apply Scale off by default.

`GC | To DynMesh` (Per Piece) followed by `DynMesh | Pack` also gives points with `GC_BoneIndex`. Use it to edit the
pieces before packing. Its points have the rotation of the target actor, not of the bone, so they only match the bones
of a GC whose bones have not been rotated. When bones have been rotated, use `GC | Pack`.

## How long a packed mesh lives

The PCG component that ran the Pack node owns the meshes. They last until it generates again or is cleaned up, and they
are never saved. So pack and unpack within one generation. A point kept longer than its mesh (in a saved level, say)
makes Unpack report an error that names the point and the path.

Pack and Unpack run on every generation instead of using PCG's cached result. A mesh that has not changed gets the same
path again, so nodes that take the packed points can still use theirs.

## Details

- `DynMesh | Pack` has a Pivot setting: Bounds Center (default) or Mesh Origin.
- Meshes with different `@Data` attributes can be packed together. A point whose mesh lacks an attribute gets -1 for an
  integer and an empty value otherwise, with one warning per attribute. An attribute whose type differs from an earlier
  mesh's is not stored, with a warning.
- Tags of the packed meshes are merged on the one output. Per-mesh tags do not survive; use an `@Data` attribute.
- Materials survive Pack and Unpack. `UDynamicMesh` itself has no material list, so another plugin does not see them.
- `GC | Pack` writes the interior material of `GC | Set Materials` as `GC_InteriorMaterial`, which `GC | From DynMesh`
  reads after an Unpack.
- A point with non-uniform scale and a rotation can shear its mesh. Unpack handles that exactly; a bone cannot hold shear.

## Tests

`PCGUtils.DynMesh.Pack.RoundTrip`, `PCGUtils.DynMesh.Pack.Lifetime`, `PCGUtils.Fracture.Pack.Bones`.
