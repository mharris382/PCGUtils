# Per-vertex amounts (Vertex Scale modifier)

> **Not exposed in the first Fab release (2026-12-12).** Vertex Scale is too experimental to ship, so its settings are not shown on Displace, Transform, Extrude, Inset or Bevel and have no override pins. The code is intact: a node saved with Vertex Scale on keeps applying it. To expose it again, restore `EditAnywhere` and `PCG_Overridable` on each node's `VertexScale` property. The rest of this page describes the feature as built.

A DynMesh process node with one amount per mesh (a constant, or an `@Data` value through an input shorthand) can
let that amount vary per vertex. The node embeds `FPCGUtilsDynMeshVertexScaleModifier` (shown as **Vertex Scale**
in the Details panel). For each vertex the node affects, the modifier reads a value, shapes it, and combines it
with the amount.

Nodes that have it: **DynMesh | Displace** (varies Magnitude), **DynMesh | Extrude Faces** (varies Distance),
**DynMesh | Inset Faces** (varies Distance), **DynMesh | Bevel Edges** (varies Bevel Distance per edge endpoint) and
**DynMesh | Transform** (varies how much of the transform each vertex gets). Inset, Bevel and Transform gained it on
2026-12-10, with the process-base opt-in that every node now uses ([Adopting it in a node](#adopting-it-in-a-node)).
Displace can also take its displacement value itself from a Painter ([Displace Source Painter](#displace-source-painter)).

The C++ names keep "Vertex Scale" (`FPCGUtilsDynMeshVertexScaleModifier`, `EPCGUtilsDynMeshVertexScale*`), so nodes
saved before the Painter source and the apply modes existed still load with the same numbers.

## Sources

| Source | Where the value comes from | Pins |
|---|---|---|
| Vertex Color | One channel of the mesh's primary vertex colours (what Paint Vertex Color writes). A vertex with several colour elements (a hard colour edge or UV seam) averages its distinct elements. | none |
| Painter | A Painter on the node's **Painter** pin, evaluated only for the affected vertices. Nothing is written to the mesh: its vertex colours, if any, are untouched. | `Painter` (optional, last) |

**Channel** picks the vertex colour channel, or the channel taken from a Painter's colour result. A scalar Painter
ignores Channel.

A vertex with no value (no colour element on it, or a Painter colour result that does not mark Channel as written)
gets **Missing Value**. Missing Value is final: it is not remapped, but it is still combined by Apply Mode.

Vertices the node does not affect are never evaluated: Displace and Transform evaluate the selected vertices (every
vertex without a selection), Extrude and Inset evaluate the vertices of the faces they extrude or inset, Bevel the
endpoints of the edges it bevels (after the face-angle filter).

**One Painter for every mesh.** With several meshes on `In`, the single Painter is bound to each mesh in turn as its
own target (its own Prepare, so bounds-relative or island Painters see that mesh), with the pairing coordinates
InputIndex / InputCount, so Painter by Vertex ID pairs per-mesh datasets as it does in Paint Vertex Color.

**Space.** DynMesh geometry is target-actor-local (module convention). A Painter's world-space samples use the
input's target actor transform; with no target actor that is a warning and identity.

## Shaping the value

In order:

1. **Invert**: `Min + Max - v` within Input Range (`1 - v` for the default 0..1).
2. **Remap** (when on): `t = (v - In.X) / (In.Y - In.X)`; clamp `t` to 0..1 when Clamp To Output Range is on; shape
   `t` with the remap curve; then `Lerp(Out.X, Out.Y, curve(t))`, clamped to Output Range when Clamp To Output
   Range is on. Without Remap the (possibly inverted) value is used as it is.
3. **Apply Mode** combines it with the amount.

| Setting | Default | Notes |
|---|---|---|
| Enabled | off | Off: the amount is used everywhere, nothing is read or evaluated. Overridable. |
| Source | Vertex Color | Not overridable: it adds or removes the Painter pin (a structural change). |
| Channel | R | R, G, B or A. |
| Apply Mode | Multiply | See below. |
| Invert | off | |
| Remap | off | |
| Input Range | 0..1 | X must differ from Y when Remap is on (error naming both values). |
| Output Range | 0..1 | Y below X reverses the mapping. |
| Clamp To Output Range | on | On is the behaviour of nodes saved before this setting. Off: values outside Input Range extrapolate along the curve, and a curve above 1 or below 0 is kept. |
| Remap Curve | straight line (0,0)-(1,1), linear extrapolation | Inline `FRuntimeFloatCurve`. X is the position in Input Range, Y the position in Output Range. Not overridable (curves cannot be). |
| Use External Remap Curve | off | Use a Curve Float asset instead of the inline curve. |
| External Remap Curve | none | `TSoftObjectPtr<UCurveFloat>`, loaded on the game thread. Empty, or a path that does not load, is an error naming the setting and the path, and the node outputs nothing. Only read while Remap is on. |
| Missing Value | 1 | |

Every setting except Source and Remap Curve is `PCG_Overridable`.

### Apply modes

| Mode | Result | Use |
|---|---|---|
| Multiply | `Amount x Value` | 1 keeps the amount, 0 removes it. The default, and the only behaviour before this change. |
| Add | `Amount + Value` | Offset in the amount's units (remap 0..1 to 0..20 to add up to 20). |
| Subtract | `Amount - Value` | |
| Max | `max(Amount, Value)` | The value is a per-vertex floor. |
| Min | `min(Amount, Value)` | The value is a per-vertex ceiling. |

## Errors

Each is reported on its own:

- `Vertex Scale: Input Range is X..Y; with Remap on, its X and Y must differ.`
- `Vertex Scale: Use External Remap Curve is on but External Remap Curve is empty. ...`
- `Vertex Scale: External Remap Curve '<path>' could not be loaded.`
- `Vertex Scale: Source is Painter but nothing is connected to the Painter pin. ...`
- `Vertex Scale: the Painter pin has N inputs; it takes exactly one Painter ...`
- `Vertex Scale: the Painter pin received <class>, which is not a Painter.`
- `Input N: Vertex Scale: the Painter could not run on this mesh ...` (after the Painter's own error)
- Builder on `In` while Source is Painter (and Enabled): `A Builder input was skipped: Vertex Scale Source is Painter, and a Painter needs a realized mesh. ...`

Warnings: a Vertex Color source on a mesh without vertex colours (every vertex uses Missing Value), and a Painter
whose colour result never writes Channel.

## Design

### The data type: dependency inversion

`PCGUtilsDynMesh` must not depend on `PCGUtilsPainter`, so it owns an abstract base and the Painter derives from it:

```
UPCGUtilsDynMeshFactoryData                  (PCGUtilsCore, "Reusable Operation")
  UPCGUtilsDynMeshVertexValueFactoryData     (PCGUtilsDynMesh, "DynMesh Vertex Value", abstract)
    UPCGUtilsDynMeshPainterFactoryData       (PCGUtilsPainter, "DynMesh Painter", unchanged otherwise)
```

with the type infos in the same tree (`FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo` is the parent of
`FPCGUtilsDynMeshPainterFactoryDataTypeInfo`), so PCG accepts any Painter on a pin typed to the base. The base type
is registered with the Painter violet (9B7BFF, in the PCGUtilsDynMesh module) and the Painter pin icons (in
PCGUtilsEditor); the registry looks up children first, so the Painter type keeps its own registrations. Painter
pins elsewhere (Paint Vertex Color, Blend, Blur, ...) are unchanged.

`Factories/PCGUtilsDynMeshVertexValueFactory.h` also defines the runtime interface:

```cpp
struct FPCGUtilsDynMeshVertexValueContext { FPCGContext* Context; const UPCGDynamicMeshData* MeshData;
    const FDynamicMesh3* Mesh; FTransform LocalToWorld; int32 DataSetIndex, DataSetCount; };

class IPCGUtilsDynMeshVertexValueEvaluator
{
    virtual bool Prepare(const FPCGUtilsDynMeshVertexValueContext&) = 0;          // once per mesh
    virtual void Evaluate(TConstArrayView<int32> VertexIDs, EPCGUtilsDynMeshVertexValueChannel Channel,
        TArrayView<float> OutValues, TArrayView<bool> OutHasValue) const = 0;     // const, concurrent-safe
};

TSharedPtr<IPCGUtilsDynMeshVertexValueEvaluator>
    UPCGUtilsDynMeshVertexValueFactoryData::CreateVertexValueEvaluator(FPCGContext*) const;
```

The Painter's implementation (`PCGUtilsDynMeshPainterFactory.cpp`) wraps `FPCGUtilsPainterPreparedOperation`
(`Target/PCGUtilsPainterPreparedOperation.h`): the Painter lifecycle (CreateOperation, Initialize, Prepare, with the
same two error messages as the shared traversal) plus the shared sample definition (`FPCGUtilsPainterSampleBuilder`).
A scalar result is the value; a colour result gives Channel when the Painter marks it written.

### Threading

- **Game thread, once per execution**: the process base calls `CreateProcessOperation`, then
  `PCGUtilsDynMeshVertexScale::Resolve` on the node's modifier (`CreateResolvedProcessOperation`), which validates the
  settings, loads the external curve, copies the curve in effect and reads the Painter pin. The result
  (`FPCGUtilsDynMeshVertexScaleResolved`) is stored in the operation's inherited `VertexScale` and is immutable
  afterwards. The node's own settings errors come first, then the modifier's.
- **Inside the operation, per input** (possibly parallel, see [ParallelInputs.md](ParallelInputs.md)):
  `EvaluateForInput` creates one evaluator, prepares it on that input's unmodified mesh and evaluates the
  affected vertices into an `FPCGUtilsDynMeshVertexScaleValues` (per vertex ID). Each invocation has its own
  evaluator, so nothing is shared between inputs. Painter `CreateOperation` / `Initialize` / `Prepare` already run
  from parallel workers in Paint Vertex Color.
- The resolved data holds a raw pointer to the Painter (node input data, alive for the execution). That is why a
  Painter source refuses Builders: a deferred Builder chain would run the operation later, from another context.
  A Vertex Color source keeps whatever Builder support the node had.

### Adopting it in a node

Since 2026-12-10 the process base does the plumbing. A node opts in with one override and calls one helper:

```cpp
// Settings (.h): the member, and the opt-in
UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
FPCGUtilsDynMeshVertexScaleModifier VertexScale;

virtual const FPCGUtilsDynMeshVertexScaleModifier* GetVertexScaleModifier() const override { return &VertexScale; }

// Only if the node has its own Builder rules: keep the base's Painter rule and rank its reason.
virtual bool SupportsDeferredBuilderProcessing() const override { return MyRule && Super::SupportsDeferredBuilderProcessing(); }
FText UMySettings::GetBuilderInputRejectionReason() const
{
    const FText VertexScaleReason = Super::GetBuilderInputRejectionReason();   // empty unless the Painter refuses
    if (!VertexScaleReason.IsEmpty()) { return VertexScaleReason; }
    return MyReason;
}

// Operation Execute, before the mesh changes, for exactly the vertices the node will move
PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues Values;
if (!EvaluateVertexScale(Invocation, Mesh, &AffectedVertices, Values)) { return false; } // disabled: empty values
const double Amount = Values.Apply(VertexID, BaseAmount); // BaseAmount when not evaluated or disabled
```

What the base does for an opted-in node (`UPCGUtilsDynMeshProcessBaseSettings`, `FPCGUtilsDynMeshProcessOperation`):

| Concern | Where | Behaviour |
|---|---|---|
| Painter pin | `InputPinProperties` | Appends the optional `Painter` pin last (after the Selector) while the modifier's Source is Painter, whether or not Enabled is on. A derived node that inserts required pins does so after calling Super, before this pin (Displace's Texture at index 1). If the node already declares a pin labelled `Painter`, the base adds nothing (Displace Source Painter). |
| Structural change | `GetChangeTypeForProperty` (editor) | Structural when the modifier's Source or Enabled changes (the pin, and Builder acceptance, change). Any member of the modifier's struct type on an opted-in node counts. |
| Builder refusal | `AcceptsBuilderInputs`, `GetBuilderInputRejectionReason` | `AcceptsBuilderInputs() = SupportsDeferredBuilderProcessing() && !UsesVertexScalePainter()`. Every place in the process and operand bases that decides Builder pin types or refuses a Builder asks this, so a node cannot forget the Painter rule. The topology base's `SupportsDeferredBuilderProcessing` also returns false while the Painter is used, so the public answer stays what Extrude always gave. The default reason is the Painter one. |
| Resolve | `CreateResolvedProcessOperation` | Game thread, once per execution, into the operation's `VertexScale`. Used by the base executor, the operand executor and the Builder wrapping. A test that calls `CreateProcessOperation` directly gets a disabled modifier. |
| Evaluate | `FPCGUtilsDynMeshProcessOperation::EvaluateVertexScale` | Any thread, per invocation. Disabled: true with empty values. Failure is logged with the input index. |

A node that returns null from `GetVertexScaleModifier` (the default) gets no pin, no change hook, no Builder rule
and resolves nothing.

Only adopt it where the operation can really take a different amount at every vertex.

### Displace

Magnitude per vertex: `(texel - Center) x Apply(Magnitude, value)`. The values are evaluated on the unmoved working
mesh for the selected vertices only; unselected vertices are restored afterwards, so they never need one. The one
visible difference from a whole-mesh evaluation: with Average Coincident Vertices on, an unselected vertex
coincident with a selected one contributes its unscaled offset to the average (it is restored anyway). Multiply
gives exactly the numbers of the old vertex-colour-only scale.

### Extrude Faces

Distance per vertex, in all three Direction Modes, through `FOffsetMeshRegion::OffsetPositionFunc`:

- Fixed Direction / Average Face Normal: `Position + Direction x Apply(Distance, value)`.
- Per Face Normal: `Position + Apply(Distance, value) x VertexVector`, the engine's default position function with
  the distance per vertex (`VertexVector` is the adjusted angle-weighted normal, so faces stay parallel where the
  values are equal).

`FOffsetMeshRegion` keeps interior vertex IDs but gives the region's boundary vertices new IDs (`DisconnectTriangles`
splits them) at the same position, and solid shells and bowtie splits also duplicate vertices. A vertex with no value
takes the value of the evaluated vertex at its position (a hash grid of the evaluated vertices' original positions,
radius 1e-6 of the mesh diagonal, at least 1e-4). Values are evaluated before the extrusion, for the vertices of
`SplitAreas`' triangles, which is exactly what is extruded. Where values differ the cap is no longer flat or parallel
to the original faces. `bIsPositiveOffset` (which way a solid shell's faces point) still follows the sign of the base
Distance, so values that change the sign of the amount on a closed shell can produce inverted faces.

### Transform

Each affected vertex is moved by the node's transform blended from identity by its weight, about the node's resolved
Space frame (Actor Local, World, DynMesh Local or Builder Local; the pivot is the same for every weight):

```
T_w = (rotation: slerp(identity, R, w), translation: w * t, scale: 1 + w * (s - 1))   // FTransform order: scale, rotate, translate
P'  = (Frame^-1 * T_w * Frame)(P)
```

The weight is `Apply(1, value)`: with Multiply it is the value itself, so 0 leaves the vertex where it is and 1 gives
the full transform. Other modes combine with an amount of 1 (Add: `1 + value`). There is no clamp: a weight of 2
moves, turns and scales twice as far (the rotation keeps turning about the same axis, from the shortest arc of the
quaternion), a negative weight goes the other way. Normals of the touched triangles are recomputed (the whole mesh's
without a selection) when Recompute Selection Normals is on or there is no selection. **Fix Orientation For Negative
Scale is not applied** while Vertex Scale is on, because orientation can differ per vertex, and the Builder frame is
not moved (only part of the transform reached most vertices). Transform has no iteration or falloff options, so
nothing else interacts. A Vertex Color source keeps Builder support; the transform is applied per seed when the
Builder is realized.

### Inset Faces

The engine's inset (`FInsetMeshRegion`) takes one distance. The node runs it at the full pass distance `D` and then
moves each inner vertex back toward where its source vertex was before the pass:

```
w      = Apply(D, value) / D          // Multiply: the value; Add: 1 + value / D
P'     = Pre + w * (Post - Pre)       // Pre: source position before the pass, Post: uniform inset position
```

- **Which source.** A temporary `int32` vertex attribute holds each region vertex's pre-pass ID while the inset runs.
  The engine's vertex splits copy it (`OnSplitVertex`), so an inner corner split off an interior loop vertex, a bowtie
  split, and an inner corner that kept its ID on the mesh boundary all find their source. The attribute is removed
  before anything else edits the mesh. A mesh without an attribute set gets one only for that time.
- **Iterations** (`Iterations`, `Iteration Amounts`, `Pass Transform`): a split-off inner vertex remembers the
  evaluated vertex it took its value from, so every pass gives the moved inner faces the same profile (as Extrude
  does). The pass distance `D` already includes the pass's falloff scale, so with Multiply each pass moves `value` of
  its own uniform inset; with Add or Subtract the weight depends on `D`. Pass Transform and Inline Transform apply
  after the blend, as before. The collapse check between passes (`CanRunPass`) still uses the uniform distance, so a
  weight above 1 can collapse inner faces it did not predict.
- **Weight 0** (`|w| <= 1e-6`): the inner vertex is put exactly on its source and the stitch edge to the ring vertex
  left there is collapsed (`FDynamicMesh3::CollapseEdge`), so no zero-area face is left. Every corner at 0 gives back
  the input's vertex positions and triangle count (tested). **If a collapse is refused** (link condition), the whole area is restored as it was before
  its inset and is not inset at all; the node warns with the number of such areas. An interior vertex at weight 0
  simply stays where it was.
- **Chord, not surface.** The blend is a straight line from Pre to Post. With Reproject on a curved surface, or with
  Softness or the interior solve, the inner vertex at a fractional weight lies on that chord, not on the surface or
  on the inset an engine run at `w * D` would give. On flat regions they agree.
- Weights outside 0..1 extrapolate along the chord and can fold faces; nothing clamps them. Normals of the moved
  inner and ring faces are recomputed.

### Bevel Edges

Each edge endpoint gets its own distance `d_v = Apply(Bevel Distance, value)`. The bevel runs through the amount-clamp
library (`PCGUtilsDynMeshAmountClamp::Resolve`), which already composes a different amount per source vertex: two
small native bevels give every generated vertex a linear trajectory, and each generated vertex is owned by the
source vertex it starts at (matched by position, the approach Extrude uses where its new vertices meet). The
generated vertices of endpoint `v` are placed at `Origin + Velocity * d_v`. New in the library (2026-12-10):
`FOptions::RequestedVertexAmounts` (each endpoint's request) and `FOptions::bComposeOnly`.

- **Clamp Overlap on:** Per Vertex starts every endpoint at its own request, reduces only conflicting endpoints, and
  restores each toward its own request (not the largest). Selection Island and Whole Mesh shrink the requested profile
  by one shared factor per group (the smallest `safe / requested`) instead of flattening it to one amount. With no
  Vertex Scale, the library runs exactly as before (the per-vertex code paths are not entered).
- **Clamp Overlap off:** the requested distances are composed with no validation (`bComposeOnly`), and boundary edges
  are kept as the native bevel keeps them. If the samples are not affine, the mesh is left unchanged with a warning.
- **Uniform requests** (every endpoint the same, e.g. Vertex Scale on with a constant colour) run the native bevel at
  that distance, so the result is the engine's geometry and attributes. Non-uniform results refresh normals and UVs
  from the first sample's bevel template.
- **Weight 0** (`d_v <= 1e-6 x Bevel Distance`, or negative, or not finite): such an endpoint cannot get a bevel width.
  Its incident selected edges are omitted before beveling and the node warns with their count: "Vertex Scale gave N
  selected edges an endpoint with a distance of 0 or less; those edges were not beveled." So weight 0 means the element
  is skipped, not a degenerate bevel. Endpoints above zero but below Minimum Bevel Distance are handled as Clamp
  Overlap already handles them.
- Bevel has no Iterations; Inline Transform applies after the bevel, as before.

### Displace Source Painter

`Source` gained **Painter** (2026-12-10). The Painter on the node's `Painter` pin gives each moved vertex its value
in place of the texture sample, and it goes through the same path:

```
offset = (value - Center) x Apply(Magnitude, vertex scale)  along the vertex normal or Direction, then x Axis Scale
```

- **Pins:** `In`, `Painter` (required, the same pin type as Vertex Scale's), `Selector`. No Texture pin.
- **Channel** picks the channel of a colour result; **Luminance** evaluates R, G and B and combines them with the
  Rec. 709 weights (a scalar Painter, which ignores the channel, gives its own value). Texture, Mapping and UV settings
  are hidden and unused.
- **The clash with Vertex Scale's own Painter source:** there is one Painter pin. While Source is Painter, Vertex
  Scale may use Vertex Color; an enabled Vertex Scale with Source Painter is an error: "Vertex Scale Source is Painter
  while Source is Painter; the one Painter pin carries the displacement value. ..." (combine two Painters with
  Painter | Blend first). A disabled Vertex Scale with Source Painter is ignored.
- A vertex the Painter gives no value (a colour result without the channel) is not moved; one warning gives the count.
- Only the moved (selected) vertices are evaluated, on the unmoved mesh, once each.
- Errors, one each: no Painter connected, more than one input on the pin, the data is not a Painter, Per Axis with
  Source Painter. Builders are refused: "Displace with Source Painter reads the Painter on the node's Painter pin, and
  a Painter needs a realized mesh. Realize the Builder first."

## Tests

`PCGUtils.DynMesh.VertexValue.*`:

- `PainterPinFollowsSource`: pin order (In, [Texture], Selector, Painter), the pin type, optional, single
  connection, which settings are overridable.
- `ApplyModes`: each mode as a number and end to end through Displace.
- `RemapClampAndCurve`: clamp on and off, inline curve, overshooting curve, invert with reversed range, external curve
  asset through Displace.
- `MissingExternalCurveIsAnError`: empty and unloadable external curve, ignored without Remap, empty Input Range.
- `PainterPinErrors`: Painter source with nothing connected; disabled modifier ignores it.
- `SourceVariesDisplacePerVertex`: a per-vertex source on two meshes (one evaluator each), different displacement per
  vertex, colours untouched (absent stays absent, existing colours identical).
- `OnlyAffectedVerticesAreEvaluated`: Displace evaluates exactly the selected vertices once; Extrude exactly the
  vertices of the selected faces.
- `PainterSourceRefusesBuilders`: Builder support follows the source; a Builder with a Painter source is refused with
  the error above and evaluates nothing.
- `SavedNodeBehavesTheSame`: the new settings' defaults, MapValue against the old formula over a sweep, and the old
  black/white Displace example.
- In PCGUtilsPainter: `PainterFitsVertexValuePin` (class and type hierarchy, registry compatibility, Painter pin colour
  and display name unchanged, Paint Vertex Color's pin unchanged), `PainterEvaluatorReducesColour`, `PainterDrivesDisplace`
  (an axis gradient Painter through Displace).

`PCGUtils.DynMesh.Extrude.VertexScaleVariesDistance`: all three Direction Modes on a flat grid, including the boundary
vertices the extrusion re-creates, and the Vertex Color source.

`PCGUtils.DynMesh.VertexValue.Adoption.*` (`PCGUtilsDynMeshVertexScaleAdoptionTests.cpp`, 2026-12-10):

- `PinsPerNodeAndMode`: pin labels and order for Extrude, Inset, Bevel (main pin `Mesh`) and Transform with each
  Vertex Scale source and Enabled state; Displace with Source Texture, Random and Painter, with and without a Vertex
  Scale Painter (one required Painter pin at index 1 for Source Painter); Smooth (no opt-in) has no pin; Source is a
  structural change and Apply Mode is not.
- `PainterRefusesBuilders`: Transform, Inset and Bevel accept Builders off and with Vertex Color, refuse them with a
  Painter (both `SupportsDeferredBuilderProcessing` and `AcceptsBuilderInputs`), report the shared error and
  evaluate nothing; Displace Source Painter refuses with its own reason.
- `TransformBlendsPerVertex`: vertex colours 0, 0.5 and 1 in bands, translation + 90 degree rotation + scale 2, whole
  mesh and selection, against hand-computed positions; weight 2 (Add) extrapolates.
- `InsetScalesPerVertex`: a boundary quad and an interior quad, weights 1, 0.5, 0 and mixed per corner; inner corners
  at `Pre + w (Uniform - Pre)`, valid mesh, no degenerate face, weight 0 gives back the input counts.
- `BevelScalesPerEndpoint`: one cube edge with ends at 1/1, 0.5/0.5 and 0.5/1, Clamp Overlap on and off, every
  generated vertex at 10 x its end's colour from that end; an end at 0 omits the edge with the warning.
- `DisplacePainterSource`: value through Center and Magnitude (Red and Luminance), with a Vertex Color scale, only the
  selected vertices evaluated, the no-value warning, and the three errors.

The PCGUtilsDynMesh tests use a test-only source (`Private/Tests/PCGUtilsDynMeshVertexValueTestSource.h`) because
that module cannot see the Painters.
