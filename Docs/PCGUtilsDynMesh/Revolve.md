# DynMesh | Revolve Path / Revolve Spline

Built 2026-12-16 at the designer's request, for procedural stemware and turned banisters. It is Modeling Mode's
**Revolve Path** and **Revolve Spline** tools as one PCG node, running the same engine code. Source:
`Elements/Creation/PCGDynMeshRevolve.*` in `PCGUtilsDynMesh`; the geometry is the free function
`PCGUtilsDynMeshRevolve::Revolve` in the same header, with no PCG dependency.

## What it does

Each profile on the `In` pin is turned round an axis, like wood on a lathe, into one DynMesh. A profile drawn from the
foot of a glass to its rim becomes the glass; a profile of beads and coves becomes a baluster.

The node has two palette entries, one class:

| Palette entry | `In` takes | Extra settings |
| --- | --- | --- |
| `DynMesh \| Revolve Path` | Paths: point data, points in path order. `@Data.IsClosed` (see Closed Attribute Name) marks a loop. | |
| `DynMesh \| Revolve Spline` | Splines. | `Spline Sampling`, `Error Tolerance`, `Max Sample Distance`, and the `Spline Up` axis mode. |

The entry sets `Input Splines`, which changes the `In` pin's type. The mesh is in the PCG target actor's local space, as
with the other creation nodes. This is a creation node: it has no DynMesh input, so there is no selection to honour and
no Selector pin.

### How it matches the engine

Both Modeling Mode tools gather a profile and then run identical code: `URevolveProperties::ApplyToCurveSweepOp`
(MeshModelingTools) sets up an `FCurveSweepOp` (ModelingOperators), which runs `FProfileSweepGenerator` and fills the
end faces. This node does the same, step for step:

1. An open profile with `Close Path To Axis` on gets a point on the axis level with each end, so it closes into a loop.
   (Unlike the tools, an end already on the axis does not get a second point there.)
2. The profile is reversed if it is not counter-clockwise about the axis, so faces always point out
   (`RevolveUtil::ProfileIsCCWRelativeRevolve`). `Flip Mesh` and `Reverse Direction` toggle that.
3. The sweep frames are generated round the axis (`RevolveUtil::GenerateSweepCurve`), rising by the height offset.
4. Profile points within `Axis Weld Tolerance` of the axis are moved onto it and share one vertex (not with a height
   offset). A full turn with no height offset is welded at its seam.
5. `FCurveSweepOp` builds the surface and fills the two end faces of a partial revolve of a closed profile.

Geometry Script's own `AppendRevolvePath` is a different, simpler generator (a 2D profile round a fixed Z axis,
ear-clipped caps only), so it was not used.

## Pins

