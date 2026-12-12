#pragma once

#include "NativeGameplayTags.h"

namespace MapForgeTags
{
	/** Root of all anchor tags emitted by layouts. Games register handlers for children of this tag. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor);

	/** Default tag of Voronoi cells inside the playable boundary. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Interior);

	/** Voronoi cells outside the organic boundary (impassable rim). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Rim);

	/** Path types. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path_Road);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path_Trail);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path_River);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path_Lake);
	/** Cave tunnel carved between chambers (Tunnels node). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Path_Tunnel);

	/** Cave regions: one per chamber (Cave Chambers). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Cave);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Cave_Chamber);

	/** Portal kinds. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Portal_Edge);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Portal_CaveMouth);
	/** Door or stairs in a room-kit dungeon (Place Room Modules). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Portal_Door);

	/**
	 * Room-kit dungeons.
	 * Module tags say what a room module can be used as; Room Grammar gives every abstract room one of them as its role and Place Room Modules picks modules
	 * that have it.
	 */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Chamber);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Corridor);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Entry);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Exit);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Boss);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_Treasure);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Room_DeadEnd);
	/** Door socket sizes: only sockets with the same size tag connect. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Socket);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Socket_Door);
	/** Region of one placed room (its footprint). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Room);

	/** Generic anchors emitted by MapForge nodes. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_PlayerStart);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_PortalArrival);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_Bridge);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_Junction);
	/** Local light (torch, crystal) spawned by the Anchor Lights realizer on every machine. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_Light);

	/** Example content tags (used by MFG_Example_Forest). Games can define their own instead. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_EnemyCamp);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_BossArena);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_Chest);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Anchor_Shrine);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(POI_Camp);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(POI_Shrine);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(POI_Ruins);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Clearing);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_DenseForest);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Region_Swamp);

	/** Theme keys: what realizers look up in a UMapForgeTheme. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Terrain);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Water);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Water_River);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Water_Lake);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Cliff);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Cliff_Rim);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_PathEdge);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_PathEdge_Road);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_PathEdge_Trail);
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Scatter);
	/** Portal mesh (Portals realizer); the first mesh of the set is used. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Portal);
	/** Cave wall material (Cave Walls realizer): walls and their top cap. */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_CaveWall);
	/** Optional light fixture meshes (torch, crystal) at light anchors (Anchor Lights realizer). */
	MAPFORGE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Theme_Light);
}
