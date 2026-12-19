# Input Shorthands

An input shorthand is a node setting that is either a **constant** on the node or a value read **per input from
that input's `@Data` domain**. It replaces a plain `double`/`int32`/`FVector`/... property so that each data set
can carry its own value. Example: `DynMesh | Extrude Faces` reads `Distance` from `@Data.PathHeight`, so every
room mesh made from a path extrudes to that path's height, with no loop subgraph.

Adapted from PCGExtendedToolkit's `PCGExInputShorthandsDetails` (MIT). PCGUtils does not depend on PCGEx; the
types live in `PCGUtilsCore` (`Details/PCGUtilsInputShorthands.h`).

## Behaviour

- **Modes.** `Constant` uses the node value. `@Data` reads the attribute named in `Attribute`.
- **Strict reads.** In `@Data` mode the attribute must exist on every input and hold a readable type. A missing
  attribute, a wrong type, a property selector (`$Position`), a non-`@Data` domain, or (for ranged types) a value out
  of range fails that input with one specific error, for example
  `Distance (input 2): attribute 'PathHeight' was not found in the input's @Data domain`. The constant is never a
  fallback.
- **Types.** Floating-point settings accept Integer32, Integer64, Float or Double attributes. Integer settings accept
  integer attributes only; a fractional value is never truncated. Vectors and rotators need the exact type. Name and
  String interconvert. Extractors work: `Size.Z`.
- **`@Data.` prefix.** Optional on DynMesh data, whose default metadata domain is `@Data`. Required on point data,
  where a bare name means the point domain; the error says so and shows the prefixed form.
- **Ranged variants** (`DoubleAbs`, `Double01`, `Integer32Abs`) reject out-of-range `@Data` values rather than
  clamping them.
- **Builders.** In Constant mode a Builder goes through a DynMesh process as a Builder. With a shorthand in `@Data` mode
  the node reads the Builder as its mesh and gives a DynMesh; that mesh has no attributes of its own, so a shorthand
  that needs one reports it as missing.
- **Details panel.** One row: the constant's widget or the attribute field, plus a toggle button for the mode
  (`FPCGUtilsInputShorthandCustomization`, auto-registered for every shorthand struct).

Available types: `Boolean`, `Integer32`, `Integer32Abs`, `Integer64`, `Float`, `Double`, `DoubleAbs`, `Double01`,
`Vector2`, `Vector`, `Vector4`, `Rotator`, `Name`, `String` (all `FPCGUtilsInputShorthand<Type>`). Asset types
(`StaticMesh`, `Material`) take an asset picker as the constant, read a Soft Object Path or String attribute, and
return the path unloaded.

Not done yet: reading DynMesh vertex data such as position, normal, color or UV as if they were attributes.

## Point shorthands (per point)

Added 2026-11-10 for the voxel nodes, which work point by point (a voxel point is a cell or a chunk). A **point
shorthand** (`FPCGUtilsPointShorthand<Type>`, `Details/PCGUtilsPointShorthands.h` in PCGUtilsCore) is a constant, or
an **Attribute** read from each input:

- a point attribute (`OffsetAmount`) or property (`$Density`): one value per point;
- an `@Data` attribute (`@Data.OffsetAmount`): one value for the input, read exactly as the input shorthands read it.

`TryRead(Points, Values, Error, Label, InputIndex)` fills a `TPCGUtilsPointValues<T>`; `Values.Get(PointIndex)` gives
the point's value whichever way it was read. Reads are strict like the input shorthands: a missing attribute, a
wrong type (numbers accept Integer32, Integer64, Float, Double; integers only integers), a domain that is neither the
points nor `@Data`, or a bad value fails the input. Point values are checked one by one, so the error names the point:
`Amount: 'OffsetAmount' on point 1 is nan; this setting must be a finite number`. Numbers must be finite; the ranged
types (`DoubleAbs`, `Double01`, `Integer32Abs`) reject values out of range.

