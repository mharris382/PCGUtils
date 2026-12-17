// Copyright Max Harris
using UnrealBuildTool;

public class PCGKitchenCore : ModuleRules
{
    public PCGKitchenCore(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "PCG" });
    }
}
