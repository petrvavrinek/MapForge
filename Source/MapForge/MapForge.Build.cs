using UnrealBuildTool;

public class MapForge : ModuleRules
{
	public MapForge(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		/**
		 * Engine modules only: no PCG and no game-module dependency.
		 * StructUtils is intentionally absent: since UE 5.5 its types live in CoreUObject.
		 */
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"GameplayTags",
			"GeometryCore",
			"GeometryFramework",
			"DeveloperSettings",
			"InputCore",
			"UMG"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// Unique net ids identify players in session saves.
			"CoreOnline",
			"NavigationSystem",
			// Recast generator queries (dirty tiles per bounds) in the NavMesh realizer.
			"Navmesh",
			"NetCore",
			"Slate",
			"SlateCore",
			// Material resource access in the realization tests.
			"RenderCore",
			"RHI"
		});

		// "MapForge" Gameplay Debugger category (WITH_GAMEPLAY_DEBUGGER_MENU).
		SetupGameplayDebuggerSupport(Target);
	}
}
