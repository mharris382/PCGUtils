// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchenFracture : ModuleRules
{
    public PCGKitchenFracture(ReadOnlyTargetRules Target) : base(Target)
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

                // FMeshDescriptionToDynamicMesh, which Fracture | Mesh uses to read a Static Mesh cutter's source
                // mesh description in the editor - the same conversion Fracture Mode's Mesh tool performs.
                "MeshConversion",
                "MeshDescription",

                // FDataflowTransformSelection, the native bone-selection currency every FractureEngine entry
                // point takes. Also an engine Runtime module, not the Dataflow editor plugin.
                "DataflowCore",

                // Epic's fracture backend. FractureEngine lives in the "Fracture" plugin, PlanarCut in
                // "PlanarCutPlugin"; both are declared in PCGKitchen.uplugin. We deliberately do NOT depend on
                // FractureEditor (editor tool mode) or GeometryCollectionNodes (Dataflow node wrappers).
                "FractureEngine",
                "PlanarCut",

                // UGeometryCollection, the asset UObject GC | From Asset imports. The FGeometryCollection it
                // holds comes from Chaos below; only the asset wrapper lives here.
                "GeometryCollectionEngine",

                // EClusterConnectionTypeEnum (Chaos/ChaosSolverActor.h), used by GC | Save Asset's bake settings.
                "ChaosSolverEngine",

                "PCG",
                "PCGGeometryScriptInterop",
                "PCGKitchen",

                // The shared factory layer. A transitive dependency through PCGKitchenDynMesh is not enough:
                // GC | Select | By Mesh Predicate instantiates PCGUtilsDynMeshFactories::GetInputFactories<T>
                // here, and that template calls a PCGKITCHENCORE_API symbol, which only links with a direct
                // dependency.
                "PCGKitchenCore",
                "PCGKitchenDynMeshCore",
                "PCGKitchenDynMesh",
                // The geometry collection domain this module cuts.
                "PCGKitchenGeometryCollection"
            }
        );

        // FGeometryCollection, FManagedArrayCollection, GeometryCollectionAlgo and the collection facades all
        // live in the Chaos module. Matches how FractureEngine itself pulls Chaos in.
        SetupModulePhysicsSupport(Target);

        // The processor settings and bridge structs remain loadable in packaged builds; execution is editor-only.
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "DataflowEngine", "GeometryCollectionEngine" });
        }
    }
}