| Pin | Type | Meaning |
| --- | --- | --- |
| `In` | Point (Revolve Path) or Spline (Revolve Spline), many | One mesh per profile. Required. |
| `Out` | DynMesh | One mesh per profile, with the profile's tags and `@Data`. |

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `Input Splines` | set by the palette entry | Off: paths. On: splines. Not overridable (it changes the pin type). |
| `Closed Attribute Name` | IsClosed | Paths only. Optional `@Data` Boolean; without it a path is open. |
| `Spline Sampling` | Max Error | Splines only. Control Points: one profile point per spline point. Max Error: as many as keep within `Error Tolerance` of the curve. Uniform Spacing: evenly spaced, no further apart than `Max Sample Distance`. |
| `Error Tolerance` | 1 | Max Error sampling, world units. Must be greater than 0. |
| `Max Sample Distance` | 10 | Uniform Spacing, world units. Must be greater than 0. |
| **Axis** group | | |
| `Axis Mode` | Local Z | Local Z: the Z axis through the origin of the mesh space (the target actor's pivot and up axis; world Z through the world origin with Convert To Local Space off). Spline Up: the spline's own Z axis through its origin, so the axis moves with the spline (Revolve Spline only). Fit Endpoints: the line from the first profile point to the last, for a profile drawn from axis to axis. Explicit: `Axis Origin` and `Axis Direction`. |
| `Axis Origin` | (0, 0, 0) (`@Data.RevolveAxisOrigin`) | Explicit mode. A point on the axis, in the profile's space (world, converted like the profile). Input shorthand (Vector). Required on every profile in `@Data` mode. |
| `Axis Direction` | (0, 0, 1) (`@Data.RevolveAxisDirection`) | Explicit mode. Need not be normalized; zero is an error. Input shorthand (Vector). Required on every profile in `@Data` mode. |
| **Revolve** group | | |
| `Degrees` | 360 | How far round to revolve. Must be greater than 0. Above 360 needs a Height Offset (a spring); without one 360 is used and the node warns. The node subtitle shows a partial revolve. |
| `Degrees Offset` | 0 | Where a partial revolve starts. |
| `Explicit Steps` | off | On: `Steps` sets the step count. Off: enough steps that none covers more than `Max Degrees Per Step`. |
| `Steps` | 24 | At least 1; a full turn needs at least 3. |
| `Max Degrees Per Step` | 15 | Must be greater than 0. |
| `Height Offset Per Degree` | 0 | Distance along the axis per degree. Non-zero makes a spiral or spring; points are then not welded on the axis. |
| `Reverse Direction` | off | Clockwise instead of counter-clockwise looking down the axis. |
| **Shape** group | | |
| `Close Path To Axis` | on | Open profiles: join both ends to the axis, so the result is closed top and bottom. Does nothing on a closed profile (the node warns). |
| `Path At Midpoint` | off | Places the profile in the middle of the first step and pushes it out, so the flat faces touch it. With few steps this gives flat-sided columns: 4 square, 6 hexagonal, 8 octagonal. |
| `Axis Weld Tolerance` | 0.1 | Profile points this close to the axis move onto it and share one vertex. Must be 0 or more. |
| `Flip Mesh` | off | Inside out. Orientation is otherwise automatic. |
| `End Fill` | Delaunay | The two end faces of a closed profile revolved less than a full turn: None, Delaunay, Ear Clipping or Centre Fan (convex outlines only). |
| **Surface** group | | |
| `Sharp Normals` | off | Faces meeting at more than `Sharp Normals Angle` keep split normals. |
| `Sharp Normals Angle` | 30 | 0 to 90. |
| `PolyGroups` | Per Face | Per Shape, Per Face (one per quad), Per Step (one wedge per step), Per Profile Segment (one ring per segment). End faces always get their own groups. |
| `Quad Split` | Compact | Compact: along the shorter diagonal. Uniform: always the same diagonal. |
| `Material ID` | 0 | On every triangle. Must be 0 or more. |
| `UV Scale` | 1 | UVs are multiplied by this. |
| `World Space UVs` | off | On: 1 UV unit is 100 world units times UV Scale, the same on every mesh. Off: each mesh's UVs span 0 to 1. |
| `Flip V` | off | Flips V (along the profile). |
| **Output** group | | |
| `Copy Data Attributes` | on | Every `@Data` attribute of the profile is copied onto its mesh. |
| `Convert To Local Space` (top of the panel) | on | Brings the profiles into the target actor's space. |
| `Write Mesh ID`, `Identity` (Advanced) | on | Mesh identity, as on every creation node. |
| `Suppress Warnings` (Advanced) | off | Silences the warnings below. The mesh is the same either way. |

## Errors and warnings

Errors, each naming the setting or input and its value: `Degrees`, `Steps`, `Max Degrees Per Step`, `Axis Weld
Tolerance`, `Sharp Normals Angle`, `Material ID`, `Error Tolerance` and `Max Sample Distance` out of range; Spline Up on
Revolve Path; a profile with fewer than 2 points (3 when closed); a full turn with fewer than 3 steps; every profile
point on the axis; Fit Endpoints with coinciding ends; a zero Axis Direction; a missing or mistyped `@Data` axis
attribute in `@Data` mode. A failed input is skipped; the others still produce meshes.

Warnings (the mesh is still built): the profile has points on both sides of the axis, so the surface passes through
itself; Degrees above 360 without a height offset; Close Path To Axis on a closed profile.

## Recipes

- **Wine glass.** A path from the foot's rim in to the stem, up the stem, out along the bowl's outside, over the lip and
  back down the inside. `Close Path To Axis` on closes the foot and the bowl's floor. Vary the profile's points from
  `@Data`; the revolve stays the same.
- **Square or octagonal baluster.** `Explicit Steps` on, `Steps` 4 or 8, `Path At Midpoint` on, `Sharp Normals` on.
- **Many balusters.** Revolve one profile, then copy the mesh to the rail points downstream; revolving per point is
  slower and gives the same mesh.
- **Spring.** A small closed loop off the axis, `Degrees` 720 or more, `Height Offset Per Degree` greater than 0.
- **A twisted (barley) baluster is not a revolve**: sweep a circle along a helix with `DynMesh | Extrude Along Path`.

## Not yet

Named Selection Outputs (`Caps`, `Sides`, `Ends`) and a profile point attribute for material IDs per segment are
phase 2 (plan: vault `Excalidraw/PCGUtils/DynMesh Revolve (Plan).md`).

Coverage: `PCGUtils.DynMesh.Revolve.*` (PCGUtilsTests).
