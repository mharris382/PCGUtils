# Param | Write Save Parameters

One native node (`UPCGGetActorBakeSaveParametersSettings`) works out the name, folder and soft reference a baked
asset is saved under. It neither saves nor loads an asset. It annotates the data you are about to save: In and
Out are typeless, and the three attributes are written to `@Data`.

**Param | Get Actor Bake Save Parameters was withdrawn from the palette (2026-12-12).** It repeated the engine's
Get Actor Property on `BakeSettings` while hiding what it read. To use an actor's bake settings explicitly, read
them with Get Actor Property and wire the result into this node's **Bake Settings** override pin, with Check Actor
Bake Settings off. Nodes already placed in saved graphs still load and work as they did (see Saved graphs).

## Write Save Parameters: typeless pass-through

In and Out are both `Any` and take the type of whatever is connected, like the engine's Branch and Select: an
upstream connection decides first; with nothing upstream, a typed downstream connection decides; disconnecting
restores `Any`. The node never names a data type in code (it works on `FPCGDataTypeIdentifier`s), so DynMesh,
point, spline, PCGEx and PCGUtils custom data all pass.

Each input is output once, as a duplicate of that input (`DuplicateData`) with geometry, element metadata, every
other `@Data` attribute, tags and target actor kept. Only the three output attributes are written, to `@Data`;
an existing attribute with one of those names is replaced, including when its type differs. The upstream object
is never mutated.

If an input cannot hold `@Data` it is passed through unchanged, with an error naming the input index and class:

- `Write Save Parameters: input 2 is <Class>, which has no metadata, so it cannot hold @Data attributes; it is
  output unchanged, without save parameters.`
- `... input 2 is <Class>, which does not support the @Data domain; ...` (metadata present, no `@Data` domain).

## Bake Settings: where the folder and name come from

The folder and base name always come from one `FPCGUtilsBakeSettings` value: the source actor's, or the node's own.

| Setting | Default | Meaning |
| --- | --- | --- |
| **Check Actor Bake Settings** | on | Use the source actor's `BakeSettings` property when it has one. The node's own Bake Settings are greyed out while this is on. |
| **Bake Settings** | project defaults | The node's own bake settings: used when Check Actor Bake Settings is off, and as the fallback when it is on and the actor has none. Overridable, so Get Actor Property can feed it. |
| **Require Actor Bake Settings** (Advanced) | off | Turns the missing-bake-settings warning into an error; the input is then passed through unchanged. |

With Check Actor Bake Settings on and no `BakeSettings` on the actor (or no actor), the node **warns and uses its
own Bake Settings**, which start from the project defaults. It does not fail. The property is found by reflection:
any actor class with a visible `FPCGUtilsBakeSettings` property named `BakeSettings` works; `APCGActorBase` is
not required.

### Save Folder Mode

Bake Settings carry **Save Folder Mode**:

- **Local Folder** (default): a folder beside the level the actor is in, `{level folder}/_Generated`, the way
  Modeling Mode saves the meshes it creates. A level at `/Game/Maps/Island/L_Island` bakes to
  `/Game/Maps/Island/_Generated`. The folder name is Project Settings > PCGKitchen > Local Generated Folder Name.
  A level that has not been saved yet has no folder: the Global Folder is used instead, with a warning.
- **Global Folder**: `Baked Asset Save Path`; empty uses Project Settings > PCGKitchen > Default Asset Save Path
  (`/Game/_Generated` out of the box).

Project Settings > PCGKitchen > Default Bake Folder Mode sets what a new PCG Actor starts with. Bake Settings saved
before this change load as Global Folder, so existing bakes stay where they are.

Only this node (and `FPCGUtilsBakeSettings::ResolveSaveFolder` in C++) follows Save Folder Mode. A graph that
reads `BakeSettings.BakedAssetSavePath` directly with Get Actor Property gets the Global path whatever the mode.

### Base name

