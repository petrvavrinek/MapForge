---
title: Your first map type
sidebar_position: 3
---

# Your first map type

This page takes you from nothing to a map that players can walk into and travel out of. It follows the same steps the examples were built with.

A **Map Type** is a **Generation Graph** (the layout: regions, paths, POIs, portals, anchors, heights), a **Theme** (prefabs, PCG graphs and materials by tag) and a **Realizer stack** (what turns the layout into actors). A **World asset** links Map Types into a network through portals.

## 1. Build the graph

1. In the Content Browser, right-click and choose **MapForge > Generation Graph**. Or duplicate an example graph (`MFG_Example_Forest`, `_Cave`, `_Crypt`) and change it.
2. Right-click in the graph to open the palette and add nodes. A typical outdoor graph runs:

   ```text
   Bounds -> Poisson Points -> Voronoi Regions -> Assign Region Tags
     -> Place Portals -> Place POIs -> Connect -> Route Paths
     -> Noise Height -> Carve Paths / Flatten Footprints
     -> Player Start / Portal Arrival -> Scatter Anchors -> Layout Output
   ```

   The smallest useful graph is `MFG_Example_Basic`:

   ![The nodes of MFG_Example_Basic](/img/screenshots/graph-basic.png)

   Caves use [Cave Chambers and Tunnels](../graph/nodes/dungeon.md#cave-chambers). Room-kit dungeons use [Room Grammar and Place Room Modules](../graph/nodes/dungeon.md#room-grammar).
3. **Portals.** Every portal comes from a *slot*: an entry of [Place Portals](../graph/nodes/topology-and-pois.md#place-portals) (key, placement, count) or a Room Grammar exit (`Entry`, `MainExit`, `Side0`...). Use `Entry` for the way in. For optional side areas, add a slot (for example `Side`) whose count is bound to an exposed graph variable (for example `SideExitCount`). The world asset writes the rolled count into it.
4. Add validation: [Require Reachable](../graph/nodes/validation.md#require-reachable) and [Require Count](../graph/nodes/validation.md#require-count). A layout that fails is regenerated with the next attempt.
5. Compile (saving compiles too). Errors and warnings appear on the nodes. Select a node to see its output in the preview, with its time and size.

## 2. Create the map type and theme

1. **MapForge > Map Type**. Set **Graph**, **Theme** and, if the graph's defaults do not fit, **Variable Overrides**.
2. For a new theme use **MapForge > Theme**. A theme maps gameplay tags to materials, mesh sets, POI prefab sets and PCG scatter graphs. See [Themes](../realization/themes.md).
3. **Realizers.** Copy the stack of the closest example:

   | Kind     | Stack                                                                                 |
   | -------- | ------------------------------------------------------------------------------------- |
   | Outdoor  | Terrain, Water, Path Surface, Cliffs, Prefabs, PCG Scatter, Portals, NavMesh, Anchors |
   | Cave     | Terrain, Cave Walls, PCG Scatter, Portals, NavMesh, Anchors, Anchor Lights            |
   | Room kit | Room Kit, Portals, NavMesh, Anchors, Anchor Lights                                    |

   Keep **NavMesh before Anchors**: anchor handlers spawn agents that need the navmesh.
4. **Anchor Handlers** (optional): a handler set that says what spawns at enemy camps, chests or the boss arena. Your game provides these. See [Anchor handlers](../extending/anchor-handlers.md).

## 3. Preview it

Double-click the Map Type: its [editor](../realization/map-types.md#the-map-type-editor) builds the map in a preview that follows your changes and lists problems. **Play This Map** lets you walk through it.

![The Map Type editor](/img/screenshots/map-type-editor.png)

To see it in a level, drop a `MapForgePreviewActor` into it (Place Actors panel, search for "MapForge"), set its **Map Type** and press **Generate**.

- Stage **Layout only** is instant and draws the overlays. **Full** builds everything.
- **Reroll** tries another seed.
- Click an overlay element (portal, POI, anchor, region, path) to see its id, tags, area level and the node that made it.
- **Play This Seed** starts PIE in this level with only this preview generating. Save the actor in the level first.
- The status shows the layout hash, attempts, and the time per node and per realizer. Aim for generate-to-realized under 3 seconds.

See [Preview actor](../tools/preview-actor.md) for every option.

## 4. Wire it into a world

Open a world asset (for example `MFW_Example_World`), or create one with **MapForge > World (Map Network)**:

1. Right-click the canvas and choose **Add Map**, then pick your Map Type. The box lists the portal keys the Map Type places.
2. Drag from a portal pin to another map's pin to link them (for example `Forest.MainExit` to `NewMap.Entry`). Select the link to set its travel policy (`Solo`, `ReadyCheck`, `PullParty`) and conditions.
3. Optional side areas: right-click a map and choose **Add Side-Area Rule**. In the **Selection** panel pick the parent's slot (for example `Side`), the min and max count, and a weighted pool of Map Types with their arrival portal (usually `Entry`).
4. Right-click the first map and choose **Set As Start Map**.
5. Fix everything red. Errors stop a session from starting; yellow warnings (unlinked portals, unreachable maps) do not.
6. Type a world seed and press **Roll** (with *Show rolled side areas*) to see which side areas that seed creates. Double-click a map to preview it with the seed the session would use.

Finally, put an `AMapForgeWorldStarter` in a plain level, set its **World Asset**, and press Play. See [World asset](../worlds/world-asset.md) and [Sessions](../worlds/sessions.md).
