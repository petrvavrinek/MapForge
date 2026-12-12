#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "MapForgeExampleLibrary.generated.h"

class AActor;
class UMapForgeAnchorHandlerSet;
class UMapForgeGraph;
class UMapForgeMapType;
class UMapForgeRoomKit;
class UMapForgeRoomModule;
class UMapForgeWorldAsset;
class UMapForgeTheme;
class UMaterialInterface;
class UStaticMesh;
class UWorld;

/** The modules of the example crypt room kit. Sizes in metres; every doorway is a 3 m MapForge.Socket.Door. */
UENUM(BlueprintType)
enum class EMapForgeExampleRoom : uint8
{
	/** 12 x 12, four doorways. Entry. */
	EntryHall,
	/** 14 x 14, four doorways, an enemy camp. Chamber. */
	Chamber,
	/** 18 x 12, four doorways, an enemy camp (50 %). Chamber. */
	PillaredHall,
	/** 12 x 4, doorways at both ends. Corridor. */
	CorridorStraight,
	/** 6 x 6, doorways on two adjacent sides. Corridor. */
	CorridorCorner,
	/** 6 x 6, doorways on three sides. Corridor. */
	CorridorT,
	/** 22 x 22, doorways on opposite sides, the boss arena. Boss. */
	BossHall,
	/** 8 x 8, one doorway, a chest. Treasure, dead end. */
	TreasureRoom,
	/** 6 x 6, one doorway. Dead end. */
	DeadEnd,
	/** 10 x 10, two doorways (one is walled up behind the exit portal). Exit. */
	ExitStairs
};

