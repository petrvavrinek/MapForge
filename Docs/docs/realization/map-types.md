---
title: Map types
sidebar_position: 1
---

# Map types

A **Map Type** (`UMapForgeMapType`, prefix `MFMT_`) is one kind of map: a generation graph, parameter overrides, a realizer stack and a theme. World assets, preview actors and sessions all work with map types.

Create one with **Content Browser > MapForge > Map Type**.

| Property                | Description                                                                                                                                                    |
| ----------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Graph**               | The [generation graph](../graph/graph-editor.md).                                                                                                              |
| **Parameter Overrides** | Overrides graph parameters by name.                                                                                                                            |
| **Max Attempts**        | Validation retries before generation gives up (default 8).                                                                                                     |
| **Theme**               | Assets by tag that the realizers use. Optional: realizers fall back to the plugin's default materials. See [Themes](themes.md).                                |
| **Realizers**           | The realization steps, applied in this order. A realizer's declared dependencies can move it later. See the [realizer reference](realizers.md).                |
| **Anchor Handlers**     | A tag-to-handler table for the Anchors realizer. It takes precedence over handlers registered in code. See [Anchor handlers](../extending/anchor-handlers.md). |

**Reset To Default Realizers** (a function on the Map Type, also callable from Python) replaces the stack with the default outdoor stack.

## Typical stacks

| Kind     | Stack                                                                                 |
| -------- | ------------------------------------------------------------------------------------- |
| Outdoor  | Terrain, Water, Path Surface, Cliffs, Prefabs, PCG Scatter, Portals, NavMesh, Anchors |
| Cave     | Terrain, Cave Walls, PCG Scatter, Portals, NavMesh, Anchors, Anchor Lights            |
| Room kit | Room Kit, Portals, NavMesh, Anchors, Anchor Lights                                    |

A graph and a stack must agree. The realizers read only what the layout contains: Water needs river or lake paths, Cave Walls needs the `WallSDF` mask, and Room Kit needs a room graph from Place Room Modules. A realizer with nothing to do finishes immediately.

## One graph, many looks

Because realizers ask the theme for assets by tag, several map types can share one graph and differ only in theme. Several themes can share one realizer stack. A "forest" and a "dead forest" are usually the same graph with two themes and different parameter overrides.
