// Copyright (c) Timofej Jermolaev. Licensed under the MIT License; see LICENSE.
using UnrealBuildTool;

public class MontageGraphEditor : ModuleRules
{
	public MontageGraphEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor == false)
		{
			throw new BuildException("MontageGraphEditor is an editor-only module!");
		}

		PrivateIncludePaths.Add("MontageGraphEditor/");

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"MontageGraph",
			"AdvancedPreviewScene",
			"AnimationBlueprintLibrary",
			"AnimGraph",
			"AssetTools",
			"DeveloperSettings",
			"EditorWidgets",
			"Persona",
			"SkeletonEditor",
			"ToolMenus",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AnimationModifiers",
			"ApplicationCore",
			"AssetRegistry",
			"ClassViewer",
			"Core",
			"CoreUObject",
			"EditorFramework",
			"EditorStyle",
			"Engine",
			"GameplayAbilities",
			"GameplayTags",
			"GraphEditor",
			"InputCore",
			"MessageLog",
			"Projects",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"UnrealEd",
		});
	}
}
