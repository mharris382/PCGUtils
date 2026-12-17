// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchenDynMesh : ModuleRules
{
    public PCGKitchenDynMesh(ReadOnlyTargetRules Target) : base(Target)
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
                "GeometryFramework",
                "GeometryCore",
                "GeometryScriptingCore",
                // Path To Mesh exposes the curve-triangulation enums (EFlattenCurveMethod, ...) as settings.
                "ModelingOperators",
                "PCG",
                "PCGGeometryScriptInterop",
                "PCGKitchen",
                "PCGKitchenCore",
                // Shared mesh services; public so modules above this one keep seeing its headers.
                "PCGKitchenDynMeshCore"
            }
        );

        // Planar Boolean: FArrangement2d and constrained Delaunay (runtime module, GeometryProcessing plugin).
        PrivateDependencyModuleNames.Add("GeometryAlgorithms");

        // Displace: AssetUtils::ReadTexture copies a texture asset to CPU pixels (MeshModelingToolset plugin).
        PrivateDependencyModuleNames.Add("ModelingComponents");

        // Write DynMesh LODs authors Static Mesh assets: it needs the asset registry to announce a newly
        // created asset. The write itself goes through GeometryScriptingCore, which is already public above
        // and guards its own editor-only implementation.
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.Add("AssetRegistry");

            // Subdivide's Catmull-Clark and Loop: FSubdividePoly (OpenSubdiv) lives in this editor-only Modeling module.
            // The code using it is under WITH_EDITOR; a game build has the enum values and errors at execution instead.
            PrivateDependencyModuleNames.Add("ModelingComponentsEditorOnly");
        }
    }
}
