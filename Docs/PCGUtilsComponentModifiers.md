# Component Modifiers (2026-11-13)

Status: **slice 1 (runtime) built and tested headless; slices 2-4 not built.** Nothing has been seen in a real
editor yet. Tests: `PCGUtils.Modifiers.*` (`Source/PCGUtilsComponents/Private/Tests/PCGUtilsComponentModifierTests.cpp`).
Code: `Source/PCGUtilsModifiers/{Public,Private}/Modifiers/` (module `PCGUtilsModifiers`; the Get nodes that apply stacks are in `PCGUtilsComponents`). Until slice 2, modifiers are added through the component's
**Modifiers** array in the Details panel, with no custom header row and no viewport preview.

A Blender-style modifier stack that lives on a PCGUtils component and changes what
PCG reads from that component. A Get node sees the result of the stack instead of the raw component. One marker
with an Array modifier comes out of `Get Marker Data` as a row of markers. One half-drawn path with a Mirror
modifier comes out of `Get PCG Path Data` as a symmetrical closed path.

Modifiers never change the component. The stack takes the component's data in and gives modified data out. It
does not write back to the component's own settings, such as its closed-loop flag or transform.

## Modifier nodes (2026-12-12)

The same modifiers run as PCG nodes, from this module (`Elements/PCGUtilsModifierElement.h`):

| Node | Runs |
| --- | --- |
| **Modifier \| Array** | One Array modifier. |
| **Modifier \| Mirror** | One Mirror modifier. Has the **Mirror Object** pin. |
| **Modifier \| Stack** | A whole stack: the list a component shows, applied top to bottom. |

The settings a node shows are the modifier object's own, so a node and a component are set up the same way and
share one implementation. A node class only says which modifiers it runs
(`UPCGUtilsModifierElementSettings::GetModifiers`); the base runs them. Adding a modifier class makes it available
in Modifier | Stack with no node code, and a node of its own is a class with one instanced property.

**What the nodes take.** One input pin takes all of these, mixed freely, and each comes out as the same kind of
data with its tags and metadata:

| Input | What runs | Selector pin |
| --- | --- | --- |
| DynMesh, DynMesh Selection | `ModifyMesh`, on the mesh or its selected region | applies |
| Builder | `ModifyMesh`, deferred until the Builder is realised | applies |
| Point data | `ModifyPoints` (the marker form) | ignored |
| Spline data | `ModifyPath`; a modifier that makes several paths gives several outputs | ignored |

On DynMesh and Builder inputs the nodes are DynMesh process nodes (`UPCGUtilsDynMeshProcessBaseSettings`), so the
Selector pin, Selections, Mesh Stats, parallel inputs and deferred Builders work as on any DynMesh node. A
modifier that does not handle a kind of data is skipped for it, with a warning.

