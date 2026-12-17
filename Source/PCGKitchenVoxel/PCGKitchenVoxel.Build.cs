// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchenVoxel : ModuleRules
{
	public PCGKitchenVoxel(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"DynamicMesh",
				"GeometryCore",
				"GeometryFramework",
				"PCG",
				"PCGGeometryScriptInterop",
				"PCGKitchenCore",
				// Space helpers: DynMesh output follows the DynMesh family's target-actor-local convention.
				// The voxel module needs only the shared mesh tier, never the mesh node module.
				"PCGKitchenDynMeshCore"
			}
		);
	}
}
