# DynMesh | Displace and DynMesh | Randomize

Status: built 2026-11-30, covered by `PCGUtils.DynMesh.Displace.*` headless tests, not yet seen in a live editor.
Randomize (Source Random) and Limit To Triangle Size added 2026-12-09, covered by `PCGUtils.DynMesh.Displace.Random.*`.
Source Painter added 2026-12-10, covered by `PCGUtils.DynMesh.VertexValue.Adoption.*`; Vertex Scale moved onto the
process-base opt-in the same day with no change in behaviour or pins.

One node class, two palette entries: **DynMesh | Displace** (Source Texture, below) and **DynMesh | Randomize**
(Source Random, see [Randomize](#randomize-source-random)). Changing Source on a placed node switches between them;
the title follows.

Moves vertices by a texture value. It is Geometry Script's `Apply Displace From Texture Map` with four additions:
a PCG texture pin, triplanar and planar mapping, per-axis scaling, and a painted per-vertex scale. Topology is
kept (a Deform node). Two reusable pieces came out of it: a PCG-free triplanar sampler and a per-vertex scale
modifier; both are described below so other nodes can use them.

Files:

| What | Where |
|---|---|
| Node | `Source/PCGUtilsDynMesh/Public/Elements/Deform/PCGDynMeshDisplace.h`, `Private/Elements/Deform/PCGDynMeshDisplace.cpp` |
| Triplanar maths | `Public/Geometry/PCGUtilsTriplanarSampling.h` (GeometryCore only) |
| CPU texture image | `Public/Types/PCGUtilsTextureImage.h` |
| Vertex scale modifier | `Public/Types/PCGUtilsDynMeshVertexScaleModifier.h` |
| Tests | `Private/Tests/PCGUtilsDynMeshDisplaceTests.cpp` |

## What it computes

For each vertex, from the mesh **before** anything moves:

```
value  = texture sample (one channel, or luminance) at the vertex's mapped UV
amount = (value - Center) x Magnitude x VertexScale(vertex)
offset = direction x amount x AxisScale            (component-wise, in Projection Space)
```

Direction is the vertex normal or a fixed vector. With a 0..1 texture and Center 0.5, vertices move between
`-Magnitude/2` and `+Magnitude/2`.

## Pins

Ordered by role: mutated data, required dependency, optional.

| Pin | Type | Notes |
|---|---|---|
| `In` | DynMesh, DynMesh Selection | The meshes to move. With a selection only selected vertices move. A Builder is read as its mesh in Texture and Painter mode (see Limits). |
| `Painter` (Source Painter) | Painter | Required, and only while Source is Painter, in this place (no Texture pin then). One Painter giving each moved vertex its displacement value, in place of the texture sample. See [Source Painter](#source-painter). |
| `Texture` | Texture 2D / render target data | Only when Source is Texture and Texture Source is Texture Pin. One texture for every mesh, or exactly one per mesh paired by index. Any other count is an error giving both counts. |
| `Selector` | Selector | Optional, from the process base. Evaluated in the vertex domain. |
| `Painter` | Painter | Optional; only while Vertex Scale Source is Painter (and Source is not Painter: then the one pin above serves, and an enabled Vertex Scale Painter is an error). One Painter giving the per-vertex Magnitude value for every mesh, evaluated for the moved vertices only and never written to the mesh. |
| `Out` | DynMesh | The input, mutated: metadata in every domain (`@Data` included), tags and target actor are kept. |

## Settings

**Texture**

| Setting | Default | Meaning |
|---|---|---|
| Texture Source | Texture Pin | Texture Pin, or Texture Asset (removes the pin). |
| Texture Asset | none | A `UTexture2D`, read when the source is Texture Asset. |
| Channel | R | R, G, B, A, or Luminance (0.2126 R + 0.7152 G + 0.0722 B). |
| Center | 0.5 | The texture value that means no movement. |

**Mapping**

| Setting | Default | Meaning |
|---|---|---|
| Mapping | Mesh UVs | Mesh UVs, Triplanar, or Planar. Subtitle shows `Triplanar` / `Planar Z`; nothing for Mesh UVs. |
| UV Channel | 0 | Mesh UVs only. A mesh without that channel fails with an error naming the channel and how many it has. |
| UV Scale | (1, 1) | Mesh UVs only. Multiplies the UVs (Geometry Script's UV Scale). |
| UV Offset | (0, 0) | Added to the UV in every mapping, in texture repeats. |
| Tile Size | (100, 100, 100) | Triplanar/Planar: units per texture repeat, per axis (World Aligned Texture's Texture Size). |
| Blend Sharpness | 4 | Triplanar: exponent on the normal components. |
| Planar Axis | Z | Planar: the axis it projects along. |
| Projection Space | DynMesh Local | DynMesh Local (the DynMesh's own coordinates, the module default; called Mesh before 2026-12-10) or World (through the PCG target actor's transform, via `PCGUtilsDynMeshSpaceHelpers::ResolveMeshActorTransform`; no target actor is a warning and falls back to mesh space). Also the space of Fixed Direction and Axis Scale; in World, Magnitude is in world units. |

**Displacement**

| Setting | Default | Meaning |
|---|---|---|
| Direction Mode | Vertex Normal | Vertex Normal: the average of the vertex's normal-overlay elements (per-vertex normals, or the geometric normal, when there is no overlay). Fixed Direction: Direction. |
| Direction | (0, 0, 1) | Fixed Direction only; normalized; zero is an error. |
| Magnitude | 10, constant | Input shorthand: constant or `@Data` (default attribute `DisplaceMagnitude`, any number type, required on every input when in `@Data` mode; a missing attribute is an error for that input, never a fallback). |
| Axis Scale | (1, 1, 1) | Multiplies the final offset per axis ("planar scaling"); (1, 1, 0) keeps heights. |
| Vertex Scale | off | Varies Magnitude per vertex from a vertex colour channel or a Painter, with remap and an apply mode: see [Per-vertex amounts](VertexValueModifier.md). |
| Average Coincident Vertices | on | Vertices within Coincident Tolerance share the average of their offsets, so split-vertex meshes (hard edges stored as separate vertices) do not tear along Vertex Normal. Off: each vertex moves alone. |
| Coincident Tolerance | 0.01 | Mesh units (minimum 0.0001). |
| Recompute Normals | on | After moving: overlay normals recomputed keeping hard edges (whole mesh), or only around the selection. Geometry Script's own displace does not recompute. |
| Selection Restoration | Hard | Process-wide blend of the selected region into the rest (hard or feathered). |
| Mesh Stats (group) | all off | The inline `@Data` mesh properties, as DynMesh \| Properties writes them. |

Plus the process base's Selector and Advanced settings.

### Seams and coincident vertices

- **UV seams (one vertex, several UV elements)**, Mesh UVs: the vertex averages the samples at each of its UVs,
  as Geometry Script does. It moves once, so the mesh never tears; on a seam where the texture does not match
  across, the height there is the average.
- **Normal seams (one vertex, several normal elements)**: the direction is the average of its normals.
- **Split vertices (separate vertices at one position)**: with Average Coincident Vertices on (default) they move
  together. With it off they can open along Vertex Normal, and a selection that takes one of a coincident pair
  but not the other opens a gap at the selection edge either way.
- Vertices with no UV element in the chosen channel are left in place, with one warning per input giving the count.

## How textures are read (and limits)

All texture reading happens once per node execution in `CreateProcessOperation`, on the game thread, into
immutable CPU images (`FPCGUtilsTextureImage`). The operation holds only those images, so it runs in parallel
across inputs and needs no parallel opt-out.

**Texture pin.** PCG reads texture inputs back to the CPU before a node executes (`IPCGElement::ConvertInputsIfNeeded`
schedules the readback and waits), so by the time Displace runs the pixels are there or the readback failed.
`UPCGTexture2DSingleBaseData::ColorData` is protected, so the helper reads each texel through the public
`SamplePointLocal` at the texel centre, which returns the texel exactly under either filter. Errors name the
texture index and the exact cause:

- the data is not single 2D texture data (it names the class; Texture 2D Array and Virtual Texture data are not read);
- the resolution is 0 x 0 (an unset or failed Get Texture Data);
- the readback has not finished (only possible if a caller bypasses PCG's own readback step);
- the readback finished without pixels (it names the texture and resolution; LogPCG has the engine's reason).

The texture data's own transform, tiling, rotation and filter are ignored: only its pixels are used, mapped by
this node's Mapping. PCG's readback does not gamma-convert, so an sRGB texture reads as stored bytes / 255.

**Texture asset.** Read through Modeling's `UE::AssetUtils::ReadTexture` (new private dependency
`ModelingComponents` in `PCGUtilsDynMesh.Build.cs`). In the editor it reads the source data (exact, any
compression). In a cooked game it can only read uncompressed platform data: set Compression Settings to
VectorDisplacementmap (RGBA8). It converts sRGB to linear, so **untick sRGB on heightmaps** to make the asset and
the pin read the same values. A texture created in code and never built has no platform data; 5.8's `ReadTexture`
dereferences it unchecked and crashes, so the helper refuses such a texture with an error instead.

**Sampling.** Bilinear, texel values at texel centres, wrapping across the edges (the texture tiles). UV (0, 0) is
the image's top-left corner. Geometry Script's displace stretches V by the aspect ratio of a non-square texture;
this node does not (UV 0..1 covers the image on both axes).

**Other limits.**

- In Texture mode a Builder is read as its mesh at its own size and comes out as a DynMesh: the Texture pin pairs
  textures with meshes by index, which a Builder chain has no notion of. Randomize gives a Builder back.
- No adaptive tessellation (Geometry Script's `TessellationOptions`): displacement only moves existing vertices,
  so detail is limited by the mesh's resolution. Subdivide or remesh first.
- One CPU copy of each texture per execution; a 4K RGBA texture is 256 MB as `FLinearColor`. Prefer modest heightmaps.

## Randomize (Source Random)

Moves each vertex by a random offset between a Min and a Max, the way PCGEx Transform Points and
`GC | Transform Bones` (Random Ranges) do. No texture is read; the Texture settings, Magnitude and the Texture pin
are hidden.

| Direction Mode | Range settings | What each vertex gets |
|---|---|---|
| Per Axis (the Randomize entry's default) | Offset Min, Offset Max (vectors, default -5 and 5) | X, Y and Z each drawn between Min and Max, in Projection Space. Axis Scale is hidden (the range already sets each axis). |
| Vertex Normal | Distance Min, Distance Max (numbers, default -5 and 5) | One distance along the vertex normal. Negative moves inwards. |
| Fixed Direction | Distance Min, Distance Max | One distance along Direction. |

Axis Scale and Vertex Scale still apply in the Vertex Normal and Fixed Direction modes; Vertex Scale also scales
the Per Axis offset (the modifier is applied to an amount of 1, so with Multiply it is the painted value). Per
Axis with Source Texture is an error.

All four range settings are input shorthands: Constant, or `@Data` (default attributes `OffsetMin`, `OffsetMax`
(Vector), `DistanceMin`, `DistanceMax` (number)), required on every input when in `@Data` mode. Only the pair the
current Direction Mode uses is read. Min above Max is allowed: the value is drawn between them either way.

**Seed and repeatability.** Each vertex has its own `FRandomStream`, seeded with
`HashCombineFast(GetTypeHash(Seed), PositionKey)`, where `Seed` is the context seed (the node's Seed combined with
the PCG component's, as in `GC | Transform Bones`) and `PositionKey` hashes the vertex's rest position in mesh
space rounded to 0.01 per axis (the convention Transform Bones uses for a bone's rest centre). Per Axis draws X,
then Y, then Z from it. So:

- the same mesh and Seed give bit-identical results, in any thread order;
- vertices at one position (split vertices on a UV, normal or hard-edge seam) draw the same offset and stay
  together even with Average Coincident Vertices off;
- moving the actor does not reshuffle the offsets; moving the geometry upstream does.

**Builders.** Randomize decorates a Builder chain (the result equals realizing first) when its range is Constant
and Vertex Scale does not use a Painter. The context seed is part of the decorator's identity.

### Limit To Triangle Size

Random offsets bigger than the triangles fold faces over. **Limit To Triangle Size** (off by default; nothing is
computed while off) shortens each vertex's offset, keeping its direction, to at most **Limit Fraction** (default
0.45) times the smallest altitude of the triangles around it, measured on the unmoved mesh. The altitude is the
triangle's thinnest width (twice its area over its longest edge). Below 0.5 no triangle can collapse or turn over:
a corner and the opposite edge each move less than half the width, so they cannot meet. Vertices at one position
share the smallest cap, so seams stay closed; a degenerate triangle's corners do not move. It works in Texture
mode too. Limit Fraction at 0 or below is an error.

The plugin's existing overlap clamp (`PCGUtilsDynMeshAmountClamp::Resolve`, used by Inset, Extrude and Bevel) was
considered first and does not fit: it solves for one amount (per vertex, island or mesh) of an operation whose
motion is affine in that amount and every moving vertex starts at a selected source vertex, by re-running the
operation and checking the result. A random offset has no amount parameter to scale, and the caps above are exact
and cheap without re-running anything.

## Source Painter

Source **Painter** takes the value from a Painter on the required `Painter` pin instead of a texture, and runs it
through the texture path unchanged:

```
value  = Painter value under Channel (Luminance: 0.2126 R + 0.7152 G + 0.0722 B of a colour result; a scalar Painter ignores Channel)
amount = (value - Center) x Magnitude x VertexScale(vertex)
offset = direction x amount x AxisScale
```

- Pins: `In`, `Painter` (required), `Selector`. Texture, Mapping and UV settings are hidden and unused; Projection
  Space still sets the space of Fixed Direction and Axis Scale.
- Only moved vertices are evaluated (the selection, or every vertex), once each, on the unmoved mesh; one evaluator
  per input mesh, each bound to that mesh (pairing index and count as Paint Vertex Color gives them).
- A vertex with no value is not moved; a warning gives the count.
- Vertex Scale may use Vertex Color. An enabled Vertex Scale with Source Painter is an error naming the clash (one
  Painter pin carries the displacement value).
- Errors, one each: no Painter connected; more than one input on the pin; the data is not a Painter; Direction Mode
  Per Axis. A Builder is read as its mesh and comes out as a DynMesh.
- The title stays DynMesh | Displace, with the subtitle `Painter`. No palette entry of its own: switch Source on a
  Displace node.

## Triplanar utility (`PCGUtilsTriplanarSampling.h`)

GeometryCore only; no PCG, no texture types. Planes and orientation:

| Plane | Faces | UV |
|---|---|---|
| 0 | +X / -X | (P.Y, -P.Z) / (Size.Y, Size.Z) + Offset |
| 1 | +Y / -Y | (P.X, -P.Z) / (Size.X, Size.Z) + Offset |
| 2 | +Z / -Z | (P.X, P.Y) / (Size.X, Size.Y) + Offset |

Weights `w_i = |N_i|^Sharpness`, normalized; a zero normal gives a third each. V runs down on the side planes so
an image reads upright on walls; the two opposite faces of an axis share a projection (mirrored on the far
side), as World Aligned Texture does.

```cpp
FPCGUtilsTriplanarParams Params;            // Size, Offset, Sharpness
FVector4f Value = PCGUtilsTriplanar::Sample(Position, Normal, Params,
    [&Image](const FVector2d& UV) { return Image.SampleBilinearWrapped(UV); });
FVector4f Flat  = PCGUtilsTriplanar::SamplePlanar(Position, /*Axis*/ 2, Params, SampleFn);
FPCGUtilsTriplanarProjection P = PCGUtilsTriplanar::ComputeProjection(Position, Normal, Params); // 3 UVs + weights
```

The sample callable can return `FLinearColor` or `FVector4f`, and is called at most three times per point.

**A future "bake triplanar to vertex colour" node** would: read the texture with
`PCGUtilsTextureImage::ReadPCGTextureData` / `ReadTexture2D` in `CreateProcessOperation` (game thread), then for
each vertex (or each colour-overlay element, using the element's own normal for a crisp hard edge) call
`PCGUtilsTriplanar::Sample` with `SampleBilinearWrapped`, and write the colour overlay. **A bake to a texture**
would instead rasterize the mesh in UV space and call `Sample` with the interpolated position and normal at each
texel; the triplanar part is unchanged. Use the same Size/Offset/Sharpness as the material so they line up.

## CPU texture image (`PCGUtilsTextureImage.h`)

`FPCGUtilsTextureImage` (Width, Height, row-major linear `Pixels`), `GetPixelWrapped`, `SampleBilinearWrapped`.
Filled by `PCGUtilsTextureImage::ReadPCGTextureData(const UPCGData*, Image, Error)` (any thread, but call it where
inputs are read) or `ReadTexture2D(UTexture2D*, Image, Error)` (game thread). Both return false with the reason
in `Error` (the caller prefixes the setting/pin and index).

## Vertex Scale (per-vertex Magnitude)

Vertex Scale is the shared per-vertex amount modifier, documented in [Per-vertex amounts](VertexValueModifier.md).
On Displace it combines each moved vertex's Magnitude with its value: `(texel - Center) x Apply(Magnitude, value)`.
Multiply (the default) gives exactly the old vertex-colour scale.

- **Sources**: a vertex colour channel, or a Painter on the `Painter` pin (no vertex colours needed, nothing written).
- **Only moved vertices are evaluated**: the selected vertices, or every vertex without a selection. The values are
  read on the unmoved working mesh before any vertex moves.
- With Average Coincident Vertices on, an unselected vertex coincident with a selected one contributes its unscaled
  offset to the average (it is restored afterwards anyway, so only the selected vertex's share changes).
- Errors (missing Painter, missing external curve, empty Input Range) stop the node with one message each and no output.

## Tests

`PCGUtils.DynMesh.Displace.Random.*`: deterministic per seed, a different seed differs, Distance and Offset ranges
respected, Per Axis matches Transform Bones' draw order; a selection limits the effect; a split cube (24 vertices)
keeps every corner closed in Vertex Normal (averaging on), Per Axis, Fixed Direction (averaging off) and limited
Per Axis, and a welded box gains no open edge; Limit To Triangle Size leaves no flipped or collapsed triangle on a
40 x 40 plane with offsets of 8 edge lengths, while off uses the raw range (which folds); Texture is the default
and what an old node loads as; palette entries; Builder parity in Vertex Normal and Per Axis, limit on and off.

`PCGUtils.DynMesh.Displace.*` in `PCGUtilsDynMeshDisplaceTests.cpp`: constant texture moves every vertex by
(value - Center) x Magnitude along the normal; a U gradient with Mesh UVs gives the expected heights; the triplanar
utility on box faces, at 45 degrees, sharpness, planar and image wrap; Axis Scale (1, 1, 0); vertex scale remap
0..1 to 0.5..1 (0.5x black, 1x white); selection moves only selected vertices; `@Data` Magnitude read and a
missing attribute errors; pin order and missing texture errors; metadata and tags survive. The per-vertex
Painter source, apply modes, curve remap and evaluated-vertex counts are in `PCGUtils.DynMesh.VertexValue.*`
(see [Per-vertex amounts](VertexValueModifier.md#tests)).

The texture-pin sampling, one-per-mesh pairing and count-mismatch cases are in `TexturePin` but only run with a
renderer: under `-nullrhi` PCG's texture readback falls through to its GPU path and logs an error, so PCG texture
data cannot be built headless and the test skips that part with an info line. Those three behaviours have not
been run yet; the asset path, which uses the same image sampler, is covered.

## Try first in the editor

R. Place **DynMesh | Randomize** after a subdivided Builder | Box: Per Axis -5..5 should jitter it without tearing
   its edges. Raise the range past the edge length to see folds, then turn on Limit To Triangle Size.

0. Feed the Texture pin from Get Texture Data, with one texture and then two textures into two meshes; this path
   is untested headless (see Tests).

1. A Builder | Box (subdivided) or a remeshed plane, Get Texture Data on a greyscale noise texture with sRGB off,
   Displace in Triplanar, Tile Size 100, Magnitude 10: the box should get noise on all six sides with no tears at
   its edges.
2. Switch Average Coincident Vertices off on a box with hard edges to see the tear it prevents.
3. Paint vertex colour with a Painter, turn on Vertex Scale with Remap 0..1 to 0..1, and check the painted area
   alone moves.
4. Set Vertex Scale Source to Painter and plug the same Painter straight into the new Painter pin (no Paint Vertex
   Color): the result should match step 3, and the output mesh should have no new vertex colours. Then try Apply
   Mode Add with Output Range 0..20, and a Curve Float asset through Use External Remap Curve.