**Space.** On a component the modifier space is the component's transform. On a node it is the **Space** setting:
for DynMesh and Builder inputs as on DynMesh | Mirror (Builder Local is the Builder's own frame; on a DynMesh
it falls back to DynMesh Local, the mesh's bounds centre); for points and splines, World is the world origin and
every other choice is the PCG target actor's frame.

**Mirror Object.** Mirror Space on the modifier names components, which a node has none of. On Modifier | Mirror
the optional Mirror Object pin takes that role and is always used when connected: Mirror Plane is then relative to
that object's frame. One point gives its transform; one DynMesh its bounds centre; one Builder its own origin and
axes (for a Builder input, realised for the same seed; for other inputs, as authored in the actor's space).

**On a mesh.**

- *Array.* Transform and Circle apply the copy matrices as they are. Line turns and scales each copy about its
  own bounds centre, and Relative Offset follows the copies' size: with a Scale Step, each copy's corner lands
  Relative Offset x the previous copy's size from the previous copy's corner, so (0, 0, 1) with Scale Step 0.8
  keeps the copies end to end. Merge welds open edges of neighbouring copies within Merge Distance. Write Copy
  Index writes the copy number to a PolyGroup layer named by the copy index attribute name (2026-12-18; when a
  Selection or Selector narrows the node to a region, the mesh must already have a layer of that name). Normals
  are carried through each copy's matrix.
- *Mirror.* Mirrors across each enabled plane in turn. Clip cuts the mesh at the plane first and keeps the side
  Clip Side names (Auto, the default: the side its bounds centre is on). Merge welds the halves along the plane.
  Fuse, Union Tolerance and the mirror side attribute are for paths and markers and are not used on a mesh.

**One implementation with the DynMesh nodes (2026-12-18).** The modifiers hold no mesh code of their own.
`UPCGUtilsArrayModifier::ModifyMesh` works out its copy matrices and calls `PCGUtilsDynMeshArrayOp::AppendCopies`;
`UPCGUtilsMirrorModifier::ModifyMesh` works out its planes and calls `PCGUtilsDynMeshMirrorOp::Apply`. Both live
in `PCGKitchenDynMeshCore` and are what DynMesh | Array and DynMesh | Mirror call. The point and path code of the
modifiers takes its copy matrices, Fit Length count and plane reflection from the same two files. The Mirror
Object pin is declared, checked and read by `FPCGUtilsDynMeshMirrorObject` for both Mirror nodes.

The two pairs are the same operation in two forms. DynMesh | Array and DynMesh | Mirror are for meshes in a graph:
every setting has an override pin, and they take point, spline and bounds inputs. The modifiers are the stackable
form, for a component's stack and the Modifier nodes, and also work on points and splines. What only one side has:

| | DynMesh node only | Modifier only |
| --- | --- | --- |
| Array | Points, Spline and Fit Bounds modes (they need a pin), Keep Original, Copy Transform's pivot and orientation, override pins | Transform mode (a repeated step about the origin), Rotation Step and Scale Step in Line mode, points and paths |
| Mirror | Bounds Relative placement, Mirror Object bounds, Whole Mesh bounds source, override pins | Mirror Space (component frames), Fuse and Union for paths, markers, the mirror side attribute |

Both Arrays have Count, Fit Length, Circle, Relative Offset, Merge, the copy index and a Max Copies limit. Both
Mirrors have up to three planes, the plane cut with a chosen or automatic side, the seam weld and a Mirror Object.

## Where things live

| Piece | Module | What it is |
| --- | --- | --- |
| `UPCGUtilsComponentModifier` | PCGUtilsModifiers | Abstract `EditInlineNew` base. Declares targets and has one virtual per target. |
| `FPCGUtilsModifierStack` | PCGUtilsModifiers | `TArray<TObjectPtr<UPCGUtilsComponentModifier>>` (Instanced) plus `Apply*` helpers. |
| `IPCGUtilsModifierStackOwner` | PCGUtilsModifiers | Interface returning the stack, so any component can opt in. |
| `UPCGUtilsArrayModifier`, `UPCGUtilsMirrorModifier` | PCGUtilsModifiers | The two first modifiers. |
| `UPCGUtilsModifierElementSettings` and the three Modifier nodes | PCGUtilsModifiers | The modifiers as PCG nodes; see Modifier nodes. |
| `FPCGUtilsModifierVisualizerRegistry` | PCGUtilsEditor | `UClass*` → visualizer factory. Lookup walks up the class chain. |
| `FPCGUtilsModifierCustomization` | PCGUtilsEditor | Shared header row: enabled, show visualization, **Edit in Scene**. |
| `UPCGUtilsModifierEdMode` | PCGUtilsEditor | Lightweight editor mode that owns the gizmo while a modifier is being edited. |
| `FPCGUtilsArrayModifierVisualizer`, `FPCGUtilsMirrorModifierVisualizer` | PCGUtilsEditor | Drawing and handles. |

The editor pieces in this table are planned (slice 2) and go in `Source/PCGUtilsEditor/Private/ComponentsEditor/`, the only folder of the editor module allowed to include `PCGUtilsModifiers` or `PCGUtilsComponents` headers; they register from `FPCGUtilsComponentsEditor::Register()`. `PCGUtilsEditor` startup registers each visualizer against its modifier class. That is the only link between a
modifier and its widget. The customization asks the registry whether the modifier's class has a visualizer
registered. If one is, it shows the **Edit in Scene** button. If not, there is no button. A modifier does nothing
special to opt in.

## Targets

```cpp
UENUM(meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EPCGUtilsModifierTarget : uint8 { None = 0, Marker = 1 << 0, Path = 1 << 1, Volume = 1 << 2, Mesh = 1 << 3 };
```

A modifier returns its supported targets from `GetSupportedTargets()` and overrides the matching virtuals:

```cpp
virtual void ModifyPoints (const FPCGUtilsModifierContext&, const UPCGBasePointData* In,  TArray<UPCGBasePointData*>& Out) const;
virtual void ModifyPath   (const FPCGUtilsModifierContext&, const UPCGSplineData* In,     TArray<UPCGSplineData*>& Out) const;
virtual void ModifyVolume (const FPCGUtilsModifierContext&, const UPCGSpatialData* In,    TArray<UPCGSpatialData*>& Out) const;
virtual void ModifyMesh   (const FPCGUtilsModifierContext&, UE::Geometry::FDynamicMesh3& Mesh) const;   // in place
```

`ModifyMesh` changes a mesh in place (the DynMesh, or the selected region of it) and may run on a worker thread
for several meshes at once, so it must only read the modifier. No component feeds a mesh through its stack; the
Modifier nodes are the mesh entry point, and they run each modifier's `ModifyMesh` in turn
(`FPCGUtilsModifierStack::ApplyToMesh`, which nothing called, was removed 2026-12-18).

Each virtual takes one dataset in and gives a list out, because Array and unfused Mirror turn one path into
several. The stack feeds every output of one modifier into the next. The context carries the component, its
transform (the modifier space, as an object's own axes are in Blender), a seed, and a warning sink.

The rule for data a node modifies applies here too. Output is initialised from the input, so `@Data`, tags and
per-point metadata survive. Copies inherit their source point's metadata entry. A modifier that adds an
attribute, such as Array's copy index, exposes the attribute's name as a setting with its own toggle.

A modifier on a component whose kind it does not support shows a warning on the modifier row. The modifier still
saves, and the stack skips it.

## How Get nodes apply the stack

The Get node builds the dataset exactly as it does today, with the component's metadata already written. It then
calls `FPCGUtilsModifierStack::Apply*` and emits each result, with the component's tags on every one.

- **Markers** (`Get Marker Data`, `Get PCG Point Data`): the stack runs on the point data.
- **Paths** (`Get PCG Path Data`, `Get PCG Spline Data`, `Get Shape Path Data`): the stack runs on spline data,
  which keeps exact tangents. In Points mode, each resulting spline's control points are turned back into path
  points. Its tangents go into the same `ArriveTangent`/`LeaveTangent` attributes the node writes now.
  `@Data.IsClosed` is rewritten from each result.
- **Volumes**: the hook is defined, but nothing implements it yet.

Components that get a stack: `UPCGMarkerComponent`, `UPCGSplineComponent`, and every `UPCGPathProviderComponent`
(`UShapePathComponent`, `UImagePathComponent`, and `UCourseShapePathComponent` by inheritance).

Every Get node that runs a stack has an advanced **Suppress Warnings** setting (in the shared component settings):
it stops the stack's warnings being logged, such as Mirror's "path end is farther than Merge Distance from the
plane". The data is the same either way.

Known gap: code that calls `IPCGPathProvider::Execute_GetPCGPathPoints` directly bypasses the stack.

## Array

The controls and modes follow the design of Blender's Array modifier as its manual describes it; the code is
PCGKitchen's own. All math is in modifier space, the component's own frame.

**Step translation.** `D = Relative Offset * BoundsSize + Constant Offset`, where BoundsSize is the input's
local bounds before any copies are made (`max - min` per axis). For a marker, those are its `BoundsMin/Max`.
For a path, they are its points' bounds in component space. Relative Offset defaults to `(1, 0, 0)`. Constant
Offset is off by default. Each offset has its own enable toggle, as in Blender.

**Count.** The fit types work as in Blender:
- **Fixed Count**: the count is the Count setting. Count is clamped to at least 1. The original is copy 0.
- **Fit Length**: the original plus one copy for every whole step that fits in Length (`floor(Length / |step translation|) + 1`). This measures from the start of the
  first copy to the start of the last.
- **Fit Curve**: same formula, with Length replaced by the length of the referenced curve.

A zero step leaves one copy, with a warning.

| Mode | How copy *c* is placed | Edit in Scene |
| --- | --- | --- |
| **Line** | Position is linear: `c * D`. Rotation and scale are iterative: copy *c* has `RotationStep^c` and `ScaleStep^c` applied about its own pivot. The copies' orientation is not preserved when a rotation step is set. The line direction is always `D` and never rotates. | Gizmo on copy 1. Move edits the step, by changing Constant Offset. Rotate edits Rotation Step. Scale edits Scale Step. |
| **Transform** | The role Blender's Object Offset plays: one step turns and scales about the origin, then moves by the Object Offset plus `D`, and copy *c* is that step applied *c* times. Rotation compounds into position, which gives circles, helices, fans and spirals. | Full move/rotate/scale gizmo on copy 1, editing Step. Blender edits this through an empty object. |
| **Circle** | Convenience form of Transform. Copies are rotated about Center around Axis by `Total Angle / Count` per copy. At 360 the copies divide the ring evenly, with no duplicate at the seam. | Move: the center. |
| **Curve** | Count comes from Fit Curve. Copies are spaced `|D|` apart along the referenced curve and aligned to its tangent. This is what Blender gets by stacking Array (Fit Curve) with a Curve modifier. | None. The curve's own spline editor is the handle. |

Optional per-copy attribute: `ArrayIndex` (int32, the copy number *c*, original = 0). Its name is exposed. On a
mesh it is a PolyGroup layer of that name.

**Max Copies** (2026-12-18, advanced, default 4096, the limit that used to be fixed in code): a Count or a fitted
Length that asks for more is cut to this many, with a warning.

Blender's other options:
- **Merge** (Distance, First and Last Copies): for markers, points within Distance of a point from the previous
  copy are dropped. First and Last compares the last copy against the first, which removes a closed ring's seam
  duplicate. For paths, Merge joins consecutive copies whose ends are within Distance into one path. This comes
  in slice 4. Until then, each path copy is its own path.
- **Start / End Cap**: Blender adds a different mesh one step before the first copy and one step
  after the last. Not in v1. If wanted, a cap would be an extra point with its own group ID.
- **UV offset**: no equivalent.

## Mirror

**X / Y / Z** choose the planes. **Mirror Plane** is a transform, editable in the scene with the gizmo (slice 3).
**Fuse** applies to paths only. **Merge Distance** works like Blender's.

- **Mirror Space** (added 2026-11-30) picks the frame Mirror Plane is relative to, as Blender's Mirror Object does:
  **Component** (the default), **Attach Parent**, **Actor (Root Component)**, or **Named Component**, which is a
  scene component on the same actor found by **Mirror Component Name** (its Blueprint variable name). A marker
  usually sits at its component's origin, so in Component space it mirrors onto itself. Actor space mirrors it
  across the actor's planes instead. If the frame is missing, the modifier warns and uses the component. The plane
  is resolved into component space before any mirror math runs, and the frame's scale is ignored.
- **Clip Side** (2026-12-18, shown while Clip is on): **Auto** (the default, the behaviour before) keeps the side the
  input mostly is on; **Positive** and **Negative** name the side by the plane's axis. It applies to paths and meshes.
- **Clip** (paths and meshes, off by default, added 2026-11-30) is Blender's Clip. A mesh is cut at the plane. Path points past a plane are moved onto
  it, so a half shape doesn't have to be drawn exactly on the plane. The side kept is the side most of the path is
  on (the mean signed distance of its points). Clip runs before Fuse on each plane, so clipped ends always join.
  This is snapping the designer turns on, so it gives no warning.

- **Marker**: the original plus its mirror. Rotation and bounds are reflected, so handed things stay handed.
  An optional side attribute is available (`MirrorSide`, name exposed).
- **Path, Fuse off**: two paths, the original and its mirror, with point order reversed so the winding stays
  consistent.
- **Path, Fuse on, open source**: the designer draws half a shape with its ends on the plane. Each end within
  Merge Distance of the plane is joined to its mirrored twin. When both ends join, the result is a **closed**
  path, even though the component itself is an open path. An end that is too far from the plane is not
  joined. It stays apart, and the visualizer draws a warning at that end. Nothing is moved, and no bridging
  segment is made up.
- **Path, Fuse on, closed source**: the result is the union of the two closed shapes, in the path's plane. If
  they don't overlap, the result is two closed paths, with a warning.

## Editing in the scene

**Edit in Scene** on a modifier row activates `UPCGUtilsModifierEdMode` for that component and modifier.
While the mode is active:

- the component's own transform gizmo is hidden. The mode supplies the widget location and takes the input
  deltas, so the gizmo edits the modifier: Array's step, circle center or transform, or Mirror's plane;
- the visualizer draws its handles and a full preview of the stack's result;
- every edit is one undo transaction on the component, and PCG regenerates when the drag ends.

The mode ends when you press the button again, select something else, or the component is deleted.
Undoing the component's creation also ends it. Escape ends it too. An editor mode is used instead of
the component visualizer manager because a component class gets only one visualizer. Splines already
use the engine's spline visualizer, and a mode works the same on every component type.

The modifier's warnings, such as a mirror end off the plane or a Curve mode with no curve, are drawn on the
spot in the viewport. They also go to the PCG graph as node warnings. They never block an edit.

Outside edit mode, the component visualizers draw a faint preview of the stack while the component is selected.
**Show Visualization** on each modifier turns that modifier's part of the preview off.

## How slice 1 was built

These are details not covered above:
- **Paths in the Get nodes.**
  - In Spline mode, a spline component goes into the stack exactly as authored (`UPCGSplineData::Initialize(Component)`).
  - In Points mode, the stack gets the provider's own path points. That way a stacked path and an unstacked path
    are sampled the same way, including the PCG Spline's subdivision.
  - Each result's control points are turned back into path points, and its @Data is copied across with
    `FPCGUtilsModifierHelpers::CopyDataDomain`. That carries ArrayIndex and MirrorSide, and source @Data too.
- **@Data.IsClosed** comes from each result, not from the component. A fused half path reports closed.
- **Mirror defaults**: X on, Fuse on, Merge on, Merge Distance 10 cm. Blender's default is 0.1 cm, which is too small
  to hit by hand in a level viewport.
- **Closed-path union** traces both shapes at Union Tolerance and unions them with `UE::Geometry::PolygonsUnion`
  in the path's own plane. Each vertex's height comes from the nearest traced point. The result is a linear path.
  When the mirror plane lies along the path's plane, there is nothing to union: the modifier warns and keeps the
  two shapes as separate paths.
- **Warnings** reach the PCG graph as node warnings prefixed `Actor.Component:`. Each one that is about a place carries
  its world location, ready for slice 2's viewport drawing.
- **Fixed on the way**: `Get PCG Point Data` had its component filter inverted
  (`FilterComponent(...)` instead of `!FilterComponent(...)`). It skipped every component that matched, which by
  default is all of them.

## Build order

1. Runtime: base, stack, interface, Array (Line, Circle, Transform), Mirror (markers, open/closed paths,
   fuse), stack on three components, five Get nodes. Headless tests on the stack output.
2. Editor: customization, registry, preview drawing in the marker / shape path / spline visualizers.
3. Editor: modifier edit mode plus the Array and Mirror visualizers.
4. Array Curve mode, path merge, volume target.
