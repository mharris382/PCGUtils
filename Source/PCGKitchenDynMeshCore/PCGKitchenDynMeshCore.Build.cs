// Copyright Max Harris

using UnrealBuildTool;

/**
 * Mesh services shared by every module that touches dynamic meshes (DynMesh, Voxel, Fracture, Painter, Selectors,
 * Modifiers, Components): spaces, mesh identity, content hashing, projection, shells, selection data.
 * No PCG nodes live here, and this module must never depend on a module that has them.
 */
public class PCGKitchenDynMeshCore : ModuleRules
{
    public PCGKitchenDynMeshCore(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "DynamicMesh",
                "GeometryFramework",
                "GeometryAlgorithms",
                "GeometryCore",
                "GeometryScriptingCore",
                "PCG",
                "PCGGeometryScriptInterop",
                "PCGKitchenCore"
            }
        );
    }
}
