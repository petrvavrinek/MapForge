---
title: Shipped examples
sidebar_position: 2
---

# Shipped examples

MapForge ships four example map types, a world that links them, and a small travel world. They are the fastest way to see what each feature does, and the best starting point for your own maps.

## Content layout

| Folder                      | Contents                                                                                                                                                         |
| --------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `/MapForge/Materials`       | Master materials (`M_MapForge_Terrain`, `_Water`, `_Rock`, `_Simple`, `_CaveWall`). The realizers fall back to these when a theme has no material.               |
| `/MapForge/Examples/Shared` | `MFH_Example_Debug` (debug anchor handlers), flat colour material instances, POI prefabs (`Prefabs/BP_MapForge_Camp`, `BP_MapForge_Shrine`, `LV_MapForge_Ruins`) |
| `/MapForge/Examples/Basic`  | The smallest useful graph: Bounds, Poisson Points, Voronoi Regions, Noise Height, Layout Output                                                                  |
| `/MapForge/Examples/Forest` | Outdoor forest with regions, roads, a river, POIs, terraces and scatter. Level: `MapForge_ForestSandbox`                                                         |
| `/MapForge/Examples/Cave`   | Cave chambers and tunnels with rock walls, light anchors and a camp. Level: `MapForge_CaveSandbox`                                                               |
| `/MapForge/Examples/Crypt`  | Room-kit dungeon: kit, `Modules/` (room modules), `Blueprints/` (room prefabs, wall cap, door frame). Level: `MapForge_CryptSandbox`                             |
| `/MapForge/Examples/World`  | `MFW_Example_World` (Forest, Crypt, DeepForest, Boss, with Cave and Ruin side areas) and `MapForge_WorldDemo`                                                    |
| `/MapForge/Examples/Travel` | A tiny world for trying out every travel policy. Level: `MapForge_TravelDemo`                                                                                    |

Asset prefixes: `MFG_` graph, `MFMT_` map type, `MFT_` theme, `MFW_` world, `MFH_` anchor handler set, `MFRK_` room kit, `MFRM_` room module.

## Try them

**Open a map type.** Double-click `MFMT_Example_Forest`. The [Map Type editor](../realization/map-types.md#the-map-type-editor) builds the map in a preview; change a realizer setting and it updates. **Play This Map** lets you walk through it.

**Preview a map in a level.** Open `MapForge_ForestSandbox`, select the `MapForgePreview` actor and press **Generate** in its details panel. Press **Reroll** for another seed. See [Preview actor](../tools/preview-actor.md).

**Walk a map.** In the same level, press **Play This Seed** on the preview actor. PIE starts with only that preview generating, and the players start at the layout's player start.

**Play the world.** Open `MapForge_WorldDemo` and press Play. A World Starter starts a session on `MFW_Example_World`, and you arrive in the Forest. Walk up to a portal and press E to travel (the example player controller binds it; MapForge itself binds no input).

**Try the travel policies.** Open `MapForge_TravelDemo` and play with two or more clients. Each Hub portal shows one policy: Solo, PullParty, and a ReadyCheck portal that unlocks after you visit a camp marker.

### What they look like

| Forest                                              | Cave                                               |
| --------------------------------------------------- | -------------------------------------------------- |
| ![Forest example](/img/screenshots/forest-full.png) | ![Cave example](/img/screenshots/cave-chamber.png) |

| Crypt                                                 | Forest, layout overlay only                                           |
| ----------------------------------------------------- | --------------------------------------------------------------------- |
| ![Crypt example](/img/screenshots/crypt-overview.png) | ![Forest layout overlay](/img/screenshots/preview-layout-overlay.png) |

| Forest, close up                                               | Cave, from above                                                 |
| -------------------------------------------------------------- | ---------------------------------------------------------------- |
| ![Forest road and cliffs](/img/screenshots/forest-closeup.png) | ![Cave chambers and tunnels](/img/screenshots/cave-overview.png) |

## The four map types

| Map type              | Graph highlights                                                                                    | Realizer stack                                                                        |
| --------------------- | --------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------- |
| `MFMT_Example_Basic`  | Bounds, Poisson, Voronoi, Noise Height                                                              | Default outdoor stack without scatter                                                 |
| `MFMT_Example_Forest` | Region tags, portals, POIs, Connect, Route Paths, River, Plateaus, Carve Paths, anchors, validation | Terrain, Water, Path Surface, Cliffs, Prefabs, PCG Scatter, Portals, NavMesh, Anchors |
| `MFMT_Example_Cave`   | Cave Chambers, Tunnels, wall portals, Cave Light Anchors                                            | Terrain, Cave Walls, PCG Scatter, Portals, NavMesh, Anchors, Anchor Lights            |
| `MFMT_Example_Crypt`  | Room Grammar, Place Room Modules, validation                                                        | Room Kit, Portals, NavMesh, Anchors, Anchor Lights                                    |
