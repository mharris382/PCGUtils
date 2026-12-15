# DynMesh | Extrude Along Path

Built 2026-12-01 at the designer's request; mitred corners added 2026-12-03. It works like Blender's Curve to Mesh, with a second mode that stretches
a whole 3D mesh along the path instead of a flat profile. Source: `Elements/Creation/PCGDynMeshExtrudeAlongPath.*`
(the node) and `Geometry/PCGUtilsDynMeshPathSweep.*` (the geometry, no PCG dependency) in `PCGUtilsDynMesh`.

## What it does

Each path on the `Paths` pin becomes one DynMesh. There are two sources:

- **Profile.** A 2D shape is placed at every path point and the rings are bridged with quads.
- **Mesh.** One copy of a mesh is laid over every path segment. The mesh's bounds along its forward axis are stretched
  to the segment: bounds min sits on the segment's start point and bounds max on its end point. Middle vertices follow
  the segment's curve, the faces between copies are removed, and neighbouring copies are welded into one surface.

`Width` and `Height` size the cross-section. Each path point's scale (Y for width, Z for height) multiplies them at
that point, so point scale shapes the mesh along the path.

The mesh is in the PCG target actor's local space, like other creation nodes. This is a creation node: it has no
DynMesh input, so there is no selection to honour and no Selector pin.

## Pins

