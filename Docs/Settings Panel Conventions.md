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
   - `Settings|Attributes`: names of attributes the node reads.
   - `Settings|Filtering`, `Settings|Space`, `Settings|Seed`, `Settings|Fitting`, `Settings|UVs`, `Settings|Materials` where the content matches.
6. **Space comes first.** `Convert To Local Space` (`bConvertWorldToLocal` on `UPCGUtilsSettingsBase`, 2026-12-15) is
   the one switch for every node that relates world-space points, paths, splines or bounds to local-space DynMesh or
   Geometry Collection data. It sits in its own `Space` header above Settings, because it changes a node's result more
   than anything else on it. A node opts in by overriding the editor-only `UsesLocalSpaceConversion()` to return true;
   on every other node the header is hidden and the switch has no override pin. A node never adds its own
   world/local switch: it reads `bConvertWorldToLocal`. When it replaces an old switch, the old property stays as a
   hidden `UPROPERTY()` and PostLoad calls `MigrateLegacySpaceSwitch(OldSwitch, OldDefault)`; a node whose old switch
   defaulted to off sets `bConvertWorldToLocal = false` in its constructor. Nodes outside the base (the Get ... Data
   family, on the engine's `UPCGDataFromActorSettings`) put their own switch in `Category="Space"` instead.
7. **Base-class and rarely used features get their own header below Settings.** The fixed names are:
   - `Bone Attributes`: the Bones attributes a fracture operation writes about its pieces, straight after Settings on every Fracture node (2026-12-16). One row each: the switch and the attribute name.
   - `Selections`: everything about selections, as the second header, straight after Settings. The node's Selection Outputs come first (one row each, see below), then the Selector Domain; Require Selection, the Result options (Output Result Selector, Assign Result PolyGroup, Result PolyGroup Name) and the region layer name are under its Advanced fold. Replaces `Selection Input`, `Settings|Selection Outputs` and `Selector`.
   - `Optimizations`: Process Islands In Parallel and the Island Max Vertex Limit, on nodes whose cost can grow far faster than their input (Bevel Edges). Sits straight after Selections. A node opts in with `GetOptimizationSettings()`; see `PCGUtilsDynMesh/IslandProcessing.md`. Cache Result also sits here, on every process node that runs through the base executor; see `PCGUtilsDynMesh/ResultCache.md`. It is not `PCG_Overridable`: it describes how the node runs.
   - `Mesh Stats`: the inline `@Data` mesh properties. Rarely used, so it sits below Debug. On DynMesh | Properties, whose whole job is mesh stats, it sits straight after Settings.
   - `Grid`: the voxel grid read settings.
   - `Advanced`: threading switches, Mesh ID / identity writing, compatibility switches. Replaces `Identity`.
   - `Debug`: debug drawing and logging.
   - `Deprecated`: anything kept only so old graphs load. A deprecated switch hides itself while it is off (`EditCondition` on itself with `EditConditionHides`), so it only shows on nodes that already use it. `Output Selection Data` is the example.
   A base-class feature that most users of the node set every time belongs in `Settings` instead.
8. **`AdvancedDisplay`** is for a rarely changed property that still belongs to a group; it folds to the bottom of that group.
9. **No header named after an internal idea** (`Free`, `Computed`, `Result`, `Process`). Name what the user gets.
10. **Reorganising never changes behaviour.** Only `Category`, `AdvancedDisplay` and declaration order change. Property names, types, defaults, `DisplayName`, tooltips, `EditCondition` and `PCG_Overridable` stay as they are. Do not add `PCG_Overridable` while reorganising: each one adds an override pin to the node.
11. **One level of nesting.** A struct shown as an expandable row (Inline Transform) sits directly in its header, never inside a group made only to hold it.

## Override pins (`PCG_Overridable`)

Settings are overridable by default, with three exceptions that hold across the whole plugin:

1. **Mesh Stats are never overridable.** They are not useful as overrides, and they add a pin per stat to every node that offers them.
2. **No legacy pins.** A property kept only so old graphs load (header `Deprecated`, or `(Legacy)` in its name) is never overridable.
3. **Settings that control a selection output are not overridable**: its toggle, tag, domain, and options that only change what an output selects. The exception is a setting that writes PolyGroups (Assign Result PolyGroup, Result PolyGroup Name, region and selection layer names), which stays overridable.

`PCGUtils.SettingsPanel.Contract` (PCGUtilsTests) checks the headers and the first two rules.

## Header order and the Selections header

The order of the headers and of the rows inside Selections is set in one place, `Customizations/PCGUtilsCategoryOrder` in `PCGUtilsEditor`, for every PCGUtils node. A node does not arrange its own Selections header: it declares its outputs (`GetSelectorOutputs`) and puts each output's `FPCGUtilsDynMeshSelectorOutputSettings` property in `Selections`; the base draws them.

A **Selection Output row** has its toggle on the row itself, beside the output's name, and the element domain buttons in the value column. Only the Tag is inside the row's expander. The domain starts on the element type the output selects by itself (edges for a rim, triangles for a face region); choosing another fixes the emitted Selector to that type.

## Element domain drawer

Every property that picks a mesh element type (`EPCGUtilsDynMeshSelectorDomain`, `EPCGUtilsDynMeshSelectionElementType`) is drawn as three icon buttons, Select Mesh Vertices, Select Mesh Edges and Select Mesh Triangles, plus an **Auto** button when the enum has an Auto value. Three metadata keys control the Auto button. They are read from the property, and a node class can set them as `UCLASS(meta=(...))` to describe a property it inherits.

| Metadata | Meaning |
| --- | --- |
| `AutomaticDomain="Vertices"` (or `Edges`, `Triangles`) | Auto is that domain: the selection is made in it and nothing is converted. While Auto is chosen, that domain's button is drawn selected too. |
| `AutomaticDomain="Dynamic"` (the default) | The domain is only known when the graph runs (a Selector that takes its consumer's type, AND / OR). No domain button is drawn selected while Auto is chosen. `AutomaticDomainTooltip` is then required. |
| `AutomaticDomainTooltip="..."` | The Auto button's tooltip. It must say where the domain comes from; for AND and OR, what happens when the inputs have different domains. |
| `HideAutomaticDomainButton` | No Auto button. With a named `AutomaticDomain` the value still starts on Auto, drawn as that domain. Selection Output rows use this. |

## Node Documentation button

Every PCGUtils node shows `Tools > Node Documentation` at the top of its panel. It is added by one details customization in `PCGUtilsEditor` (`Customizations/PCGUtilsNodeDocs`), not by each node. A node's page is chosen in this order: `PCGUtilsDoc` class metadata (path relative to `Docs/`, inherited from the nearest parent that has it), then the table of node pages in `PCGUtilsNodeDocs.cpp`, then the overview page of the node's module. The site address is built in that one file. The test `PCGUtils.NodeDocs.EveryNodeLinksToAnExistingPage` fails if a node points at a page that is not in the repository.

## Not covered

Actors, components, data assets and Blueprint function categories keep their own categories. A component should still show its own settings under one header named for it (Marker, Volume, Brush; the splines and shape path use PCG), with an `Editor` group inside it for how it draws, and a flattened struct's members should use the struct-name category above so they join that header. The modifier stack keeps its own Modifiers header. The class-level `Category="PCGUtils|..."` on `UCLASS` is the palette path, not a panel header.
