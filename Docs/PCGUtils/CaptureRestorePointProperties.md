# Capture / Restore Point Properties

One node (`UPCGUtilsCaptureRestorePointPropertySettings`) stores point properties in point attributes (Capture)
and writes them back later (Restore), so a graph can change a property for a few nodes and then undo it.

## Settings

Everything sits in the one **Settings** header. Each chosen property's controls appear together, directly below
**Properties**, in flag order.

- **Properties** is a set of flags: Density, Z, Bounds, Position, Rotation, Scale, Color, Steepness. Any number can
  be on. Each chosen property shows its attribute name; the others stay hidden.
- **Attribute names** default to `PrevDensity`, `PrevZ`, `PrevPosition`, `PrevBoundsMin` / `PrevBoundsMax`,
  `PrevRotation`, `PrevScale`, `PrevColor`, `PrevSteepness`. Capture and Restore must agree on them.
- **Set a value after capture** (Capture only): Density, Z and Bounds can each be set to a constant once stored
  (`Set Density` + `Density Value`, `Set Z` + `Z Value`, `Set Bounds` + `Bounds Extent`). Each pair sits under its
  property's attribute name.
- **Delete Attributes After Restore** (Restore only, on), last.

## Palette entries

`Capture Density`, `Restore Z` and the rest are the same node with one flag preset; turn more flags on in the
Details panel to handle several properties in one node.

## Rules

- Out is In, mutated: metadata, tags and unchosen properties are kept.
- Each name is validated on its own. A None name, or two chosen properties sharing a name, is an error naming the
  setting; Restore reports the exact attribute that is missing or of the wrong type. On an error the input passes
  through unchanged.
- Nodes saved before the flags existed load with their single property as the one flag set.

Coverage: `PCGUtils.Points.CaptureRestore`.