**Element data other than points** (2026-12-08). `TryReadElements(Data, NumElements, Values, Error, Noun,
NounPlural, Label, InputIndex)` reads the same shorthand from any data whose default metadata domain holds one entry
per element, entry key = element index: GC data's Bones domain is the first user (GC | Explode's Amount reads
`ExplodeAmount` per bone, or `@Data.ExplodeAmount` per collection). Errors use the element noun (`attribute
'NoSuchAmount' was not found on the bones`, `'Amount' on bone 3 is nan ...`), and an attribute whose entry count
differs from NumElements fails (`has 11 values but there are 10 bones`). `TryRead` on points is now
`TryReadElements(Points, NumPoints, ..., "point", "points")`, with the same messages as before.

Same override labels (`<Member>`, `<Member>Attribute`), same details row (the toggle reads Constant / Attribute), and
a saved bare number loads into `Constant`. Available types: `Integer32`, `Integer32Abs`, `Double`, `DoubleAbs`,
`Double01`, `Vector` (no range check; the owning node validates components), `Rotator` (added 2026-12-09 for GC |
Transform Bones' Rotation Min / Max; reads Rotator attributes, no range check); add more to the two macro lists when
a node needs them.

## Keeping existing graphs working

Two things must survive the change: the saved value, and any wire into the setting's override pin.

**Override pins.** PCG labels a nested override param by its leaf name, so a shorthand member `Distance` would get
pins `Constant` and `Attribute`. `PCGUtilsInputShorthands::ApplyOverrideLabels` (called from
`UPCGUtilsDynMeshProcessBaseSettings::GatherOverridableParams`) relabels them `Distance` and `DistanceAttribute`.
The Constant pin therefore keeps the exact label the old plain property had, and saved edges stay connected with
no pin rename. A label that would collide falls back to the full property path. The same function gives a float curve
input (`FPCGUtilsFloatCurveInput`, `Details/PCGUtilsFloatCurveInput.h`: inline curve or overridable Curve Float asset)
one pin named after its member: `IterationCurve/CurveAsset` becomes `IterationCurve`.

**Values.**

- *A plain top-level property becomes a shorthand of the same name* (for example `float Radius` →
  `FPCGUtilsInputShorthandDouble Radius`): nothing to write for scalars, Name and String. The shorthand loads the
  old bare value into `Constant` through `SerializeFromMismatchedTag`. Vector and rotator properties have no such
  path; use the next pattern.
- *The value lived elsewhere* (inside an engine options struct, or a vector): rename the old property to
  `<Name>_DEPRECATED` (UHT strips the suffix, so saved data still loads into it), copy it across in `PostLoad` when
  `GetLinkerCustomVersion(FPCGUtilsCustomVersion::GUID) < FPCGUtilsCustomVersion::InputShorthands`, and log the
  migration. `UPCGUtilsDynMeshProcessBaseSettings::Serialize` stamps the version on save. Nodes outside the DynMesh
  process base need their own `Serialize` that calls `Ar.UsingCustomVersion(FPCGUtilsCustomVersion::GUID)`.
- A node migrated this way re-migrates on every load until its asset is resaved. That is harmless; resave when
  convenient.

**Checklist for upgrading a node**

1. Replace the property with the matching shorthand; give it a default constant and a default attribute name.
2. Document in the property tooltip: what the attribute means, its expected type, that it is required in `@Data`
   mode, and that the constant is not a fallback.
3. In the operation, read with `TryReadDataValue(Source, Value, Error, Label, InputIndex)` per input and log
   `Error` on failure. DynMesh topology operations resolve into a local copy of the operation (see
   `FExtrudeOperation::Execute`), because operations are shared and immutable.
4. If the node supports Builders, return `IsConstant()` from `SupportsDeferredBuilderProcessing()`, give a
   rejection reason, and make the shorthand's property change `Structural` so the pins refresh.
5. If the value moved, add the `_DEPRECATED` + `PostLoad` migration.
6. Find graphs that use the node (`grep -rl <SettingsClassName>` over `Content` and `Plugins/*/Content`),
   snapshot their values and override wiring headlessly before building, then load them after and compare.
7. Add a row to the upgrade log below.

## Upgrade log

| Node | Setting | Type | Old storage | Migration | Project graphs checked |
| --- | --- | --- | --- | --- | --- |
| Voxel \| Compress (Random) | Random Span | point `Vector` (default attribute `CompressSpan`) | `FIntVector RandomMaxSpan` | was `RandomMaxSpan_DEPRECATED`, copied into `RandomSpan.Constant` in `PostLoad`; that property and its `PostLoad` were removed on 2026-12-03 (no saved asset still held `RandomMaxSpan`); the old `RandomMaxSpan` override pin is gone (the new pin is `RandomSpan`) | `Root_CubeTower` (saves a non-default value) and `TestScene` use Compress; load not checked yet (the editor was open); rewire any `RandomMaxSpan` override |
| Voxel \| Compress (Random) | Random Chance | point `Double01` (default `CompressChance`) | new | none | new |
| Voxel \| Compress | Max Span | input `Integer32Abs` (default `@Data.CompressMaxSpan`) | `int32 MaxSpan` | bare int loads into `Constant`; pin label `MaxSpan` kept | `BP_CubeToolBase`, `Root_CubeTower`, `TestScene` use Compress; load not checked yet |
| Voxel \| Shift Seams | Strength | point `Double01` (default `SeamStrength`; a seam takes the weakest box) | `float Strength` | bare float loads into `Constant`; pin label `Strength` kept | `Root_CubeTower` uses Shift Seams; load not checked yet |
| Voxel \| Shift Seams | Noise Scale | input `DoubleAbs` (default `@Data.SeamNoiseScale`) | `float NoiseScale` | bare float loads into `Constant`; pin label kept | `Root_CubeTower`; load not checked yet |
| Voxel \| Offset Surface | Amount, Amount Scale | point `Double` (default attributes `OffsetAmount`, `AmountScale`) | `double Amount`; `double AmountScale` + `AmountScaleInput` enum + `AmountScaleAttribute` selector | numbers load into `Constant`; `AmountScaleInput`/`AmountScaleAttribute` were `_DEPRECATED` and carried over in `PostLoad`; both and that `PostLoad` branch were removed on 2026-12-03 (no saved asset still held `AmountScaleInput`); pin labels `Amount`, `AmountScale`, `AmountScaleAttribute` kept (test `PCGUtils.Voxel.OffsetSurface.OverridePinLabels`) | none in the project yet (2026-11-10) |
| Voxel \| Extrude | Direction, Amount | point `Vector` (default attribute `ExtrudeDirection`), point `Double` (default attribute `ExtrudeAmount`) | new node (2026-11-13), no old form | none | none in the project yet (2026-11-13) |
| Voxel \| Pack Points | Max Radius | point `DoubleAbs` (default attribute `PackMaxRadius`; must be > 0, checked per point) | `double MaxRadius` | bare number loads into `Constant` (same name, no `PostLoad` copy needed); pin label `MaxRadius` kept (test `PCGUtils.Voxel.PackPoints.OverridePinLabels`). The same change added a node-local save version (`PCGUtilsVoxelPackPoints`) whose `PostLoad` gives older nodes `Grid Cells = Targets` and keeps `Output Unfilled Cells` on only where the old pin was connected (2026-12-01) | `Root_CubeBridgeway`; load not checked yet (the editor was open) |
| Voxel \| Pack Points | Min Radius | point `DoubleAbs` (default attribute `PackMinRadius`; read only when a settle uses Distance; must not be above Max Radius) | new (2026-12-01) | none | n/a |
| DynMesh \| Extrude Faces | Distance | `Double` (default attribute `ExtrudeDistance`) | `Options.Distance` (float in `FGeometryScriptMeshLinearExtrudeOptions`) | `Options` → `Options_DEPRECATED`; all its fields flattened onto the node (`DirectionMode`, `Direction`, `AreaMode`, `GroupOptions`, `UVScale`, `bSolidsToShells`); pin labels unchanged. `Options_DEPRECATED`, the private `DirectionMode` and both `PostLoad` upgrades (this one and `ExtrudePerFaceNormal`) were removed on 2026-12-03: the one graph saved before them held only default Options, which equal the node defaults | Checked on two saved graphs: Distance 1.0 kept, both `Distance` override wires still connected (2026-10-17) |
| DynMesh \| Inset Faces | Distance | `Double` (default attribute `InsetDistance`) | `Options.Distance` (float in `FGeometryScriptMeshInsetOutsetFacesOptions`) | `Options` -> `Options_DEPRECATED`; fields flattened (`bReproject`, `bBoundaryOnly`, `Softness`, `AreaScale`, `AreaMode`, `GroupOptions`, `UVScale`); pin labels unchanged | GRAPHS_INSET |
| DynMesh \| Bevel Edges | BevelDistance | `DoubleAbs` (default attribute `BevelDistance`) | top-level `float BevelDistance` | none: loads through `SerializeFromMismatchedTag`; pin label unchanged | GRAPHS_BEVEL |
| DynMesh \| Simplify (its Decimate modes) and the hidden DynMesh \| Decimate | Ratio (`Double01`), Use Weight Map (`Boolean`), Weight Map Name (`Name`), Weight Factor (`Double`), Iterations (`Integer32Abs`), Angle Limit (`DoubleAbs`), All Boundaries, Delimit Material / Polygroup / UV Seams / Normal Seams (`Boolean`) | defaults `DecimateRatio`, `UseWeightMap`, `WeightMapName`, `WeightFactor`, `UnSubdivideIterations`, `PlanarAngleLimit`, `AllBoundaries`, `DelimitMaterial`, `DelimitPolygroup`, `DelimitUVSeams`, `DelimitNormalSeams` | top-level plain properties of the same names | none: load through `SerializeFromMismatchedTag`; pin labels unchanged. Only the settings the Mode uses are read per input. `Mode` (enum) and `CollapseOptions` (engine struct) stay plain constants | Not yet checked (grep `DynMeshDecimateSettings` over graphs) |
| DynMesh \| Generate LODs (new node) | each `LODs[n].Value` (`DoubleAbs`), LOD 0 Decimation Ratio (`Double01`), LOD 0 Max Triangle Count (`Integer32Abs`), Reduction Per LOD (`Double01`) | defaults `LOD0Ratio`, `LOD1Ratio`, `LOD2Ratio` (new entries `LOD<n>Ratio`), `LOD0Ratio`, `LOD0MaxTriangles`, `LODReductionPerLOD` | none (new) | none. The `LODs` array is not overridable (PCG cannot override array elements); per-input values come from `@Data` | n/a |
| DynMesh \| Offset Surface (new node, 2026-11-30) | Amount (`Double`), Amount Scale (`Vector`) | defaults `OffsetAmount`, `AmountScale` | none (new) | none. Builders accepted only while both are Constant | n/a |
| DynMesh \| Planar Boolean (new node) | Plane Origin, Plane Normal, Projection Direction (`Vector`), Plane Tolerance, Seam Tolerance (`DoubleAbs`) | defaults `PlaneOrigin`, `PlaneNormal`, `ProjectionDirection`, `PlaneTolerance`, `SeamTolerance`; read from InA's `@Data`, only those the current Space / Plane Source / Stitch use | none (new) | none. Builders accepted only while every read shorthand is Constant | n/a |

| DynMesh \| Extrude Along Path (new node, 2026-12-01) | Width, Height (`DoubleAbs`, must be > 0), Static Mesh (new `FPCGUtilsInputShorthandStaticMesh`: asset picker, or a Soft Object Path / String `@Data` attribute; the path is returned unloaded) | defaults `@Data.Width`, `@Data.Height`, `@Data.Mesh`, read from each path's `@Data` | none (new) | none | n/a |
| Path \| Decompose Closed | AreaWeight, LengthWeight, MaxConcavity, MaxQuadWarp, MaxPolygonWarp, MaxInputPoints | Double / Integer32 | Earlier experimental scalar settings | Class redirect; same-name scalar shorthand deserialization; override labels retained | Native tests; spline input wires must be replaced with point paths |
| Voxel \| Rasterize (new setting) | ExtraCellsBelow | `Integer32Abs` point shorthand (default attribute `ExtraCellsBelow`) | none (new) | none. `@Data` = one value per path; per-point reads warn and use 0 until per-segment interpolation is built | n/a |
| Path \| Offset (new node, 2026-12-03) | Distance (`Double`, must be finite; 0 passes the path on) | default `@Data.OffsetDistance`, read from each path's `@Data`; a missing attribute fails that path | none (new) | none | n/a |
| GC \| Explode (new node, 2026-12-08) | Amount | point `Double` read per bone through `TryReadElements` (default attribute `ExplodeAmount` in the Bones domain; `@Data.ExplodeAmount` = one per collection) | none (new) | none | n/a |
| GC \| Transform Bones (Random Ranges mode, 2026-12-09) | Offset Min / Max, Scale Min / Max (point `Vector`), Rotation Min / Max (point `Rotator`, new type) | read per bone through `TryReadElements`; default attributes `OffsetMin`, `OffsetMax`, `RotationMin`, `RotationMax`, `ScaleMin`, `ScaleMax` in the Bones domain (`@Data.<Name>` = one per collection) | none (new settings) | none for the shorthands; the node's new Mode uses save version `TransformBonesRandomRanges` so older nodes load in From Points mode. Snap steps stay plain properties | n/a |
| DynMesh \| Transform (2026-12-14) | Offset (`Vector`), Rotation (`Rotator`), Scale (`Vector`) | defaults `TransformOffset`, `TransformRotation`, `TransformScale`, read from each mesh's `@Data` | one `FTransform Transform` plus a `Space` enum | `Transform` -> `Transform_DEPRECATED`, `Space` -> `Space_DEPRECATED`; `PostLoad` (version `TransformDynMeshShorthands`) splits the transform into the three constants and maps Space to Pivot + Orientation (World and Builder Local also switch on Single Transform (Legacy)). Wires into the old `Transform` and `Space` override pins cannot map and are dropped with a log warning. Builders accepted only while all three are Constant | Not checked (grep `TransformDynMeshSettings` over graphs; the editor was not opened) |
| Selector \| By Painter (2026-12-14) | Threshold | point `Double` (default attribute `PainterThreshold`). Read from the data selected on, not from an input pin: a DynMesh's `@Data` (one per mesh), a GC's Bones domain through `TryReadElements` (one per bone) or its `@Data` (one per collection). Voxel cells have no data to read: Attribute mode is an error there | `double Threshold` | bare number loads into `Constant` (same name, no `PostLoad` copy); pin label `Threshold` kept, `ThresholdAttribute` added (test `PCGUtils.Selectors.ByPainter.OlderNodesKeepTheirThreshold`). Save version `ByPainterThresholdShorthand` marks the new form and gates nothing. Tolerance stays a plain constant, as in PCGEx | none: no graph in the project uses the node (grep `SelectorByPainterSettings` over `Content` and `Plugins/*/Content`, 2026-12-14) |
| Select \| By Material (new node, 2026-12-14) | Material (new `FPCGUtilsInputShorthandMaterial`: asset picker, or a Soft Object Path / String `@Data` attribute; the path is returned unloaded) | default `@Data.Material`, read from the `@Data` of the mesh the Selector is evaluated on | none (new) | none | n/a |

## Candidates

A 2026-10-17 survey found about 150 plain numeric/vector overridable settings in PCGUtilsDynMesh, 22 in
PCGUtilsPainter and 5 in PCGUtils. Nodes that keep Geometry Script option structs (and so need the flatten
pattern Extrude used): Inset (`Options`), Mirror, Planar Cut, Self Union, Simplify, Remesh, Boolean, Sample, and
the primitive Builders. Done: Extrude, Inset and Bevel distances. Likely next: Painter strengths/radii, Bevel Subdivisions/Round Weight.
`DynMesh | Set Vertex Colors` has a hand-rolled `bUseDataAttributeColor` + `ColorAttributeName` pair that predates
this and should become a `Vector4` shorthand.
