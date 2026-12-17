// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchen : ModuleRules
{
    public PCGKitchen(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "GeometryScriptingCore",
                "PCG",
                "PCGKitchenCore",
                // Mesh settings base for the nodes here that take a dynamic mesh.
                "PCGKitchenDynMeshCore",
                "PCGGeometryScriptInterop",
                "RHI",
                "RenderCore",
                "ModelingOperators",
                "DeveloperSettings"
                
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "GeometryCore",
                "GeometryAlgorithms",
                "GeometryFramework",
                "ModelingComponents",
            }
        );

        if (Target.bBuildEditor == true)
        {
            PrivateDependencyModuleNames.AddRange(
                new string[]
                {
                    "AdvancedPreviewScene",
                    "UnrealEd",
                    "PCGEditor"
                }
            );
        }
    }
}
