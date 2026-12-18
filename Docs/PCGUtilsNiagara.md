# PCGUtilsNiagara

One node, `Niagara | Write User Parameters`, that writes Niagara user parameters on existing Niagara Components
from a PCG graph. The case it was built for: bake a texture in PCG and hand it straight to a Niagara `Texture`
user parameter. `Apply On Object` cannot do this, because user parameters are not reflected properties of the
component; they live in its parameter store.

Module: `Source/PCGUtilsNiagara` (Runtime, PreDefault). Depends on Niagara and NiagaraCore; nothing else in
PCGUtils depends on it. Palette category `PCGKitchen|Niagara`.

## Pins

| Pin | Types | Required | Meaning |
| --- | --- | --- | --- |
| `In` | Attribute Set, multi-data | yes | Names the target components (one component per entry) and carries the attributes the scalar Parameters read. |
| `Arrays` | Point, Attribute Set, multi-data | no | Only present while **Write Arrays** is on. Data the Array Sets read, selected by tag. |
| `Out` | follows `In` | | `In` passed through unchanged. The node is a side effect. |

Main thread only and never cached: every run writes again.

## Settings

### Component Reference Attribute (selector, overridable, required)

The attribute on each `In` data that holds the target Niagara Component as a **soft object path**. Default
`ComponentReference`, the element-domain attribute the engine's Spawn/Add Component-style nodes write. The PCGUtils
`Get ... Component Data` options write it in the **data domain**: use `@Data.ComponentReference` for those
(a data-domain attribute is one value, so one component per data).

### Parameters (array, not overridable: PCG cannot override arrays of structs)

Each entry:

| Field | Meaning |
| --- | --- |
| `Source` | Required. Attribute on the `In` data giving the value. One value per component entry, or exactly one value that is used for every entry. Any selector, `@Data.` included. |
| `User Parameter Name` | Required. The user parameter, without `User.` (`User.Foo` is accepted too). |
| `Type` | `Auto` or an explicit type, below. |

Types and how the value is read from the attribute:

| Type | Read as | Writes into a parameter of type |
| --- | --- | --- |
| Float | double | float |
| Int32 | int32 | int32 |
| Bool | bool | bool |
| Vector2 | Vector2 | Vector2 |
| Vector3 | Vector | Vector3 or Position |
| Position | Vector | Position or Vector3 |
| Vector4 | Vector4 | Vector4 (Auto also: LinearColor) |
| LinearColor | Vector4 (X=R, Y=G, Z=B, W=A) | LinearColor |
| Quat | Quat (Rotator converts) | Quat |
| Matrix | Transform (with scale) | Matrix |
| Texture | soft object path to a `UTexture` | Texture; a `UTextureRenderTarget` path also fills a Render Target parameter |
| Static Mesh | soft object path to a `UStaticMesh` | Static Mesh |
| Material | soft object path to a `UMaterialInterface` | Material |
| Object | soft object path to anything | Object |

`Auto` maps the attribute's type: double/float -> Float, int32/int64 -> Int32, bool -> Bool, Vector2 -> Vector2,
Vector -> Vector3, Vector4 -> Vector4, Quat/Rotator -> Quat, Transform -> Matrix. A soft object path under Auto is
written as whatever object type the parameter has (Texture, Render Target, Static Mesh, Material or Object), and
the loaded object must be of that class. Other attribute types (String, Name, ...) are an error under Auto; pick
a Type.

An empty object path clears the parameter (writes null). Paths are resolved, then loaded if needed.

### Write Arrays (bool, not overridable: it changes the pins)

Adds the `Arrays` pin and enables **Array Sets**. Every array and count is written to every component that `In`
names.

### Array Sets (array, not overridable)

Each set:

| Field | Meaning |
| --- | --- |
| `Source Tag` | Selects data on `Arrays` by tag. Empty (None) = every data on the pin, the usual case with one input. |
| `Match` | `Combine` (default): every matching data, appended in pin order. `First`: only the first match; a warning gives the count when more than one matched. |
| `Write Count` | Also write the element count to an int32 user parameter. |
| `Count Parameter Name` | The int32 parameter (shown when Write Count is on). The count is the number of points/entries over the matched data, so every array of the set shares it. |
| `Arrays` | List of `{User Parameter Name, Array Type, Source}`. Several arrays can read the same data. |

Array types, one per Niagara array data interface in 5.8 (`UNiagaraDataInterfaceArrayFunctionLibrary`):