- The actor's `BakedAssetSaveName` when actor bake settings are used and it is set.
- Otherwise the node's **Base Name**, used verbatim. Empty derives one:

  `{ActorLabel}_{GraphName}_{Id}`

  - `ActorLabel`: the source actor's Outliner label (its object name outside the editor or when it has no label).
  - `GraphName`: the PCG component's graph (the top-level graph, also when the node runs inside a subgraph such as
    BakeMesh); the executing node's graph when there is no component.
  - `Id`: 8 hex digits, CRC32 of the actor's GUID (its path name outside the editor) plus the PCG component's name.

  The Id keeps two actors apart even when their labels match, and two PCG components on one actor apart even when
  they run the same graph. It is stable across sessions and changes when the actor is duplicated. Characters other
  than letters, digits, `_` and `-` become `_`. With no actor and no component there is nothing to derive from:
  set Base Name.

**Group label.** `Baked Asset Group Label` is now empty by default (it was `DefaultGroup`, which put
`DefaultGroup_` on every baked asset). When it is set, names are `{GroupLabel}_{Name}`; when empty, nothing is
added. Bake Settings saved before this change keep `DefaultGroup`, so existing baked assets keep their names.

**Append Number** (off by default): when several inputs of one execution resolve to the same folder and name
(no label, or the same label, and no LOD attribute to tell them apart), `_1`, `_2`, `_3` are appended in input
order. Inputs with a unique name are left alone.

