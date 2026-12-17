// Copyright Max Harris

using UnrealBuildTool;

/**
 * The Geometry Collection domain inside PCG: the GC data type, conversions to and from meshes, assets and level
 * components, bone selections and bone edits. Fracturing itself (Voronoi, planar and mesh cuts, the Dataflow
 * processor) lives above this module in PCGKitchenFracture. This module must never depend on PCGKitchenFracture.
 */
public class PCGKitchenGeometryCollection : ModuleRules
{
    public PCGKitchenGeometryCollection(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "DeveloperSettings",

                "DynamicMesh",
                "GeometryCore",
                "GeometryFramework",

                // FGeometryCollectionToDynamicMeshes - the DynMesh <-> GC converter. An engine Runtime module,
                // not a plugin.
                "MeshConversionEngineTypes",
                "MeshConversion",
                "MeshDescription",

                // FDataflowTransformSelection, the native bone-selection currency. An engine Runtime module, not
                // the Dataflow editor plugin.
                "DataflowCore",

                // UGeometryCollection, the asset UObject GC | From Asset imports and GC | Save Asset writes.
                "GeometryCollectionEngine",

                // EClusterConnectionTypeEnum (Chaos/ChaosSolverActor.h), used by GC | Save Asset's bake settings.
                "ChaosSolverEngine",

                "PCG",
                "PCGGeometryScriptInterop",
                "PCGKitchen",

                // Direct, not through PCGKitchenDynMesh: templates instantiated here call PCGKITCHENCORE_API symbols.
                "PCGKitchenCore",
                "PCGKitchenDynMeshCore",
                "PCGKitchenDynMesh"
            }
        );

        // GC | Prune and GC | Separate Selection call FFractureEngineEdit, the engine's own bone-delete and
        // bone-split helpers. That is the only use of the fracture backend in this module; cutting geometry belongs in
        // PCGKitchenFracture.
        PrivateDependencyModuleNames.Add("FractureEngine");

        // FGeometryCollection, FManagedArrayCollection, GeometryCollectionAlgo and the collection facades all
        // live in the Chaos module.
        SetupModulePhysicsSupport(Target);
    }
}
