# Param | Assign Static Meshes

Puts baked meshes onto Static Mesh Components that are already in the level. Each mesh and each component carries
a label, and the node pairs them up by label: the component labelled `Green` gets the mesh labelled `Green`. Use
it after `DynMesh | Save Static Mesh` when every baked mesh belongs on a particular component, instead of spawning
it as an instance or setting it from a Blueprint after the graph has finished.

```
DynMesh (@Data.Label = Green) -> DynMesh | Save Static Mesh -> Meshes  \
                                                                         Assign Static Meshes -> Out
Get Actor Data (component references) -> add a Label attribute -> Targets /
```

It lives in the `PCGKitchen|Params` palette category.

## Pins

| Pin | Meaning |
|---|---|
| Meshes | Optional. Attribute sets whose entries each give a Static Mesh asset and a label. Several data sets are fine. Nothing connected still runs the node, so a skipped bake branch (preview mode) clears the targets when Clear Unmatched is on. |
| Targets | Required. Attribute sets whose entries each give a Static Mesh Component reference and a label. |
| Out | One attribute set per Targets data set: the same entries, attributes and tags, plus the mesh each component has after the run. |

Every attribute below is read from each entry, or, when the entries don't have it, once from the data set's
`@Data` and used for every entry.

## Settings

| Setting | Default | Meaning |
|---|---|---|
| Mesh Attribute | `AssetPath` | Required. Soft object path (or a String path) of the mesh asset. Save Static Mesh writes it under this name. |
| Match By | Attribute | **Attribute**: the label is read from Mesh Label Attribute. **Asset Name**: the label is the mesh asset's short name (`SM_Green` for `/Game/Baked/SM_Green.SM_Green`), so targets are labelled with asset names. |
| Mesh Label Attribute | `Label` | Required with Match By Attribute. Name or String. |
| Target Component Attribute | `ComponentReference` | Required. Soft object path (or a String path) of the Static Mesh Component. `ComponentReference` is the name the engine's Get Actor Data uses for component references. |
| Target Label Attribute | `Label` | Required. Name or String. |
| Clear Unmatched | on | A target whose label has no mesh this run gets no mesh. Off leaves it as it is. |
| Mark Package Dirty | on | Editor only. Marks the level (or the actor's file, with one file per actor) as changed when a mesh changes, so saving keeps it. |
| Assigned Mesh Attribute | `AssignedMesh` | Written on the output: the mesh each component has after the run, empty when it has none. |

All settings are overridable.

### Labels from Save Static Mesh

Save Static Mesh's output attribute set carries the asset path on its entry and copies the saved mesh's `@Data`
and tags onto it. So a `@Data.Label` given to the mesh before saving arrives on the Meshes pin as is, and the
default Match By Attribute reads it. That is the same `@Data.Label` that `Param | Write Save Parameters` appends to
the saved name, so a graph that already labels its meshes for saving needs nothing extra. If your meshes have no
label, use Match By Asset Name.

## What it does to the components

- A target whose component already has its mesh is not touched at all. A second run with the same meshes changes
  nothing and marks nothing as changed.
- The mesh is set with the component's own Set Static Mesh. The node does not send the editor's property-changed
  notification and does not open an undo transaction, so a PCG component that regenerates in the editor is not set
  off again by this node changing a component on its own actor (see below).
- During play, a Static component cannot change its mesh. The node takes it out of the world for the moment of the
  change and puts it back, which is what the engine allows. In the editor this never comes up.

## Errors and warnings

Each problem is reported on its own and names the pin, the data set index and the entry, like `Targets[1] entry 2`.

- An attribute setting is None, or not a valid attribute name. Nothing is assigned or cleared, and there is no output.
- `Meshes[i]` / `Targets[i]`: the attribute is missing (on both the entries and `@Data`), or has a type that cannot
  be read as a path or a label.
- A mesh or target entry has an empty path or an empty label.
- Two meshes share a label: the first one is used. Two targets share a label: the later one is left alone.
- A component reference does not resolve to anything loaded, or resolves to something that is not a Static Mesh
  Component.
- A mesh path does not load, or is not a Static Mesh. Targets with that label are left alone, not cleared.
- A mesh label has no target: a warning; the mesh is just not used.

When any Meshes entry could not be read, Clear Unmatched is skipped for that run (with a warning), because the
unreadable entry might have been meant for any target.

## Regeneration

The node is never cached and runs on the game thread. Meshes load synchronously; right after Save Static Mesh they
are already in memory.

PCG regenerates an editor graph when the editor reports a property change on something the graph reads, or when
actors are added, removed, loaded or unloaded. Setting the mesh directly reports none of these, and marking the
package as changed is not something PCG listens to. One thing still can set the graph off: saving the baked mesh
asset itself refreshes any graph that tracks that asset, which is Save Static Mesh's doing, not this node's.

Coverage: `PCGUtils.Params.AssignStaticMeshes` (label matching including Save Static Mesh's output shape, Asset
Name, clearing with and without meshes, an unchanged second run, no change events, every validation message).
