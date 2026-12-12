#include "MapForgeGameplayTags.h"

namespace MapForgeTags
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor, "MapForge.Anchor", "Root tag for MapForge layout anchors.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Interior, "MapForge.Region.Interior", "Region inside the playable boundary.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Rim, "MapForge.Region.Rim", "Region outside the organic boundary (impassable rim).");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path, "MapForge.Path", "Root tag for path types.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path_Road, "MapForge.Path.Road", "Main road.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path_Trail, "MapForge.Path.Trail", "Narrow side trail.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path_River, "MapForge.Path.River", "River centreline (flows from the first point to the last).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path_Lake, "MapForge.Path.Lake", "Closed lake shoreline.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Path_Tunnel, "MapForge.Path.Tunnel", "Cave tunnel carved between chambers.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Cave, "MapForge.Region.Cave", "Root of cave region tags.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Cave_Chamber, "MapForge.Region.Cave.Chamber", "Cave chamber (its Voronoi cell: the chamber and the rock and tunnels around it).");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Portal_Edge, "MapForge.Portal.Edge", "Portal at the map edge (a path leading out).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Portal_CaveMouth, "MapForge.Portal.CaveMouth", "Cave entrance inside the map.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Portal_Door, "MapForge.Portal.Door", "Door or stairs in a room-kit dungeon.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room, "MapForge.Room", "Root of room module tags (room-kit dungeons).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Chamber, "MapForge.Room.Chamber", "Ordinary room.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Corridor, "MapForge.Room.Corridor", "Corridor between rooms.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Entry, "MapForge.Room.Entry", "Room holding the entry portal.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Exit, "MapForge.Room.Exit", "Room holding an exit portal (main or side exit).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Boss, "MapForge.Room.Boss", "Boss room.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_Treasure, "MapForge.Room.Treasure", "Treasure room.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Room_DeadEnd, "MapForge.Room.DeadEnd", "Small dead-end room with a single door.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Socket, "MapForge.Socket", "Root of door socket size tags.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Socket_Door, "MapForge.Socket.Door", "Standard door socket (3 m).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Room, "MapForge.Region.Room", "Footprint of one placed room module.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_PlayerStart, "MapForge.Anchor.PlayerStart", "Player spawn next to the entry portal.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_PortalArrival, "MapForge.Anchor.PortalArrival", "Arrival transform next to a portal.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_Bridge, "MapForge.Anchor.Bridge", "Where a road crosses a river.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_Junction, "MapForge.Anchor.Junction", "Where roads or trails meet or cross.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_Light, "MapForge.Anchor.Light", "Local light (torch, crystal), spawned by the Anchor Lights realizer.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_EnemyCamp, "MapForge.Anchor.EnemyCamp", "Example: enemy camp.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_BossArena, "MapForge.Anchor.BossArena", "Example: boss arena centre.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_Chest, "MapForge.Anchor.Chest", "Example: loot chest spot (anchor marker in the camp prefab).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Anchor_Shrine, "MapForge.Anchor.Shrine", "Example: shrine interaction spot (anchor marker in the shrine prefab).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(POI_Camp, "MapForge.POI.Camp", "Example POI: camp clearing.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(POI_Shrine, "MapForge.POI.Shrine", "Example POI: shrine.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(POI_Ruins, "MapForge.POI.Ruins", "Example POI: ruins.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Clearing, "MapForge.Region.Clearing", "Example region: open clearing.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_DenseForest, "MapForge.Region.DenseForest", "Example region: dense forest.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Region_Swamp, "MapForge.Region.Swamp", "Example region: swamp.");

	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme, "MapForge.Theme", "Root tag for theme keys (assets realizers look up by tag).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Terrain, "MapForge.Theme.Terrain", "Terrain material (an instance of M_MapForge_Terrain or a replacement).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Water, "MapForge.Theme.Water", "Water material (fallback for rivers and lakes).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Water_River, "MapForge.Theme.Water.River", "River water material.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Water_Lake, "MapForge.Theme.Water.Lake", "Lake water material.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Cliff, "MapForge.Theme.Cliff", "Cliff kit pieces along plateau risers.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Cliff_Rim, "MapForge.Theme.Cliff.Rim", "Cliff kit pieces along the map boundary (falls back to Cliff).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_PathEdge, "MapForge.Theme.PathEdge", "Spline-mesh pieces along path edges.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_PathEdge_Road, "MapForge.Theme.PathEdge.Road", "Road edge pieces (curbs, stones).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_PathEdge_Trail, "MapForge.Theme.PathEdge.Trail", "Trail edge pieces.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Portal, "MapForge.Theme.Portal", "Portal mesh used by the Portals realizer.");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_CaveWall, "MapForge.Theme.CaveWall", "Cave wall material (walls and their top cap; see M_MapForge_CaveWall for the cut-away parameters).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Light, "MapForge.Theme.Light", "Light fixture meshes placed at light anchors (optional).");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Theme_Scatter, "MapForge.Theme.Scatter", "Default PCG scatter graph for regions without their own (theme ScatterGraphs).");
}
