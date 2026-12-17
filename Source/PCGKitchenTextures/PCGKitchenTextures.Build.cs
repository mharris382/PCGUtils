// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchenTextures : ModuleRules
{
    public PCGKitchenTextures(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        // Textures as PCG inputs: greyscale image sampling (CPU texture source or GPU compute), image
        // vectorization, and the Image Path component. The path component implements PCGKitchen' path
        // provider interface, so PCGKitchen is public.
        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "PCG",
                "PCGKitchen"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "ImageCore",
                "RenderCore",
                "RHI",
                "PCGKitchenTexturesShaders"
            }
        );
    }
}
