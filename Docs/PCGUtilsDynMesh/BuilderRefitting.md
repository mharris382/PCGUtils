# Builder orientation and refitting

Builder | Refit exposes Settings > Orientation (and Builder | Retarget exposes Target Orientation), using the PCGEx axis-order and rotation-construction icon controls (ported assets, MIT). Primitive Builder nodes no longer show an Orientation option; a Builder saved with one before it was removed (2026-12-10) keeps applying it, and Refit is the place to set one now. Identity XYZ / XY preserves the default orientation. Axis Order permutes the target axes; Rotation Construction selects which remapped axes determine the rotation. Two-axis construction retains deterministic roll. Odd permutations correct the unused axis sign rather than mirroring geometry. Bounds, including asymmetric minima and maxima, are inverse-remapped so the physical fitting volume stays fixed.

Padding is applied in the original target axes before remapping. Scale and alignment then use the remapped axes: after ZYX, primitive Z follows target X (with its resolved sign). These are local reference axes, not world axes. Local Transform remains an additional transform; it is not the orientation swizzle.

## Builder | Refit

Connect one recipe to **Builder**. Refit changes how the completed result, fitted as one object, sits in its target, but only for the fitting settings ticked on the Refit. Every other setting keeps what the source built. Internal primitive settings are always retained. This lets one Refit subgraph do one thing (for example "align to the floor") to any Builder.

### Settings, in order

1. **Target Mode**: what the result is refitted to.
   - **Seed** (default): the seed's own bounds, or the target a Builder | Retarget around this node set. There is no Target pin.
   - **Target Builder**: the bounds of the Builder connected to **Target**, measured in that Builder's own frame. Target is never included in the output.
   - **Target Builder (Incoming Axes)**: the same bounds measured along the incoming axes (for example the seed's up).
   The Target pin appears only in the two Target Builder modes. With nothing connected to Target, both use the seed.
2. **Align To Target Frame** (off by default): see below.
3. **Fitting** group:
   - **Scale To Fit**, with a tick in front of it.
   - **Justification**: Justify X, Justify Y and Justify Z each keep their own tick.
   - **Padding Min** and **Padding Max**, each with a tick in front of it.
   - **Orientation** (kept for saved graphs; it may be removed later).

Builder nodes' Local Transform is not offered on Refit. A Refit saved with one before 2026-12-11 keeps applying it, and its override pin is kept for saved wires.

### What "keep what the source built" means

A Refit fits the finished result of a whole chain, which can hold several leaves, each with its own fitting, and processes after them. There is no single earlier fitting to keep, so Refit keeps the **result** instead, axis by axis:

- **Nothing ticked**: the source Builder is evaluated exactly as if the Refit were not there (geometry and Builder frame).
- **Justify (per axis)**: on Refit the axis tick means *override this axis*. A ticked axis moves the result so its From point lands on the target's To point. An unticked axis leaves the result where its source put it on that axis. On Builder nodes the same tick still means apply or skip alignment on that axis.
- **Scale To Fit**: ticked, the Refit's mode and per-axis values rescale the result to the target; unticked, the result keeps its size. In Individual mode an axis set to None is not overridden and keeps the source's size on that axis; Uniform rescales all three axes. An axis rescaled here whose Justify axis is not ticked scales about the result's own pivot (the origin of the Builder frame it reports), so it grows or shrinks where it stands.
- **Padding Min / Padding Max**: ticked, they inset (positive) or outset (negative) the target corner per axis before the ticked settings fit to it. Unticked means no padding at that corner: each part of a multi-leaf result may have padded differently, so there is no earlier padding to keep.
- **Axes**: overrides act along the target's axes (the seed's, or the Target Builder's). Refit does not turn the result. If the result is turned relative to those axes, a scale on one axis stretches it along the target axis, not its own.

Examples: a leaf that fills its seed on X, Y and Z, followed by a Refit with only Scale To Fit ticked, Individual, X None, Y None, Z Fill, keeps its X and Y fill and takes the target's height. A Refit with only Justify Z ticked, Min to Min, drops any Builder onto the floor of its target and changes nothing else.

### Align To Target Frame

Off, the result keeps its rotation. On, the result is first moved from its own Builder frame onto the target's frame (turned to the target's axes, its pivot carried to the target's origin), then the ticked settings apply. Orientation turns the result only when this is on; otherwise it only remaps which target axes the overrides act along. This is how every Refit behaved before 2026-12-11.

### Older graphs

Refit nodes saved before the overrides became opt-in (save version `RefitOptInOverrides`, 2026-12-11) replaced the whole fitting. They load with every override ticked, their saved values copied into the new settings, their saved Justify axis ticks kept, Align To Target Frame on, and Target Mode set from their old Use Target Frame (on: Target Builder; off: Target Builder (Incoming Axes)). They give the same result as before; an older node with nothing connected to Target still uses the seed. Wires on their override pins keep working: Scale To Fit Mode, Scale To Fit (X, Y, Z), the bDoJustify ticks, Padding Min, Padding Max and Local Transform keep the same override labels, and the Justify From/To overrides, whose labels began with `Fitting/Justification/`, are moved to the matching `Justification/` pins when the graph loads. A value wired to an override applies only while that setting's tick is on; migrated nodes have every tick on, so their wires behave as before. On a new node, wire the tick's own override pin as well.

A compound leg can feed four Refit nodes with different X/Y From/To anchors. Gather those outputs for realization or further composition. Refit creates a new recipe; evaluating one branch does not modify the source or another branch. Material assignments, vertex/triangle IDs, mesh attributes and active selection membership survive whole-result placement. There is no Selector pin because placement must apply to the complete object.

## Builder | Retarget

Connect the recipe to **Builder**, and its reference recipe to **Target**. Target is evaluated in the incoming context. Its geometry is measured in its rigid Builder frame by default; disable **Use Target Frame** to retain the incoming reference axes. The source recipe is then evaluated with those bounds and frame as its effective fitting target. Its leaf scale and alignment settings still apply. Target Orientation and Target Padding change that scoped target. The original seed data/index and original seed transform/bounds are retained separately.

Without a Target connection this node decorates the incoming target with orientation and padding. Nested nodes scope their changes to their own source subtree. Reference recipes must be upstream, acyclic expressions; Target accepts exactly one recipe. Empty reference geometry is an error, not a fallback to seed bounds. Target geometry is measured from vertices in the chosen frame, not by rotating an actor-space AABB.

For an arch at a tower's local X front: place the doorway box against the tower; target that box from a Retarget node wrapping the cylinder; choose ZYX with XY construction, then configure the cylinder's alignment in the remapped axes. To overlap the box with the lower half of the cylinder, place the cylinder's radial center at the box's top. Signed axes can reverse which Min/Max is the top: with ZYX/XY, new X follows old +Z, so X To Max reaches the doorway top.

Radius sizing remains manual. Filling both radial axes independently can produce an ellipse; linked two-axis uniform fitting is deliberately deferred.

## Validation

`PCGUtils.DynMesh.Refit.*` covers the opt-in overrides: nothing ticked, Justify Z only, Scale To Fit Z only keeping an XY fill, padding, Target Mode pins and fitting, and the migration of a node saved before the overrides became opt-in against the earlier placement. Automation tests also cover all 54 order/construction combinations preserving asymmetric bounds under a rotated, nonuniformly scaled frame, source recipe reuse at different anchors, and builder-target swizzled filling. The existing Builder suite covers deferred transforms and composition. The editor target is built with DisableAdaptiveUnity to check newly added source files in unity compilation.
