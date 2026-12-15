# Misc math nodes

Small attribute operations that take several engine nodes to build by hand. Each works like the engine's
Attribute Maths Op: attribute or property inputs, inline pin defaults, broadcasting, and the output written to the
first input's data (Output Target picks the attribute). Vectors are handled per component unless stated otherwise.

| Node | Inputs | Result | Types |
|------|--------|--------|-------|
| **Smooth Step** | In, Min, Max | Alpha = saturate((In - Min) / (Max - Min)), Result = Alpha² (3 - 2 Alpha): 0 at or below Min, 1 at or above Max, eased between. Matches the material SmoothStep. | Float, Double, Int32, Int64, Vector2, Vector, Vector4 |
| **Step** | In, Edge | 1 where In >= Edge, else 0. Matches HLSL step. | as above |
| **Multi Step** | In, Min, Max, Step Count | floor(Alpha × StepCount) / StepCount: a staircase, 0, 0.2, 0.4, 0.6, 0.8 then 1 at Max for Step Count 5. | as above |
| **Dominant Axis** | In | The vector snapped to its dominant axis: the component with the largest magnitude keeps its sign, the others become 0. (0.3, -0.9, 0.2) gives (0, -1, 0). | Vector2, Vector, Vector4 |

Smooth Step, Step and Multi Step are one node (`UPCGMetadataStepOpSettings`) with three palette entries; its pins
follow the operation. With Integer inputs, **Force Op To Double** (on) writes Double, since every result lies in
[0, 1]. A degenerate range (Min = Max) is a hard step at Max. More on Multi Step:
[BitPackAttributes.md](BitPackAttributes.md#multi-step-step-node).

## Dominant Axis

`UPCGMetadataDominantAxisOpSettings`. Use it to turn an arbitrary direction (a normal, a velocity, a point's forward
vector) into the axis it mostly points along, keeping the sign: a face normal of (0.1, 0.05, -0.99) becomes
(0, 0, -1).

- **Output**: *Unit Axis* (default) gives a length-1 axis; *Keep Component* keeps the dominant component's value,
  so (0.3, -0.9, 0.2) gives (0, -0.9, 0).
- A tie goes to the first axis, X, then Y, Z, W. A zero vector stays zero.
- Vector4 includes W in the comparison. To compare only XYZ of a Vector4, break it to a Vector first.

The scalar functions are exported for C++ use: `PCGMetadataStepOp::MultiStepScalar` and
`PCGMetadataDominantAxisOp::DominantAxis`. Tests: `PCGUtils.Metadata.Step.MultiStep`, `PCGUtils.Metadata.DominantAxis`.