| Array Type | Data interface | Source read as |
| --- | --- | --- |
| Float | Float Array | double |
| Int32 | Int32 Array | int32 |
| UInt8 | UInt8 Array | int32 |
| Bool | Bool Array | bool |
| Vector 2D | Vector 2D Array | Vector2 |
| Vector | Vector Array (float3) | Vector |
| Position | Position Array (large world) | Vector |
| Vector 4 | Vector 4 Array | Vector4 |
| Color | Color Array | Vector4 |
| Quat | Quaternion Array | Quat |
| Matrix | Matrix Array | Transform (with scale) |

`Source` defaults to `$Position`; point properties and attributes both work.

## Errors and warnings

Errors stop that piece of the write; everything else still happens.

- Errors: Component Reference Attribute missing on `In[i]`, or not a soft object path; an entry whose reference
  is empty, does not resolve, or is not a Niagara Component (`In[i] entry j`); a Parameters source missing, of
  an unreadable type, or with a value count that is neither 1 nor the entry count (`In[i] Parameters[k]`); an
  empty User Parameter Name; an array source missing or unreadable on `Arrays` data `[d]`; Write Count on with
  no name.
- Warnings (authoring tools warn): a user parameter that does not exist on the component's system, or has
  another type (both types named); an object path that cannot be loaded or is the wrong class; a component with
  no Niagara System; an array set whose tag matched nothing; `First` with several matches; an array whose length
  differs from the set's count.

## Persistence in the editor (what the engine does)

Read from `NiagaraComponent.cpp` and `NiagaraDataInterfaceArray.cpp` in 5.8:

- Every `UNiagaraComponent::SetVariable*` call, under `WITH_EDITOR`, also calls `SetParameterOverride`, which
  records the value in `InstanceParameterOverrides` (a saved, `EditAnywhere` property). On a system reset or
  asset resync, `SynchronizeWithSourceSystem` copies the asset's defaults and then re-applies those overrides,
  so values written by this node survive a reset, a reload and a level save. No extra call is needed.
- Array writes go through `UNiagaraDataInterfaceArray::CreateAndSetVariant`, which stores a duplicate data
  interface as the override, but **only when the component's world is a non-game world**. In PIE or a game
  world the array lives only in the running data interface.
- The node calls `Modify()` on each component before writing, which marks the level package dirty and records
  undo when a transaction is open; the writes run inside a `Niagara | Write User Parameters` transaction when
  the PCG execution state uses transactions (same pattern as Paint Static Mesh Vertex Colors).
- The node never adds a parameter: it checks the system's exposed parameters first, because the setters would
  otherwise add an unknown name to the component's store.

Components that PCG itself spawned as managed/transient resources are regenerated with the graph, so their
overrides are not saved; target components placed on actors in the level.

## Example: baked texture to a Texture user parameter

1. Produce a texture on the GPU (any PCG texture node) and feed it to the engine's **Save Texture to Asset**.
   Its output is an attribute set with one entry and the attribute `AssetPath` (soft object path).
2. Get the Niagara component's reference: **Get Actor Data** on the actor (or a PCGUtils Get ... Component Data
   option with Output Component Reference on), giving `ComponentReference` (data domain for the PCGUtils nodes).
3. Put `AssetPath` on the same attribute set as the reference (Copy Attributes / Merge Attributes).
4. **Niagara | Write User Parameters**: Component Reference Attribute = `@Data.ComponentReference` (or
   `ComponentReference`), Parameters = `{Source: AssetPath, User Parameter Name: BakedTex, Type: Texture}`.

The single `AssetPath` value is used for every component entry, so one baked texture can feed many components.

## Limits

- `In` takes attribute sets only; point data goes on `Arrays`.
- Data interface user parameters other than the array types are not written (no generic DI setter).
- Matrix and Position values are passed through the engine's LWC conversions as the setters do.
- Arrays are written whole; there is no per-index update.
- Nothing here has been run in a live editor yet: tests cover an inactive component in a headless editor world.

## Tests

`Source/PCGUtilsNiagara/Private/Tests/PCGNiagaraWriteUserParametersTests.cpp`, `PCGUtils.Niagara.*`. They build a
transient `UNiagaraSystem` with user parameters added through `GetExposedParameters().AddParameter`, put a
Niagara Component on an actor in an editor-type world, run the element with a bare `FPCGContext`, and read the
values back from the component's parameter overrides (`FindParameterOverride`) and its live store.