| Pin | Type | Used | Meaning |
| --- | --- | --- | --- |
| `Paths` | Point or Spline, many | always (required) | One mesh per path. Point data is a path in point order; `@Data.IsClosed` (see Path Closed Attribute Name) marks it closed. A spline gives its own points, tangents, rotations, scales and closed state. |
| `Profile` | Point, one | Profile source | The cross-section: each point's local Y and Z position, in order. Each point's `$Color` tints its line along the sweep. Required in Profile mode: until it is connected the node does nothing, without an error. Shown as unused in Mesh mode. |
| `Builder` | DynMesh Builder, one | Mesh source | The mesh to stretch. Takes priority over `Static Mesh`. Realized once per segment with a seed box as long as the segment and Width x Height across, so Builder fitting sees the segment's size. Required in Mesh mode while no `Static Mesh` is set (with one, or with `Static Mesh` read from `@Data`, it is optional). Shown as unused in Profile mode. |
| `Out` | DynMesh | | One mesh per path, with the path's tags and `@Data`. |
| `Caps` | DynMesh Selector (Bound) | Caps output on | The end caps of an open path. Faces natively. |
| `Sides` | DynMesh Selector (Bound) | Sides output on | Every swept face that is not a cap. Faces natively. |
| `Cap Rim` | DynMesh Selector (Bound) | Cap Rim output on | The edges where the caps meet the sides. Edges natively. |
| `Seams` | DynMesh Selector (Bound) | Seams output on | The rings where two segments meet: the welded seams of a mesh sweep, the rings at the path points of a profile sweep (not the extra Rings Per Segment). Edges natively; set the row's domain to vertices for the ring vertices. |

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `Source` | Profile | Profile or Mesh. |
| `Static Mesh` | none (`@Data.Mesh`) | Mesh source when the Builder pin is empty. Input shorthand: an asset picker, or one Static Mesh per path read from `@Data` (Soft Object Path or String). Required on every path in `@Data` mode. |
| `Forward Axis` | X | The mesh axis that runs along the path. X: Y is right, Z up. Y: -X is right, Z up. Z: Y is right, -X up. |
| `Width` | 100 (`@Data.Width`) | Cross-section size along the path's right axis. Input shorthand (number). Must be greater than 0. |
| `Height` | 100 (`@Data.Height`) | Cross-section size along the path's up axis. Input shorthand (number). Must be greater than 0. |
| `Sizing` | Fit To Width/Height | Fit scales the cross-section's bounds to Width x Height about its origin, so the mesh's pivot stays on the path. An axis with no extent (a flat profile) keeps its size. Keep Mesh Size leaves the profile or mesh at the size it was made; Width and Height are then only the bounds a Builder is realized with. |
| `Point Color To Vertex Color` | on | Point-data paths and profiles: each point's `$Color` becomes vertex colour. A path point's colour tints the cross-section there and blends along the segment to the next point. Path colour, profile colour and any vertex colour the Builder or Static Mesh already has are multiplied. Points that are all white change nothing and add no colour layer. Splines have no point colour. |
| `Use Point Scale` | on | Point scale Y and Z multiply width and height at each point. |
| `Use Tangents` | on | The path between two points follows the cubic curve of their tangents, and the frame turns with the curve, like a spline mesh. Off: straight segments. |
| `Orientation` | Follow Path | Follow Path: the cross-section faces along the path and each point's up axis rolls it. Where the path runs nearly parallel to that up axis (a vertical path whose points face up) the roll is ill defined and the shape twists, up to half a turn between two points. Minimum Twist: faces along the path and turns as little as possible from one point to the next (parallel transport, Blender's Minimum twist), so it never flips whichever way the path runs; only the first point's up axis is read, for the starting roll, and on a closed path the roll left over at the seam is spread evenly along it. Point Rotation: each point's rotation is used as it is (X along the path). |
| `Cap Ends` | on | Closes the two ends of an open path. Profile: needs a closed profile (an open one warns). Mesh: keeps the mesh's front faces on the first segment and its back faces on the last. |
| `Flip Normals` | off | Reverses every face. |
| `Hard Edge Angle` | 60 | Edges sharper than this keep split normals: profile corners, and seams of a mesh sweep. |
| **Corners** group | | |
| `Corner Mode` | Mitre (Legacy on nodes saved before 2026-12-03) | Mitre: at a corner the cross-section lies on the bisector plane and is stretched by 1 / cos(turn / 2), so the shape keeps its full width measured square to each leg (a picture-frame mitre). A closed path's seam point is mitred too. Legacy: square to the bisector and not stretched, so a thick shape is narrower across the corner by cos(turn / 2) (0.71 at 90 degrees). Mitre applies with Orientation Follow Path and Minimum Twist. |
| `Mitre Limit` | 4 | Largest stretch, as the ratio 1 / cos(turn / 2), the same measure as an SVG stroke's miter limit (1.414 at 90 degrees, 2 at 120, 4 at about 151). A sharper corner is stretched by the limit only, so it is thinner there, and the node warns ("needs a mitre ratio of ..."). Must be 1 or more. |
| `Sharp Angle Threshold` | 60 | With Use Tangents on and derived tangents, a point where the path turns by at least this many degrees is a corner: the path runs straight into and out of it and it is mitred. Smaller turns stay curved, so a sampled arc stays smooth. Spline and read tangents are used as given. With Use Tangents off every point is a corner. 180 turns sharpening off. Must be from 0 to 180. |
| **Path** group | | |
| `Path Closed Attribute Name` | IsClosed | Optional `@Data` Boolean on a point path. Without it the path is open. |
| `Read Point Tangents` | off | Read tangents from two point attributes instead of deriving them from neighbours (Catmull-Rom). |
| `Arrive / Leave Tangent Attribute Name` | ArriveTangent / LeaveTangent | Required Vector point attributes, world space, when Read Point Tangents is on. The names match the engine's Create Spline. |
| `Convert To Local Space` (top of the panel, Space header) | on | Brings the paths into the target actor's space. |
| **Profile** group | | |
| `Profile Closed Attribute Name` | IsClosed | Optional `@Data` Boolean on the profile. Without it the profile is closed. |
| `Rings Per Segment` | 0 | Extra rings inside each segment, so a curved segment is followed more closely. |
| `UV Scale` | 0.01 | U runs around the profile and V along the path, both by distance. Caps are planar. |
| `Material ID` / `Cap Material ID` | 0 / 0 | Material IDs of the sides and the caps. |
| **Mesh** group | | |
| `Plane Tolerance` | 0.1 | How close to the bounds min / max plane a vertex must be to count as front / back, and how close two seam vertices must be to weld as a pair. |
| **Output** group | | |
| `Copy Data Attributes` | on | Copies the path's `@Data` onto the mesh. Tags are always carried. |
| **Selection Outputs** | off | Caps, Sides, Cap Rim and Seams: named Selection Outputs (see `Docs/PCGUtilsDynMesh.md`, "Selection Outputs"). Each enabled row adds its own gold pin carrying one bound Selector for every mesh the node made. They read a region layer the node writes while any of them is on: 1 cap, 2 / 3 side faces of even / odd segments, 4 the last segment of a closed path with an odd segment count (so every join is a border between two values). Not overridable, because they add pins. Nodes saved with the old Output Caps / Output Seams toggles (DynMesh Selection pins) load with Caps / Seams on, under the same pin labels; Seams keeps the vertex domain. A wire from the old pins into a node's main mesh input must move to that node's Selector pin. |
| `Region Layer Name` | None | Advanced, under Selections. The extended PolyGroup layer the outputs read. None uses `PCGUtils.Regions.<node path>`. |
| **Advanced** | | `Write Mesh ID` stamps a new mesh ID and an operation count of 0. The identity attributes are never copied from the path. `Suppress Warnings` (off) stops the warnings for clamped mitre corners, seams merged by nearest position and Cap Ends on an open profile; the mesh is the same and errors still log. |

