# Per-vertex amounts (Vertex Scale modifier)

A DynMesh process node with one amount per mesh (a constant, or an `@Data` value through an input shorthand) can
let that amount vary per vertex. The node embeds `FPCGUtilsDynMeshVertexScaleModifier` (shown as **Vertex Scale**
in the Details panel). For each vertex the node affects, the modifier reads a value, shapes it, and combines it
with the amount.

Nodes that have it: **DynMesh | Displace** (varies Magnitude) and **DynMesh | Extrude Faces** (varies Distance).
Inset Faces and Bevel Edges do not have it yet; [Nodes without it](#nodes-without-it) says why and what it would
take.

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

Vertices the node does not affect are never evaluated: Displace evaluates the selected vertices (every vertex
without a selection), Extrude evaluates the vertices of the faces it extrudes.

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

- **Game thread, once per execution** (`CreateProcessOperation`): `PCGUtilsDynMeshVertexScale::Resolve` validates
  the settings, loads the external curve, copies the curve in effect and reads the Painter pin. The result
  (`FPCGUtilsDynMeshVertexScaleResolved`) is stored in the operation and is immutable afterwards.
- **Inside the operation, per input** (possibly parallel, see [ParallelInputs.md](ParallelInputs.md)):
  `EvaluateForInput` creates one evaluator, prepares it on that input's unmodified mesh and evaluates the
  affected vertices into an `FPCGUtilsDynMeshVertexScaleValues` (per vertex ID). Each invocation has its own
  evaluator, so nothing is shared between inputs. Painter `CreateOperation` / `Initialize` / `Prepare` already run
  from parallel workers in Paint Vertex Color.
- The resolved data holds a raw pointer to the Painter (node input data, alive for the execution). That is why a
  Painter source refuses Builders: a deferred Builder chain would run the operation later, from another context.
  A Vertex Color source keeps whatever Builder support the node had.

### Adopting it in a node

```cpp
// Settings (.h)
UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="...", meta=(PCG_Overridable))
FPCGUtilsDynMeshVertexScaleModifier VertexScale;

// Operation (.h): the resolved modifier
PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleResolved VertexScale;

// InputPinProperties: after every required pin and the Selector
PCGUtilsDynMeshVertexScale::AddPainterPin(Pins, VertexScale);

// GetChangeTypeForProperty
if (PCGUtilsDynMeshVertexScale::IsPinChange(Event, GET_MEMBER_NAME_CHECKED(USettings, VertexScale)))
    ChangeType |= EPCGChangeType::Structural;

// SupportsDeferredBuilderProcessing / GetBuilderInputRejectionReason (if the node accepts Builders)
return ... && !PCGUtilsDynMeshVertexScale::UsesPainter(VertexScale);
if (PCGUtilsDynMeshVertexScale::UsesPainter(VertexScale)) return PCGUtilsDynMeshVertexScale::GetBuilderRejectionReason();

// CreateProcessOperation (game thread)
if (!PCGUtilsDynMeshVertexScale::Resolve(Context, VertexScale, Operation->VertexScale)) return nullptr;

// Execute, before the mesh changes, for exactly the vertices the node will move
PCGUtilsDynMeshVertexScale::FPCGUtilsDynMeshVertexScaleValues Values;
if (VertexScale.IsEnabled() && !PCGUtilsDynMeshVertexScale::EvaluateForInput(VertexScale, Invocation.Context,
        Invocation.MeshData, Mesh, Invocation.InputIndex, Invocation.InputCount, &AffectedVertices, Values))
    return false;
const double Amount = Values.Apply(VertexID, BaseAmount); // BaseAmount when not evaluated or disabled
```

Only adopt it where the operation can really take a different amount at every vertex. An operator that takes one
number for the whole region needs the work described below first.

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

## Nodes without it

- **Inset Faces.** `FInsetMeshRegion::ApplyInset` builds one offset line per boundary edge at a single
  `InsetDistance` (`ComputeInsetLineSegmentsFromEdges(Mesh, LoopEids, InsetDistance, InsetLines)` in
  `Operations/PolyEditingEdgeUtil.h`), intersects consecutive lines to place the inset vertices
  (`SolveInsetVertexPositionsFromInsetLines`), then optionally runs a Laplacian interior solve and reprojects onto
  the original surface. A per-vertex amount has to enter before the line intersection. What it would take: a copy
  of `ApplyInset` (about 300 lines including the disconnect, stitch, UV and interior-solve parts) whose line step
  offsets each edge by its own distance (for example the mean of its two end values); the engine's solver can be
  reused unchanged because it only takes the lines. A cheaper post-pass (scale each inner vertex's displacement
  from its base-loop vertex by `value`) is exact only with Reproject off, Solve Region Interiors off and Softness 0,
  since the inset corner moves linearly with the distance only then; it would need the base-loop / inset-loop
  correspondence the region info exposes (about 80 lines), and is not worth adding as a mode that silently changes
  meaning with three other settings.
- **Bevel Edges.** `FMeshBevel` takes one `InsetDistance`, and the node runs it through the amount clamp
  (`PCGUtilsDynMeshBevelClamp` on `PCGUtilsDynMeshAmountClamp::Resolve`). The clamp already composes per-source-vertex
  amounts in Regional mode: it measures each moving vertex's linear trajectory from two native bevels and builds the
  result with a different amount per source vertex (`FResult::VertexAmounts`, `bUsedRegionalTemplate`). What it would
  take: expose that composition as an entry point that accepts requested per-vertex amounts (requested amount =
  `Apply(Distance, value)` per source vertex) instead of solving for them, then run the existing intersection
  validation and back-off on the composed mesh so the clamp still limits each vertex. That is a change to the shared
  amount-clamp library (roughly 100-150 lines in `PCGUtilsDynMeshAmountClamp.cpp` plus the adapter), and it should
  come with its own tests for overlaps, so it was left for a separate change.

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

The PCGUtilsDynMesh tests use a test-only source (`Private/Tests/PCGUtilsDynMeshVertexValueTestSource.h`) because
that module cannot see the Painters.
