// Copyright Max Harris

using UnrealBuildTool;

public class PCGUtilsNiagara : ModuleRules
{
	public PCGUtilsNiagara(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// PCG nodes that write to Niagara components (user parameters and array data interfaces). No other
		// PCGUtils module depends on this one, so Niagara stays out of the rest of the plugin.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"PCG",
				"PCGUtilsCore",
				"Niagara",
				"NiagaraCore"
			}
		);

		// Writes are wrapped in a named transaction when authored in the editor. ScopedTransaction lives in
		// UnrealEd; the include and the dependency are both editor-only, so the module stays runtime-safe.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
