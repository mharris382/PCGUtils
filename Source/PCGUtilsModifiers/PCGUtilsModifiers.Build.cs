// Copyright Max Harris

using UnrealBuildTool;

/**
 * Component modifier stacks (Array, Mirror) that change what PCG reads from an authoring component.
 * An authoring module: it depends only on the engine, PCG and PCGUtilsCore (shared vocabulary enums such as
 * EPCGUtilsAxis), and no PCG element module may depend on it.
 * See Docs/PCGUtilsComponentModifiers.md and the "Module layout" section of the README.
 */
public class PCGUtilsModifiers : ModuleRules
{
	public PCGUtilsModifiers(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"PCG",
				"PCGUtilsCore",
				// The modifiers extend the DynMesh library: a modifier can target a DynMesh or a Builder, and the Modifier
				// nodes are DynMesh process nodes that also take points and splines.
				"PCGUtils", "PCGUtilsDynMeshCore", "PCGUtilsDynMesh", "DynamicMesh", "GeometryFramework", "GeometryScriptingCore", "PCGGeometryScriptInterop"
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