**The source actor** is Self (the original PCG component's owner, also under partitioned generation) unless
**Use Self** is off, in which case it is **Source Actor** (loaded actors only; a set but unloaded Source Actor is
an error). With **Read Source Actor From Data** on, an input whose `@Data.<Source Actor Attribute Name>`
(default `ActorReference`, Soft Object Path or String) names a loaded actor uses that actor instead; an input
without the attribute uses Self / Source Actor; a value that names no loaded object, or a non-actor, is an error
for that input only.

Folders are normalized: surrounding space trimmed, `\` to `/`, trailing slashes removed, a leading `/` added.

## Labels

`AssetName = BaseName + @Data label + Asset Label`, appended verbatim (no separator is inserted, as String Append
did in the old helper chain). For base `Cliff`, `@Data.Label = _Rock` and Asset Label `_LOD`: `Cliff_Rock_LOD`.

- **Asset Label Attribute Name** (default `Label`): optional String or Name on each input's `@Data`. Only `@Data`
  is read; an element attribute called `Label` is not a dataset label. Missing or empty is valid. A wrong type
  warns and uses the name without it.
- **Asset Label**: optional constant String on the node, appended after the per-input label. Before this change it
  was only used without input data; nodes saved earlier with input data on load with it cleared, because it was
  hidden and ignored there.

`APCGActorBase` already builds `BakedAssetSaveName` as `{GroupLabel}_{Guid}`; the node never adds the group a
second time.

## Outputs

All three are always written; each name is a setting.

| Setting | Default | Type / meaning |
| --- | --- | --- |
| Output Asset Name Attribute | `AssetName` | String: base name plus labels. |
| Output Asset Path Attribute | `AssetPath` | String: normalized folder such as `/Game/Baked`. |
| Output Asset Reference Attribute | `Asset` | Soft Object Path: `/Game/Baked/Name.Name`, whether or not the asset exists. |

Attribute Set modes (Use Input Data off: one set; on with Write To Data Domain off: one set per input, keeping its
tags) write regular row attributes, not `@Data`.

## Diagnostics

Each failed check is its own message naming the setting or attribute, the value and the expectation, and the input
index where one applies: an empty or invalid output name, duplicate output names, an invalid label or actor
attribute name, an unresolved Source Actor, a mistyped `BakeSettings`, missing actor bake settings (a warning, or an error
with Require Actor Bake Settings), no folder to save to (Global path and project default both empty), nothing to derive a name from, an unresolved
`@Data` actor, and a planned reference that `FPackageName::IsValidObjectPath` rejects (for example a label
containing `/`). A failure keeps the affected input flowing unchanged; a node-level failure
(bad names, missing required bake settings) forwards every input unchanged.

The node runs on the main thread and is not cached on its inputs, so actor edits are read on the next generation.

## Saved graphs

Nodes saved before 2026-12-12 (custom version `FPCGUtilsCustomVersion::BakeSettingsLocalFolderAndNoGroup`) load
with settings that give the same result as before:

| Saved Save Parameters Source | Loads as |
| --- | --- |
| Bake Settings, Else Node | Check Actor Bake Settings on; node Bake Settings = Global Folder with the old Default Save Path |
| Node Settings | Check Actor Bake Settings off; node Bake Settings as above |
| Bake Settings Required (including every old Get Actor Bake Save Parameters node) | Check Actor Bake Settings on, Require Actor Bake Settings on |

One difference: an actor whose bake settings have an empty save name or folder is no longer an error; the node
falls back to its Base Name / the project default folder.

## Replacing the BakeMesh reference subgraphs

The helpers under `Content/PCG/References/` were read as bytes only (string scan of the `.uasset` files); node
wiring, pin connections and parameter values are not visible that way. What could be determined:

| Subgraph | What it is (from the asset strings) |
| --- | --- |
| `GetActorPropertyRef` | Get Actor Data (Original actor filter / From Input), Get Actor Property, Boolean Select, Attribute Rename, Graph Parameters. Its description: "works like GetActorProperty but first tries to resolve the ActorReference using @Data domain. Looks for 'ActorReference' data property". |
| `GetAssetSaveName` | A graph instance of `GetActorPropertyRef` with property `BakeSettings.BakedAssetSaveName`. |
| `GetAssetSavePath` | A graph instance of `GetActorPropertyRef` with property `BakeSettings.BakedAssetSavePath`. |
| `GetSaveProperties` | Title "PCGActor\|Get Save Info": "returns PCGActor asset save name and asset save path from the bake settings... Optionall add suffix to save name". Input `SaveData` (single data, optional, "can contain a label in the data domain @Data.Label which will be appended to the default save name"), output `Out` (Attribute Set). Uses both instances above, a String Op (append), Data Num / Filter Data By Attribute / Branch / Select (the label check, "Has Label"), Rename and Copy Attributes, and graph parameters `AssetNameAttributeName`, `AssetPathAttributeName`, `Suffix`, `AddSuffix`. |
| `GetDataReference` | A related helper (Get Actor Data, Filter Data By Attribute, Copy Attributes, String Op); not part of the save-name chain. |

Equivalent node settings:

| Old | Native equivalent |
| --- | --- |
| `GetAssetSaveName` | Write Save Parameters, `@Data.AssetName`. |
| `GetAssetSavePath` | The same node's `AssetPath` output. The native folder is normalized (no trailing slash, leading `/`), matching `GetBakedAssetObjectPath`; the subgraph passed `BakedAssetSavePath` through as typed. |
| `GetActorPropertyRef`'s `@Data.ActorReference` lookup | Read Source Actor From Data on, Source Actor Attribute Name `ActorReference`. Off by default. |
| `GetSaveProperties` with `SaveData` connected | Write Save Parameters, with Require Actor Bake Settings on for strict parity (the default gives the same result whenever the actor has `BakeSettings`). Asset Label Attribute Name `Label`. Output names `AssetName` / `AssetPath` match its `AssetNameAttributeName` / `AssetPathAttributeName` parameters. Output is the input itself with `@Data` added, not a separate Attribute Set; set Write To Data Domain off to get one Attribute Set per input instead. |
| `GetSaveProperties` with nothing connected | Get Actor Property on `BakeSettings` (the withdrawn Get Actor Bake Save Parameters did this). |
| `GetSaveProperties` `Suffix` / `AddSuffix` | Asset Label (empty = off). |

Not determined from the bytes, so confirm in the editor before deleting the subgraphs:

- **Suffix order and separator.** The native node appends `@Data` label then Asset Label, verbatim. Whether
  `GetSaveProperties` put the suffix before or after the label, or inserted `_` (the `AddSuffix` toggle suggests
  the String Op may add one), is not readable from the asset.
- **Whether `GetSaveProperties` fed `SaveData` into the `GetActorPropertyRef` instances**, which would make the
  `@Data.ActorReference` lookup live in BakeMesh. If it did, turn on Read Source Actor From Data.
- **The output attribute's type.** The native outputs are String; the subgraph output types were not readable.
- **Empty or missing bake settings.** The subgraphs' behaviour there (empty strings, or culled data) is unknown;
  the native node reports an error and passes the data through.

`BakeMesh`, `PreBakeMesh` and `PostBakeMesh` themselves have not been edited by this change.

## Related

**Get Asset Save Parameters** derives save parameters from an existing asset reference instead of an actor.
