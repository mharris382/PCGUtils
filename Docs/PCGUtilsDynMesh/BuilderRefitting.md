# Builder orientation and refitting

Builder | Refit changes chosen fitting settings of a finished Builder, and fits to whatever the Builder is placed on (the seed). It has no Target (removed 2026-12-18). Builder | Retarget fits a Builder to another Builder, connected to its **Target** pin. Neither has orientation settings (removed 2026-12-12). Primitive Builder nodes do not show an Orientation option either (removed 2026-12-10).

A node saved with one of the removed settings keeps applying the saved value, so existing graphs keep their result: an Orientation (axis order and rotation construction) on a Builder or a Refit, Target Orientation, Target Padding Min / Max or Use Target Frame off on a Retarget, and Target Builder (Incoming Axes) on a Refit. The values are not shown and have no override pin; a wire that was on one of those pins is dropped. To clear a saved value, replace the node with a new one. For a saved orientation: padding is applied in the original target axes before remapping, scale and alignment then use the remapped axes, and the physical fitting volume stays fixed.

## Builder | Refit

Connect one or more recipes to **Builder**. Several give one Refit each, in order, each keeping its own tags. To fit several Builders as one object, merge them with DynMesh | Merge first. Refit changes how the completed result, fitted as one object, sits in its target, but only for the fitting settings ticked on the Refit. Every other setting keeps what the source built. Internal primitive settings are always retained. This lets one Refit subgraph do one thing (for example "align to the floor") to any Builder.

### Target

The result is refitted to the bounds of the seed it is placed on, or to the target a Builder | Retarget around this node set. Below, "the target" means that. A Refit saved before 2026-12-18 with a Builder connected to its old Target pin keeps the pin and keeps fitting to that Builder, measured in its own frame (one Target for every Builder, or the same number, paired in order). Disconnect it and reload the graph to lose the pin.

### Settings, in order

The **Fitting** group:

- **Scale To Fit**, with a tick in front of it.
- **Justification**: Justify X, Justify Y and Justify Z each keep their own tick.
- **Padding Min** and **Padding Max**, each with a tick in front of it.

Builder nodes' Local Transform is not offered on Refit. A Refit saved with one before 2026-12-11 keeps applying it, and its override pin is kept for saved wires.

### New nodes and saved nodes

Copy Builders and Extrude Along Path place a Builder as one finished mesh with fitting settings (2026-12-18). There a Refit simply replaces the ticked settings in the fitting the Builder carries and leaves the others, padding included, as the first shape set them. The next section describes a Refit around a Builder made of several parts (which has no single fitting), and every Refit on a node with Rerun Builder Chain (Legacy) on. Built with no seed (Builder | To DynMesh, No Seeds, the preview), a Refit changes nothing, as there is nothing to fit to.

### What "keep what the source built" means

A Refit fits the finished result of a whole chain, which can hold several leaves, each with its own fitting, and processes after them. There is no single earlier fitting to keep, so Refit keeps the **result** instead, axis by axis:

- **Nothing ticked**: the source Builder is evaluated exactly as if the Refit were not there (geometry and Builder frame).
- **Justify (per axis)**: on Refit the axis tick means *override this axis*. A ticked axis moves the result so its From point lands on the target's To point. An unticked axis leaves the result where its source put it on that axis. On Builder nodes the same tick still means apply or skip alignment on that axis.
- **Scale To Fit**: ticked, the Refit's mode and per-axis values rescale the result to the target; unticked, the result keeps its size. In Individual mode an axis set to None is not overridden and keeps the source's size on that axis; Uniform rescales all three axes. An axis rescaled here whose Justify axis is not ticked scales about the result's own pivot (the origin of the Builder frame it reports), so it grows or shrinks where it stands.
- **Padding Min / Padding Max**: ticked, they inset (positive) or outset (negative) the target corner per axis before the ticked settings fit to it. Unticked means no padding at that corner: each part of a multi-leaf result may have padded differently, so there is no earlier padding to keep.
- **Axes**: overrides act along the target's axes . Refit does not turn the result. If the result is turned relative to those axes, a scale on one axis stretches it along the target axis, not its own.

Examples: a leaf that fills its seed on X, Y and Z, followed by a Refit with only Scale To Fit ticked, Individual, X None, Y None, Z Fill, keeps its X and Y fill and takes the target's height. A Refit with only Justify Z ticked, Min to Min, drops any Builder onto the floor of its target and changes nothing else. To reuse a column base at the top of the column: mirror the finished base, then Refit with only Justify Z ticked, Max to Max.

### Align To Target Frame (Legacy)

Removed from new nodes (2026-12-18). It shows, under Deprecated, only on a saved node that has it on, and has no override pin. Off, the result keeps its rotation. On, the result is first moved from its own Builder frame onto the target's frame (turned to the target's axes, its pivot carried to the target's origin), then the ticked settings apply. This is how every Refit behaved before 2026-12-11.

### Older graphs

Refit nodes saved before the overrides became opt-in (save version `RefitOptInOverrides`, 2026-12-11) replaced the whole fitting. They load with every override ticked, their saved values copied into the new settings, their saved Justify axis ticks kept, Align To Target Frame on, and their old Use Target Frame kept (off: the Target Builder is measured along the incoming axes). They give the same result as before; an older node with nothing connected to Target still uses the seed. Wires on their override pins keep working: Scale To Fit Mode, Scale To Fit (X, Y, Z), the bDoJustify ticks, Padding Min, Padding Max and Local Transform keep the same override labels, and the Justify From/To overrides, whose labels began with `Fitting/Justification/`, are moved to the matching `Justification/` pins when the graph loads. A value wired to an override applies only while that setting's tick is on; migrated nodes have every tick on, so their wires behave as before. On a new node, wire the tick's own override pin as well.

A compound leg can feed four Refit nodes with different X/Y From/To anchors. Gather those outputs for realization or further composition. Refit creates a new recipe; evaluating one branch does not modify the source or another branch. Material assignments, vertex/triangle IDs, mesh attributes and active selection membership survive whole-result placement. There is no Selector pin because placement must apply to the complete object.

## Builder | Retarget

Connect the recipe to **Builder**, and its reference recipe to **Target**. Target is evaluated in the incoming context. Its geometry is measured in its rigid Builder frame. The source recipe is then evaluated with those bounds and frame as its effective fitting target. Its leaf scale and alignment settings still apply. The node has no settings. The original seed data/index and original seed transform/bounds are retained separately.

Without a Target connection the source is evaluated against the incoming target, unchanged. Nested nodes scope their changes to their own source subtree. Reference recipes must be upstream, acyclic expressions; Target accepts exactly one recipe. Empty reference geometry is an error, not a fallback to seed bounds. Target geometry is measured from vertices in the Target's frame, not by rotating an actor-space AABB.

Radius sizing remains manual. Filling both radial axes independently can produce an ellipse; linked two-axis uniform fitting is deliberately deferred.

## Validation

`PCGUtils.DynMesh.Refit.*` covers the opt-in overrides: nothing ticked, Justify Z only, Scale To Fit Z only keeping an XY fill, padding, the Target pin and fitting to it, and the migration of a node saved before the overrides became opt-in against the earlier placement. Automation tests also cover all 54 order/construction combinations preserving asymmetric bounds under a rotated, nonuniformly scaled frame, source recipe reuse at different anchors, and builder-target swizzled filling. The existing Builder suite covers deferred transforms and composition. The editor target is built with DisableAdaptiveUnity to check newly added source files in unity compilation.
