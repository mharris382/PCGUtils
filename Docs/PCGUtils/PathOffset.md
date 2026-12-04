# Path | Offset

Built 2026-12-03. Source: `Elements/PCGPathOffset.*` in the `PCGUtils` module. Coverage: `PCGUtils.Path.Offset.*`.
Not yet seen in the editor.

## What it does

Each path on the `In` pin is offset in its plane by a distance.

- **Closed paths** grow (positive Distance) or shrink (negative), whatever their winding. The offset is the engine's
  polygon offset (`UE::Geometry::PolygonsOffset`, Clipper2 in GeometryAlgorithms), which removes the loops a large
  offset makes. So a shrinking path can split into several (a dumbbell's neck pinches off), or vanish when the inset
  is wider than half the path; growing lobes merge, and can enclose a hole.
- **Open paths** become a parallel open path to one side (`Parallel`, the default), or a closed outline round the
  path, |Distance| on both sides (`Outline`). The parallel path is the plugin's own code: each corner is joined the
  same way as a closed path's (Mitre, Round, Square). The outline is the engine's open-path stroke.

Distance 0 passes each path on unchanged. An input that comes out empty logs a warning naming the input and the
distance, and emits nothing.

## Side convention

For an open path, positive Distance is the right of travel, where right = Plane Normal x direction of travel. With
Plane Normal up (Z) and a path running along +X, right is +Y. Closed paths ignore the side: positive is always out.

## Pins

| Pin | Type | Meaning |
| --- | --- | --- |
| `In` | Point, many | One path per data, in point order. `@Data.IsClosed` (see Closed Attribute Name) marks it closed. |
| `Out` | Point | Zero or more paths per input, in input order. |

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `Distance` | 10 (`@Data.OffsetDistance`) | Input shorthand: a constant, or a required numeric `@Data` attribute per path. A missing attribute fails that path; the constant is not a fallback. Must be finite. |
| `Join` | Mitre | How convex corners turn. Mitre: edges extended until they meet, up to Mitre Limit, then squared off. Round: an arc of radius \|Distance\|. Square: corners turning more than 90 degrees are cut flat \|Distance\| beyond the corner (Clipper2's Square join). Concave corners always meet where the offset edges cross. |
| `Mitre Limit` | 4 | Largest distance a mitred corner may move, as a multiple of \|Distance\| (1 / cos(turn / 2): 1.414 at 90 degrees, 2 at 120, 4 at about 151; the SVG miter-limit measure). Must be 1 or more. |
| `Round Segments Per Quarter` | 8 | Segments per 90 degrees of arc for Round joins and Round outline ends. At least 1. |
| **Plane** group | | |
| `Plane` | Normal | Normal: offset square to Plane Normal; points keep their height along it, so a path on a hill is offset in plan. Fit To Points: a plane fitted to each path (Newell's method), turned to face Plane Normal's side. |
| `Plane Normal` | (0, 0, 1) | World direction, any non-zero length. Also decides an open path's right. |
| **Path** group | | |
| `Closed Mode` | From Attribute | How to tell whether a path is closed, as in Path \| Neighbor Attributes. |
| `Closed Attribute Name` | IsClosed | Optional `@Data` Boolean read in From Attribute mode (missing means open). Written as true on every closed output, so path nodes downstream treat it as closed. |
| `Open Path Mode` | Parallel | Parallel or Outline. |
| `Outline Ends` | Butt | Outline ends: Butt (cut at the end points), Square (\|Distance\| beyond them), Round (half circles). |
| **Output** group | | |
| `Inheritance` | Interpolate | How output points get attributes and point properties. Interpolate: each output point maps to the nearest place on the source path; attributes that allow interpolation and density, colour, bounds, steepness, scale and rotation are blended between the two source points either side, everything else comes from the nearer one. Nearest: everything from the nearest source point. None: default values. `@Data`, tags and the target actor are always kept. |
| `Output Piece Index` / `Piece Index Attribute Name` | off / PieceIndex | Optional `@Data` Integer32: 0, 1, 2 ... over the outputs made from one input. |
| `Output Is Hole` / `Is Hole Attribute Name` | off / IsHole | Optional `@Data` Boolean: true for a closed output that bounds a hole inside another output. |

Every output is initialised from its input (`@Data`, tags, target actor). Positions are new, so spatial data is not
inherited.

## Errors

Each failed rule is its own message, prefixed `Path | Offset:`: Mitre Limit below 1; Round Segments Per Quarter below
1; a zero or non-finite Plane Normal; Closed Attribute Name None in From Attribute mode; the closed attribute present
but not a Boolean; a closed path with fewer than 3 points; an open path with fewer than 2; a non-finite Distance; Fit
To Points on collinear points; a closed path that encloses no area in its plane.

## Limits

- The offset is two-dimensional. Each output point's height off the offset plane (along Plane Normal, or along the
  fitted normal in Fit To Points) is interpolated from the nearest place on the source path, so a path on a slope
  stays on it, but the offset distance is measured in plan, not along the slope.
- Closed-path offsets go through Clipper2, which works on an integer grid internally; vertices are quantised to it.
- The parallel open path does not remove its own loops: a distance larger than a tight bend's radius makes the
  parallel path cross itself there. Use Outline when that matters.
- Splines are not read; convert them to points first.

## Recipes

- **Rim or wall band:** offset a closed outline by -t with Mitre joins, then use both paths (outer and inset) as the
  two edges of a band.
- **Sidewalk along a road:** an open centreline offset by +w and -w with Parallel gives the two kerbs.
