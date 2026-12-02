# DynMesh | Extrude Along Path

Built 2026-12-01 at the designer's request. It works like Blender's Curve to Mesh, with a second mode that stretches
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
| `Profile` | Point, one | Profile source | The cross-section: each point's local Y and Z position, in order. Shown as unused in Mesh mode. |
| `Builder` | DynMesh Builder, one | Mesh source | The mesh to stretch. Takes priority over `Static Mesh`. Realized once per segment with a seed box as long as the segment and Width x Height across, so Builder fitting sees the segment's size. Shown as unused in Profile mode. |
| `Out` | DynMesh | | One mesh per path, with the path's tags and `@Data`. |
| `Caps` | DynMesh Selection | Caps output on | Face selection of the end caps, one per mesh. |
| `Seams` | DynMesh Selection | Seams output on | Vertex selection of the welded rings between segments, one per mesh. In Profile mode: the rings at the path points where two segments meet. |

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `Source` | Profile | Profile or Mesh. |
| `Static Mesh` | none (`@Data.Mesh`) | Mesh source when the Builder pin is empty. Input shorthand: an asset picker, or one Static Mesh per path read from `@Data` (Soft Object Path or String). Required on every path in `@Data` mode. |
| `Forward Axis` | X | The mesh axis that runs along the path. X: Y is right, Z up. Y: -X is right, Z up. Z: Y is right, -X up. |
| `Width` | 100 (`@Data.Width`) | Cross-section size along the path's right axis. Input shorthand (number). Must be greater than 0. |
| `Height` | 100 (`@Data.Height`) | Cross-section size along the path's up axis. Input shorthand (number). Must be greater than 0. |
| `Sizing` | Fit To Width/Height | Fit scales the cross-section's bounds to Width x Height about its origin, so the mesh's pivot stays on the path. An axis with no extent (a flat profile) keeps its size. Keep Mesh Size multiplies the cross-section by Width and Height, so set them to 1 to keep the mesh as it is. |
| `Use Point Scale` | on | Point scale Y and Z multiply width and height at each point. |
| `Use Tangents` | on | The path between two points follows the cubic curve of their tangents, and the frame turns with the curve, like a spline mesh. Off: straight segments. |
| `Orientation` | Follow Path | Follow Path: the cross-section faces along the path and each point's up axis rolls it. Point Rotation: each point's rotation is used as it is (X along the path). |
| `Cap Ends` | on | Closes the two ends of an open path. Profile: needs a closed profile (an open one warns). Mesh: keeps the mesh's front faces on the first segment and its back faces on the last. |
| `Flip Normals` | off | Reverses every face. |
| `Hard Edge Angle` | 60 | Edges sharper than this keep split normals: profile corners, and seams of a mesh sweep. |
| **Path** group | | |
| `Path Closed Attribute Name` | IsClosed | Optional `@Data` Boolean on a point path. Without it the path is open. |
| `Read Point Tangents` | off | Read tangents from two point attributes instead of deriving them from neighbours (Catmull-Rom). |
| `Arrive / Leave Tangent Attribute Name` | ArriveTangent / LeaveTangent | Required Vector point attributes, world space, when Read Point Tangents is on. The names match the engine's Create Spline. |
| `Convert World To Actor Local` | on | Brings the paths into the target actor's space. |
| **Profile** group | | |
| `Profile Closed Attribute Name` | IsClosed | Optional `@Data` Boolean on the profile. Without it the profile is closed. |
| `Rings Per Segment` | 0 | Extra rings inside each segment, so a curved segment is followed more closely. |
| `UV Scale` | 0.01 | U runs around the profile and V along the path, both by distance. Caps are planar. |
| `Material ID` / `Cap Material ID` | 0 / 0 | Material IDs of the sides and the caps. |
| **Mesh** group | | |
| `Plane Tolerance` | 0.1 | How close to the bounds min / max plane a vertex must be to count as front / back, and how close two seam vertices must be to weld as a pair. |
| **Output** group | | |
| `Copy Data Attributes` | on | Copies the path's `@Data` onto the mesh. Tags are always carried. |
| **Selection Outputs** | off | `Output Caps` and `Output Seams` add the Caps and Seams pins. Not overridable, because they add pins. |
| **Advanced** | | `Write Mesh ID` stamps a new mesh ID and an operation count of 0. The identity attributes are never copied from the path. |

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
- Corners of straight segments are not mitered: the cross-section at a corner is perpendicular to the bisector and
  keeps its size, so thick shapes thin out at sharp corners.
- Negative point scale turns faces inside out.
- A spline point with broken tangents gives a small kink at that point.
- A Builder sees the segment's chord length, not its curved length.
- Loading a Static Mesh is synchronous and the node runs on the game thread.

## Related nodes

`DynMesh | From SplineMesh` is the older way to deform a static mesh along a spline. It uses the engine's spline mesh
deformation and a boolean union, works on splines only, and does not weld. Prefer Extrude Along Path for new graphs.

Coverage: `PCGUtils.DynMesh.ExtrudeAlongPath.*`.
