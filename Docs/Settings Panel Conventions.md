# Settings Panel Conventions

How the Details panel of every PCGUtils node is laid out. Applies to every `UPCGSettings` subclass in the plugin and to every struct shown inside one.

The model is PCGEx: one **Settings** header holds everything specific to the node, in the order a user sets it. Features inherited from a base class, and rarely used ones, sit in their own headers below it.

## How the engine orders and groups properties

- Headers appear in the order their first property is met, the node's own class first, then each parent class in turn. So a node's own `Settings` properties come first without any `PrioritizeCategories`.
- Inside a header, properties appear in declaration order. Declaration order is the display order.
- `Category="Settings|Group"` makes a collapsible group *inside* the Settings header.
- A struct property with `ShowOnlyInnerProperties` is flattened: each member appears under **the member's own** `Category`, as a top-level header. The category on the struct property itself is ignored for the members. Member categories of a flattened struct therefore follow these rules too. One exception: a member whose `Category` is the struct's own name (without the `F`, for example `PointComponentData`) goes under the struct property's category instead. Structs that components flatten under their own header use this (see Not covered).
- A struct property without `ShowOnlyInnerProperties` is one expandable row; member categories become groups inside that row.
- `UPCGSettings` has a `Seed` in `Settings` that hides when the node does not use a seed. A node with nothing of its own in `Settings` shows an empty Settings header.

## Rules

1. **Node-specific properties go in `Settings`.** The properties a user sets first (mode, operation, the main amount) sit at the root of `Settings`, in the order they are set.
2. **Groups are `Settings|<Group>`.** Make a group only for three or more related properties, or for a switch and the properties it controls. Aim for no more than five groups on a node. Group names are short Title Case nouns and never repeat the node name.
3. **A property sits directly below the property that shows or enables it, in the same group.** No setting in one header may change what is visible in another header. If the controlling property belongs to a base class, the dependent property takes the base class's category.
4. **Flow inside Settings:** what the node does, then how (options), then what it writes.
5. **Standard group names.** Use these when they fit, and do not invent a synonym:
   - `Settings|Output`: what the main output carries (attributes written, tags, naming).
   - `Settings|Selection Outputs`: optional selection or selector output pins and their tags. Replaces `Output Selectors`.
   - `Settings|Attributes`: names of attributes the node reads.
   - `Settings|Filtering`, `Settings|Space`, `Settings|Seed`, `Settings|Fitting`, `Settings|UVs`, `Settings|Materials` where the content matches.
6. **Base-class and rarely used features get their own header below Settings.** The fixed names are:
   - `Selection Input`: the optional selector / selection pin of a process node (Require Selection, Evaluation Domain). Replaces `Selector`.
   - `Grid`: the voxel grid read settings.
   - `Advanced`: threading switches, Mesh ID / identity writing, compatibility switches. Replaces `Identity`.
   - `Debug`: debug drawing and logging.
   - `Deprecated`: anything kept only so old graphs load. A deprecated switch hides itself while it is off (`EditCondition` on itself with `EditConditionHides`), so it only shows on nodes that already use it. `Output Selection Data` is the example.
   A base-class feature that most users of the node set every time belongs in `Settings` instead.
7. **`AdvancedDisplay`** is for a rarely changed property that still belongs to a group; it folds to the bottom of that group.
8. **No header named after an internal idea** (`Free`, `Computed`, `Result`, `Process`). Name what the user gets.
9. **Reorganising never changes behaviour.** Only `Category`, `AdvancedDisplay` and declaration order change. Property names, types, defaults, `DisplayName`, tooltips, `EditCondition` and `PCG_Overridable` stay as they are. Do not add `PCG_Overridable` while reorganising: each one adds an override pin to the node.

## Node Documentation button

Every PCGUtils node shows `Tools > Node Documentation` at the top of its panel. It is added by one details customization in `PCGUtilsEditor` (`Customizations/PCGUtilsNodeDocs`), not by each node. A node's page is chosen in this order: `PCGUtilsDoc` class metadata (path relative to `Docs/`, inherited from the nearest parent that has it), then the table of node pages in `PCGUtilsNodeDocs.cpp`, then the overview page of the node's module. The site address is built in that one file. The test `PCGUtils.NodeDocs.EveryNodeLinksToAnExistingPage` fails if a node points at a page that is not in the repository.

## Not covered

Actors, components, data assets and Blueprint function categories keep their own categories. A component should still show its own settings under one header named for it (Marker, Volume, Brush; the splines and shape path use PCG), with an `Editor` group inside it for how it draws, and a flattened struct's members should use the struct-name category above so they join that header. The modifier stack keeps its own Modifiers header. The class-level `Category="PCGUtils|..."` on `UCLASS` is the palette path, not a panel header.