/** Builds the example graphs in code, so the example assets and the automation tests share one definition. */
UCLASS()
class MAPFORGE_API UMapForgeExampleLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Replaces the graph's nodes, links and parameters with the outdoor forest example (portals, POIs, roads, a river, carving, masks, anchors, validation).
	 * Returns false if any node or link could not be created. bEditorLayout: positions the nodes in bands with comment boxes and routes long links through
	 * reroute nodes.
	 * Reroutes pass data through, so both variants generate the same maps.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildForestExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout = true);

	/**
	 * Fills the forest example theme: terrain and water materials, cliff pieces (CliffMesh with CliffMaterial, used for risers and the rim) and the terrain
	 * region layers Clearing, DenseForest, Swamp, Rim.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildForestExampleTheme(UMapForgeTheme* Theme, UMaterialInterface* TerrainMaterial, UMaterialInterface* WaterMaterial,
		UStaticMesh* CliffMesh, UMaterialInterface* CliffMaterial);

	/**
	 * Adds the prefab and scatter content to the forest example theme (replacing its Prefabs and ScatterGraphs): prefab sets for POI.Camp / POI.Shrine
	 * (Blueprint prefabs, dressed by ClearingScatter) and POI.Ruins (a Level Instance level), and the scatter graphs: ForestScatter as the
	 * MapForge.Theme.Scatter default, MeadowScatter for Region.Clearing, none for the Region.Rim beyond the boundary.
	 * Graphs are PCG graphs (UObject here: the core has no PCG dependency).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildForestExampleThemeContent(UMapForgeTheme* Theme, TSubclassOf<AActor> CampPrefab, TSubclassOf<AActor> ShrinePrefab, UWorld* RuinsLevel,
		UObject* ForestScatter, UObject* MeadowScatter, UObject* ClearingScatter);

	/**
	 * The example world (every node uses MapType, normally the forest example):
	 *   Forest (start) --MainExit/Entry--> DeepForest --MainExit/Entry--> Boss
	 * DeepForest -> Boss is a ReadyCheck link locked until the DeepForest flag "CampVisited" is set (walk into an enemy camp marker there).
	 * Forest rolls 1-2 side areas and DeepForest 0-1, from the pool {Cave, Ruin}: smaller maps of the same Map Type, linked from the parent's Side portals to
	 * their Entry and back.
	 * With a CaveMapType, every Cave choice generates a real cave of that Map Type, and the Forest rolls exactly one side area: the cave.
	 * With a CryptMapType a room-kit crypt joins the main chain: Forest --MainExit--> Crypt --MainExit--> DeepForest.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExampleWorld(UMapForgeWorldAsset* World, UMapForgeMapType* MapType, UMapForgeMapType* CaveMapType = nullptr,
		UMapForgeMapType* CryptMapType = nullptr);

	/**
	 * The cave example: chamber points -> Cave Chambers (WallSDF) -> portals against the walls (Entry is a cave mouth) -> camp POIs -> Connect -> Tunnels ->
	 * gentle floor, pads, enemy-camp and light anchors, arrivals, reachability and counts.
	 * Parameters: MapSize (26000), ChamberCount (7), CampCount (3), AreaLevel (1), HeightAmplitude (120), MainExitCount (0), SideExitCount (0).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCaveExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout = true);

	/**
	 * Fills a cave theme: floor (terrain) and wall materials, an optional light mesh (MapForge.Theme.Light), the camp prefab for POI.Camp and one scatter graph
	 * (stalagmites and debris) as the MapForge.Theme.Scatter default.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCaveExampleTheme(UMapForgeTheme* Theme, UMaterialInterface* FloorMaterial, UMaterialInterface* WallMaterial,
		UStaticMesh* LightMesh, TSubclassOf<AActor> CampPrefab, UObject* CaveScatter);

	/**
	 * Sets up a cave Map Type: Graph and Theme, and the default realizer stack without Water, Path Surface and Cliffs, plus Cave Walls (after the terrain;
	 * Ceiling: shadow only, so the sun stays out) and Anchor Lights.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool ConfigureCaveMapType(UMapForgeMapType* MapType, UMapForgeGraph* Graph, UMapForgeTheme* Theme);

	/**
	 * Fills a module of the example crypt kit (footprint, doorway sockets, tags, anchor markers) for the given room.
	 * Prefab: the module's visuals (MapForgeEditor builds a matching Blueprint from this data).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCryptExampleModule(UMapForgeRoomModule* Module, EMapForgeExampleRoom Room, TSubclassOf<AActor> Prefab);

	/** Fills the example crypt kit: the modules, and the wall cap and door frame for MapForge.Socket.Door. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCryptExampleKit(UMapForgeRoomKit* Kit, const TArray<UMapForgeRoomModule*>& Modules, TSubclassOf<AActor> WallCap, TSubclassOf<AActor> Door);

	/**
	 * The room-kit example: Room Grammar -> Place Room Modules (Kit) -> area levels, arrivals, reachability and counts.
	 * Parameters: AreaLevel (2), MainPathMin (5), MainPathMax (7), BranchCountMax (2), MainExitCount (1), SideExitCount (0).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCryptExampleGraph(UMapForgeGraph* Graph, UMapForgeRoomKit* Kit, bool bEditorLayout = true);

	/** Fills a crypt theme: just the light mesh (MapForge.Theme.Light) for the Anchor Lights realizer. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildCryptExampleTheme(UMapForgeTheme* Theme, UStaticMesh* LightMesh);

	/**
	 * Sets up a room-kit Map Type: Graph and Theme, and the default stack without Terrain, Water, Path Surface, Cliffs, Prefabs and scatter (the modules are
	 * the ground and walls), with Room Kit first and Anchor Lights added.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool ConfigureRoomKitMapType(UMapForgeMapType* MapType, UMapForgeGraph* Graph, UMapForgeTheme* Theme);

	/**
	 * Tiny graph for the travel example (/MapForge/Examples/Travel): a 50-60 m rounded square with gentle bumps, a low rim so nobody walks off, flat pads under
	 * the portals (Entry, MainExit, SideExitCount x Side), arrival points and a couple of enemy-camp anchors (debug markers; one unlocks the Hub's ReadyCheck
	 * portal).
	 * Generates in milliseconds.
	 * Parameters: MapSize (5500), HeightAmplitude (60), CampCount (2), SideExitCount (0).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildTravelExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout = true);

	/**
	 * Small world for trying out travel (/MapForge/Examples/Travel), one case per portal of the Hub:
	 *
	 *   Hub (start) --MainExit--> Meadow     Solo: only you travel (party split)
	 *               --Side0-----> Grove      PullParty: everyone travels; Grove's MainExit is sealed (no link)
	 *               --Side1-----> Arena      ReadyCheck, locked until the Hub flag "CampVisited" is set (walk into a
	 *                                        camp marker in the Hub); Arena's MainExit leads back to the Hub's Entry
	 *   Meadow rolls exactly one side area ("Meadow.Hollow0"): a rolled node with a dotted id.
	 *
	 * Every way back is the reverse of its link.
	 * MapType is meant to use BuildTravelExampleGraph (50-60 m maps).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildTravelExampleWorld(UMapForgeWorldAsset* World, UMapForgeMapType* MapType);

	/**
	 * Debug marker handlers for the example anchors (EnemyCamp, BossArena, Chest, Shrine).
	 * EnemyCamp markers set the node flag "CampVisited" when visited.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExampleDebugHandlerSet(UMapForgeAnchorHandlerSet* HandlerSet);
};
