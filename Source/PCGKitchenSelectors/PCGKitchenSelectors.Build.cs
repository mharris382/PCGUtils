// Copyright Max Harris

using UnrealBuildTool;

public class PCGKitchenSelectors : ModuleRules
{
	public PCGKitchenSelectors(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Point selectors (selectors that only know points) and the wrappers that turn one into each domain's own
		// selector. This module depends on every domain; no domain depends on it, or knows point selectors exist.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"DataflowCore",
				"DynamicMesh",
				"GeometryCore",
				"GeometryFramework",
				"GeometryScriptingCore",
				"GeometryCollectionEngine",
				"PCG",
				"PCGGeometryScriptInterop",
				"PCGKitchenCore",
				"PCGKitchenDynMeshCore",
				"PCGKitchenDynMesh",
				"PCGKitchenGeometryCollection",
				"PCGKitchenFracture",
				"PCGKitchenVoxel"
			}
		);

		// Selector | By Painter evaluates a Painter at the points it is shown (2026-12-11). Painter does not depend
		// on this module.
		PublicDependencyModuleNames.Add("PCGKitchenPainter");

		// FGeometryCollection lives in Chaos.
		SetupModulePhysicsSupport(Target);
	}
}
