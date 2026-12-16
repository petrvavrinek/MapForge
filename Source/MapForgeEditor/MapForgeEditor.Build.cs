using UnrealBuildTool;

public class MapForgeEditor : ModuleRules
{
	public MapForgeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"MapForge"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"AssetDefinition",
			"AssetTools",
			"ContentBrowser",
			"GameplayTags",
			"GraphEditor",
			"InputCore",
			"LevelEditor",
			"MessageLog",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"ToolWidgets",
			"UnrealEd"
		});
	}
}
