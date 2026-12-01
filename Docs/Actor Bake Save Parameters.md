# Param | Write Save Parameters / Param | Get Actor Bake Save Parameters

One native node (`UPCGGetActorBakeSaveParametersSettings`) works out the name, folder and soft reference a baked
asset is saved under. It neither saves nor loads an asset. The palette has two entries for it:

| Palette entry | Preset | Use it for |
| --- | --- | --- |
| **Param \| Write Save Parameters** | Use Input Data on, Write To Data Domain on, Save Parameters Source = Bake Settings, Else Node | Annotating the data you are about to save. Typeless In/Out. |
| **Param \| Get Actor Bake Save Parameters** | No input, Attribute Set output, Save Parameters Source = Bake Settings Required | The original node: one Attribute Set from the actor's `BakeSettings`. |

The title follows the settings: pass-through mode reads *Write Save Parameters*; Attribute Set modes read
*Get Actor Bake Save Parameters* when bake settings are required and *Get Save Parameters* otherwise. The subtitle
names Save Parameters Source only when the title does not already imply it.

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

## Base name and folder

**Save Parameters Source** chooses where they come from. The node finds the property by reflection: any actor
class with a visible `FPCGUtilsBakeSettings` property named `BakeSettings` works; `APCGActorBase` is not required.

| Save Parameters Source | Actor has `BakeSettings` | No actor, or no `BakeSettings` property |
| --- | --- | --- |
| **Bake Settings, Else Node** (default for new nodes) | `BakedAssetSaveName` + `BakedAssetSavePath`, exactly as before | Node fallback (below) |
| **Node Settings** | Ignored; node fallback | Node fallback |
| **Bake Settings Required** (the original behaviour) | As above | Error, input passed through unchanged |

A `BakeSettings` property of the wrong type, or one with an empty `BakedAssetSaveName` or `BakedAssetSavePath`, is
an error in every mode except Node Settings: the actor declares bake settings, so they are not silently replaced.

**The source actor** is Self (the original PCG component's owner, also under partitioned generation) unless
**Use Self** is off, in which case it is **Source Actor** (loaded actors only; a set but unloaded Source Actor is
an error). With **Read Source Actor From Data** on, an input whose `@Data.<Source Actor Attribute Name>`
(default `ActorReference`, Soft Object Path or String) names a loaded actor uses that actor instead; an input
without the attribute uses Self / Source Actor; a value that names no loaded object, or a non-actor, is an error
for that input only.

**Node fallback:**

- **Default Save Path**: a long package folder such as `/Game/Baked`. Empty uses Project Settings > PCGUtils >
  Default Asset Save Path (`/Game/_Generated` out of the box), the same default `APCGActorBase` starts with.
- **Default Base Name**: used verbatim. Empty derives one:

  `{ActorLabel}_{GraphName}_{Id}`

  - `ActorLabel`: the source actor's Outliner label (its object name outside the editor or when it has no label).
  - `GraphName`: the PCG component's graph (the top-level graph, also when the node runs inside a subgraph such as
    BakeMesh); the executing node's graph when there is no component.
  - `Id`: 8 hex digits, CRC32 of the actor's GUID (its path name outside the editor) plus the PCG component's name.

  The Id is what keeps two actors apart even when their labels match, and two PCG components on one actor apart
  even when they run the same graph. It is stable across sessions (actor GUIDs are saved) and changes when the
  actor is duplicated, which is the point. Renaming the actor's label changes the name. Characters other than
  letters, digits, `_` and `-` become `_`. With no actor and no component there is nothing to derive from: set
  Default Base Name.

Folders are normalized the same way in both paths, matching `FPCGUtilsBakeSettings::GetBakedAssetObjectPath`:
surrounding space trimmed, `\` to `/`, trailing slashes removed, a leading `/` added.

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
attribute name, an unresolved Source Actor, a missing or mistyped `BakeSettings`, an empty bake name or folder,
an empty fallback folder (node and project setting both empty), nothing to derive a name from, an unresolved
`@Data` actor, and a planned reference that `FPackageName::IsValidObjectPath` rejects (for example a label
containing `/`). In pass-through mode a failure keeps the affected input flowing unchanged; a node-level failure
(bad names, missing required bake settings) forwards every input unchanged.

The node runs on the main thread and is not cached on its inputs, so actor edits are read on the next generation.

## Saved graphs

Nodes saved before Save Parameters Source existed load as **Bake Settings Required** with their other settings
unchanged (custom version `FPCGUtilsCustomVersion::SaveParametersSource`), so they produce the same output and the
same errors as before. Their title only changes if they were in pass-through mode, which now reads *Write Save
Parameters*.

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
| `GetAssetSaveName` | Get Actor Bake Save Parameters, `AssetName` output (or Write Save Parameters, `@Data.AssetName`). |
| `GetAssetSavePath` | The same node's `AssetPath` output. The native folder is normalized (no trailing slash, leading `/`), matching `GetBakedAssetObjectPath`; the subgraph passed `BakedAssetSavePath` through as typed. |
| `GetActorPropertyRef`'s `@Data.ActorReference` lookup | Read Source Actor From Data on, Source Actor Attribute Name `ActorReference`. Off by default. |
| `GetSaveProperties` with `SaveData` connected | Write Save Parameters, Save Parameters Source = Bake Settings Required for strict parity (the default Bake Settings, Else Node gives the same result whenever the actor has `BakeSettings`). Asset Label Attribute Name `Label`. Output names `AssetName` / `AssetPath` match its `AssetNameAttributeName` / `AssetPathAttributeName` parameters. Output is the input itself with `@Data` added, not a separate Attribute Set; set Write To Data Domain off to get one Attribute Set per input instead. |
| `GetSaveProperties` with nothing connected | Get Actor Bake Save Parameters. |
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
