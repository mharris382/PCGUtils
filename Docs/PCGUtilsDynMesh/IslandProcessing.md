# Island processing and the vertex limit

Some DynMesh operations take far longer than their input grows. Bevel Edges is the first: merge a few hundred
meshes into one DynMesh, bevel it, and the editor can lock for minutes. Two things in the process base deal with
that, for any node that opts in. They show on the node as the **Optimizations** header.

| Setting | Default | What it does |
| --- | --- | --- |
| **Process Islands In Parallel** | on | Runs the operation on each island of the mesh on its own, several at once, then puts the mesh back together. |
| **Island Max Vertex Limit** (with its tick box) | on, 100000 | Cancels the operation for an input when an island it would work on has more vertices than this. |

An **island** is a part of a mesh that shares no vertex with the rest: each mesh of a merged set, for example.

## What the user sees

- The result is the same shape as before. Vertex and triangle IDs of the processed islands change (they are taken
  out and appended again); islands with nothing selected are not touched and keep their IDs.
- With a selection (or the node's own filters, such as Bevel's Filter By Face Angle), only islands that hold a
  selected element are processed, and only those count against the limit.
- A mesh that is one island is processed as before; the limit still applies to it.
- Over the limit, the input is dropped with an error such as: `DynMesh | Bevel Edges input 0: island 3 of 40 has
  182,344 vertices, more than Island Max Vertex Limit (100,000). The operation was cancelled for this input so it
  does not lock the editor. Simplify or split the input mesh, raise Island Max Vertex Limit, or untick it under
  Optimizations to run whatever the size.` Untick the limit to run regardless.
- Warnings that sum something up for an input (edges skipped, nothing beveled) are added up over the islands and
  shown once.
- A Builder input behaves the same: the settings travel with the deferred operation and apply when it is realised.

Bevel Edges processes the whole mesh in one go, whatever the setting, when something it does spans the mesh:
Clamp Overlap in Whole Mesh mode, Vertex Scale, one shared PolyGroup for the result faces, or a pass or inline
transform. The vertex limit still applies. The same holds for a selection with PolyGroup topology.

`pcgutils.ParallelInputs 0` and the node's Disable Parallel make the islands run one after another; they are
still processed separately, which is where most of the saving is.

## PCGUtils DynMesh data and the island record

`UPCGUtilsDynMeshData` (`Data/PCGUtilsDynMeshData.h`) is a small subclass of the engine's `UPCGDynamicMeshData`.
The process base outputs it; nothing else changes. It is the same data type on the same pin with the same colour,
every engine DynMesh node takes it, and PCGUtils nodes still take the engine's data.

It holds the mesh's **island record**: for each island, one seed triangle plus the triangle and vertex counts.
One element per island is enough to find the rest by walking outward from it, so the record is tiny. It is worked
out the first time a node asks (`GetIslands`), kept on the data, copied with it, and dropped when the mesh's
topology changes (it is tied to `FDynamicMesh3::GetTopologyChangeStamp`). A node that runs again on the same
upstream data, or a second node reading the same data, does not search for islands again.

`PCGUtilsDynMeshIslands::Get(Data, OutIslands)` reads the record from PCGUtils data and computes it for engine
data. `CollectIsland(Mesh, SeedTriangle, OutTriangles)` walks one island from its seed; its cost follows the
island, not the mesh.

Currently only the process base's own output is the new class. Other nodes that create DynMesh data (Builders'
realisation, conversions) still output the engine class; the first PCGUtils process node after them computes the
record on demand.

Not built yet: island processing by selection island inside one connected mesh, and keeping solved Selector
results (one element per selection island) on the data.

## Opting a node in

1. Settings: add the member and return it.

   ```cpp
   UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Optimizations", meta=(ShowOnlyInnerProperties))
   FPCGUtilsDynMeshOptimizationSettings Optimizations;

   virtual const FPCGUtilsDynMeshOptimizationSettings* GetOptimizationSettings() const override { return &Optimizations; }
   ```

   That alone gives the node the vertex limit. The base copies the settings onto the operation in
   `CreateResolvedProcessOperation`, so the immediate path and the Builder decorator both use them.

2. Operation: override `SupportsIslandExecute()` to return true only when the result on a mesh equals the results
   on its islands put together. Return false for any configuration where something spans the mesh (whole-mesh
   bounds or pivots, one value shared by all result faces, per-vertex inputs addressed by the input's vertex IDs).
   The operation must report its result as `Replace` with a triangle Face selection, or `Clear`; auxiliary
   outputs are not carried across islands.

3. Messages: an `Execute` that logs a per-input summary must not log it when `Invocation.bIsIsland` is set. Put
   the numbers in a `FPCGUtilsDynMeshIslandReport` subclass on `Outcome.IslandReport` and log in
   `LogIslandReport`, which the base calls once with the merged report. Errors about the settings themselves may
   repeat per island; validate what you can in `CreateProcessOperation`.

The executors call `Operation->ExecuteOnIslands(Invocation, Outcome)` instead of `Execute`. For a node that has
not opted in it is `Execute`.

## How the split works

`ExecuteOnIslands` (`Private/Elements/PCGUtilsDynMeshIslandExecute.cpp`):

1. Reads the island record (from the upstream data when the working mesh is its untouched copy).
2. Finds the islands to process: all of them without a selection, otherwise the ones a selected element is in,
   each by walking from that element.
3. Checks the vertex limit on those islands.
4. Copies each into its own mesh with the same attributes, PolyGroup IDs and triangle corner order, and renumbers
   the selection for it. Each island mesh's PolyGroup counter starts at the whole mesh's, so a group the operation
   allocates is new for the whole mesh.
5. Runs `Execute` per island through `PCGUtilsParallelInputs::ForEach`, which may be called from inside a run that
   is already going (several inputs, each with islands).
6. Removes the processed islands' old triangles, appends the results, restores pre-existing PolyGroup IDs, gives
   the mesh any PolyGroup or weight layer the operation added, and joins the islands' result selections.

PolyGroup IDs the operation allocates are unique across islands but differ from a whole-mesh run's.
