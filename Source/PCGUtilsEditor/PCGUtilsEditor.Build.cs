// Copyright Max Harris

using UnrealBuildTool;

public class PCGUtilsEditor : ModuleRules
{
    public PCGUtilsEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "GameplayTags",
                "PCGUtils",
                "PCGUtilsCore",
				"PCGUtilsDynMeshCore",
				"PCGUtilsDynMesh",
				"PCGUtilsPainter",
				"PCGUtilsTextures",
				"PCGUtilsGeometryCollection",
				"PCGUtilsFracture",
				"PCGUtilsVoxel",
				// The Selector pin type (FPCGUtilsSelectorDataTypeInfo) gets the selector pin icons here. Nothing
				// depends on PCGUtilsSelectors, so the editor module may.
				"PCGUtilsSelectors",
                "PCG",
                "SlateCore",
                "Slate",
                
                "GeometryScriptingCore",
                "Projects",
                "RenderCore",
                "RHI",
                "ModelingOperators",
                "UnrealEd"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "GeometryCore",
                "GeometryFramework",
                "DynamicMesh",
                "ModelingComponents",
                
                "PCGEditor",
                "PropertyPath",

                "UnrealEd",
                "PropertyEditor",
                "EditorStyle",
                "Projects",   

                "AppFramework",
                "ApplicationCore",
                "AssetDefinition",
                "AssetTools",
                "AssetRegistry",

                "ContentBrowser",
                "DesktopWidgets",
                "DetailCustomizations",
                "DeveloperSettings",
                
                "EditorFramework",
                "EditorScriptingUtilities",
                "EditorStyle",
                "EditorSubsystem",
                "EditorWidgets",
                
                "GraphEditor",
                "InputCore",
                "Kismet",
                "KismetWidgets",
                
                "RenderCore",
                "SourceControl",
                "StructUtilsEditor",
                "ToolMenus",
                "ToolWidgets",
                "TypedElementFramework",
                "TypedElementRuntime",
				
                "LevelEditor",
                "SceneOutliner",
                "AdvancedPreviewScene",

                "ComponentVisualizers"
            }
        );

        // FGeometryCollection (Chaos) for the GC data visualisation (DataVisualizations/PCGUtilsGeometryCollectionDisplay),
        // set up the same way PCGUtilsFracture pulls it in.
        SetupModulePhysicsSupport(Target);
        // FDataflowTransformSelection, which GC Selectors evaluate into (the GC visualisation tests resolve one).
        PrivateDependencyModuleNames.Add("DataflowCore");

        // Authoring modules. Only Private/ComponentsEditor may include their headers (PCGUtils.Modules.AuthoringBoundary).
        // To remove them, delete these two names, that folder, and its Register/Unregister calls in PCGUtilsEditor.cpp.
        PrivateDependencyModuleNames.Add("PCGUtilsComponents");
        PrivateDependencyModuleNames.Add("PCGUtilsModifiers");
    }
}
