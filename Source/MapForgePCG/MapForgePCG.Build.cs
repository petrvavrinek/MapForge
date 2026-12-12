using UnrealBuildTool;

public class MapForgePCG : ModuleRules
{
	public MapForgePCG(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"MapForge",
			// Public: the MapForge PCG node settings derive from UPCGSettings.
			"PCG"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Preloads what the scatter graphs reference in the realization's batched load.
			"AssetRegistry",
			// The navmesh test queries the runtime navmesh.
			"NavigationSystem"
		});
	}
}
