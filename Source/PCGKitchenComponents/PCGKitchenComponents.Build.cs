// Copyright Max Harris

using UnrealBuildTool;

/**
 * The PCGKitchen authoring layer: PCG Actor, PCG spline/marker/volume/shape path components, Static Mesh Brushes and the
 * Get nodes that read them. No PCG element module may depend on this module, so it can be removed cleanly; see the
 * "Module layout" section of the plugin README.
 *
 * PCGKitchen is a dependency because the components implement its provider interfaces (IPCGPathProvider,
 * IPCGPointProvider, IPCGBoundsProvider, IPCGComponentProvider) and carry its shared data (FPCGUtilsBakeSettings,
 * FPCGOverrideGraph, FPCGPathPoint, the component data structs), all of which PCG element code also uses.
 * PCGKitchenTextures is a dependency for the Image Path component, which traces its paths with that module's vectorizer.
 */
public class PCGKitchenComponents : ModuleRules
{
	public PCGKitchenComponents(ReadOnlyTargetRules Target) : base(Target)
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
				"GeometryScriptingCore",
				"PCG",
				"PCGGeometryScriptInterop",
				"PCGKitchen",
				"PCGKitchenCore",
				"PCGKitchenDynMeshCore",
				"PCGKitchenDynMesh",
				"PCGKitchenModifiers",
				"PCGKitchenTextures"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"GeometryAlgorithms",
				"ModelingComponents",
				"ModelingOperators"
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