## Side convention

Profile +Y is the right of travel and profile +Z is up. For a path running along +X with Z up, profile +Y lands on
world +Y. To put the profile on the other side of the path (for example the inside of a turn that bends to the
left), negate the profile's Y or reverse the path. Pinned by
`PCGUtils.DynMesh.ExtrudeAlongPath.ProfilePlusYIsRightOfTravel`.

## Mesh mode in detail

**Front and back.** Vertices within `Plane Tolerance` of the bounds min plane of the forward axis are the front;
those near the bounds max plane are the back. A face whose three vertices are all front (or all back) is an end face.

**Interior faces.** End faces between two segments are removed. On an open path the first segment's front faces and the
last segment's back faces stay when `Cap Ends` is on. A closed path keeps none.

**Placement.** Each vertex has a fraction t along the forward axis (front is 0, back is 1) and a cross-section offset.
Its position is the segment's curve at t plus the offset, rotated by the frame at t and scaled by the point scales
interpolated at t. Front and back vertices use the point frames exactly, so neighbouring copies meet.

**Welding.** The back ring of each segment is matched to the front ring of the next by cross-section offset (within
`Plane Tolerance`) and welded with the module's weld core (`PCGUtilsMeshWeld`), which never deletes triangles. When
the rings match one to one the weld is exact.

**Mismatch fallback.** When the rings do not match (different counts, or the same count in different places), the node
does not fail. Each unmatched vertex joins the nearest vertex position on the other ring, and the node logs one warning
per path naming the path, the first mismatched segment and the number of vertex positions on each side. The result is
a closed surface, but faces may be pinched near that seam.

**Attributes.** UVs, vertex colours, material IDs and PolyGroups of the source are kept on every copy (each copy gets its
own PolyGroup IDs). Normals keep the source's hard-edge layout and are recomputed for the bent shape, then averaged
across seams where the two sides are within `Hard Edge Angle`. Materials come from the Static Mesh, or from the first
segment's Builder result.

## Limits

- Mesh mode does not add vertices. A mesh with no middle vertices along its forward axis cannot bend; give it
  subdivisions (a Builder's Steps) if the path curves. A `Subdivisions Along Segment` option would remove this limit.
- Mitre is skipped under Orientation Point Rotation (each point's rotation is used as it is), and Legacy keeps the old
  unmitred corners.
- A mitred corner sharper than Mitre Limit is thinner than the legs (with a warning). There is no bevel or round join.
- Rings Per Segment rings that lie closer to a corner than half the cross-section width fold back on the inner side of
  the turn, because each ring is square to its segment. Keep extra rings off short segments next to sharp corners.
- Negative point scale turns faces inside out.
- A spline point with broken tangents gives a small kink at that point.
- A Builder sees the segment's chord length, not its curved length.
- Loading a Static Mesh is synchronous and the node runs on the game thread.

## Related nodes

`DynMesh | From SplineMesh` is the older way to deform a static mesh along a spline. It uses the engine's spline mesh
deformation and a boolean union, works on splines only, and does not weld. Prefer Extrude Along Path for new graphs.

Coverage: `PCGUtils.DynMesh.ExtrudeAlongPath.*`.
