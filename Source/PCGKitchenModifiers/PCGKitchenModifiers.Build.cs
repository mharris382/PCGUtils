// Copyright Max Harris

using UnrealBuildTool;

/**
 * Component modifier stacks (Array, Mirror) that change what PCG reads from an authoring component.
 * An authoring module: it depends only on the engine, PCG and PCGKitchenCore (shared vocabulary enums such as
 * EPCGUtilsAxis), and no PCG element module may depend on it.
 * See Docs/PCGUtilsComponentModifiers.md and the "Module layout" section of the README.
 */
public class PCGKitchenModifiers : ModuleRules
{
	public PCGKitchenModifiers(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"PCG",
				"PCGKitchenCore",
				// The modifiers extend the DynMesh library: a modifier can target a DynMesh or a Builder, and the Modifier
				// nodes are DynMesh process nodes that also take points and splines.
				"PCGKitchen", "PCGKitchenDynMeshCore", "PCGKitchenDynMesh", "DynamicMesh", "GeometryFramework", "GeometryScriptingCore", "PCGGeometryScriptInterop"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"GeometryCore",
				"GeometryAlgorithms"
			}
		);
	}
}
