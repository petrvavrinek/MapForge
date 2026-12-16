---
title: Map types
sidebar_position: 1
---

# Map types

A **Map Type** (`UMapForgeMapType`, prefix `MFMT_`) is one kind of map: a generation graph, variable overrides, a realizer stack and a theme. World assets, preview actors and sessions all work with map types.

Create one with **Content Browser > MapForge > Map Type**.

| Property                | Description                                                                                                                                                    |
| ----------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Graph**               | The [generation graph](../graph/graph-editor.md).                                                                                                              |
| **Variable Overrides**  | Values for the graph's exposed variables. Others use its defaults.                                                                                              |
| **Max Attempts**        | Validation retries before generation gives up (default 8).                                                                                                     |
| **Theme**               | Assets by tag that the realizers use. Optional: realizers fall back to the plugin's default materials. See [Themes](themes.md).                                |
| **Realizers**           | The realization steps, applied in this order. A realizer's declared dependencies can move it later. See the [realizer reference](realizers.md).                |
| **Anchor Handlers**     | A tag-to-handler table for the Anchors realizer. It takes precedence over handlers registered in code. See [Anchor handlers](../extending/anchor-handlers.md). |

**Reset To Default Realizers** (a function on the Map Type, also callable from Python) replaces the stack with the default outdoor stack.

## The Map Type editor

Double-click a map type to open its editor: the realizer stack on the left, a preview of the built map with the problems found below it, and on the right the settings of the selected realizer and of the map type.

![The Map Type editor with MFMT_Example_Forest open](/img/screenshots/map-type-editor.png)

### Realizers

- The checkbox switches a realizer off without losing its settings.
- Drag a row to reorder the stack. **+ Realizer** adds one, the bin removes it, and the right-click menu duplicates and moves.
- The time next to each realizer is from the last build. Hover over it to see worker thread, game thread and asynchronous time.
- A warning icon means the Problems panel has something about that realizer.

### Preview

The preview runs the same code as the game, scatter included, in its own scene. Nothing in it touches the open level.

| Control           | What it does                                                                                                                                                                                                  |
| ----------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Generate**      | Generates and builds the map again with the same seed.                                                                                                                                                        |
| **Auto Update**   | Updates the preview shortly after each change of the map type, its graph, its theme or a room kit. Seed and camera stay. Changes of realizers or theme rebuild the same layout instead of generating a new one. |
| **Full Map**      | How much to build: the layout only, the ground, or everything.                                                                                                                                                |
| **Overlays**      | Layout elements drawn over the map: paths, regions, points of interest, anchors, portals, labels.                                                                                                             |
| **Play This Map** | Plays the map type with the preview's seed, alone, in an empty temporary level. It uses the game mode of the open level.                                                                                      |

NavMesh and Anchors only do something in Play. Changes inside a PCG graph, mesh or material do not start an update: press **Generate**.

### Problems

Errors, warnings and notes, from the assets and from the last build:

- graph errors, a missing graph or theme,
- theme entries the enabled realizers look up but the theme does not have,
- realizers in an order that does not work, for example collision built after the navigation,
- warnings of the last generated seed, for example a camp that found no room.

Click a problem to select its realizer. Double-click to open the graph, theme or handler set it is about.

Your own realizers take part by overriding `GetThemeEntries` and `GetDependencies`.


| Kind     | Stack                                                                                 |
| -------- | ------------------------------------------------------------------------------------- |
| Outdoor  | Terrain, Water, Path Surface, Cliffs, Prefabs, PCG Scatter, Portals, NavMesh, Anchors |
| Cave     | Terrain, Cave Walls, PCG Scatter, Portals, NavMesh, Anchors, Anchor Lights            |
| Room kit | Room Kit, Portals, NavMesh, Anchors, Anchor Lights                                    |

A graph and a stack must agree. The realizers read only what the layout contains: Water needs river or lake paths, Cave Walls needs the `WallSDF` mask, and Room Kit needs a room graph from Place Room Modules. A realizer with nothing to do finishes immediately.

## One graph, many looks

Because realizers ask the theme for assets by tag, several map types can share one graph and differ only in theme. Several themes can share one realizer stack. A "forest" and a "dead forest" are usually the same graph with two themes and different variable overrides.
