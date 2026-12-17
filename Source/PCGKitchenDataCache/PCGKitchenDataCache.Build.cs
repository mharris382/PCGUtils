using UnrealBuildTool;

public class PCGKitchenDataCache : ModuleRules
{
	public PCGKitchenDataCache(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"PCG",
			"PCGKitchen"
		});

		// Asset creation is routed through PCG's exported utility, whose editor-only
		// implementation owns its UnrealEd/ContentBrowser dependencies. This module
		// therefore remains runtime-safe and needs no unconditional editor modules.
	}
}
