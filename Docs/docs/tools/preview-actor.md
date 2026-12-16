---
title: Preview actor
sidebar_position: 1
---

# Preview actor

`AMapForgePreviewActor` previews a Map Type and seed in any level, using the same generation and realization code as the game. Find it in the **Place Actors** panel by searching for "MapForge".

Nothing it creates is saved or dirties the level, and none of it is copied into PIE.

To work on one map type, its [editor](../realization/map-types.md#the-map-type-editor) is usually quicker: it has the same preview and needs no level. Use the preview actor to see a map next to other actors of a level.

![The details of a preview actor, Stage set to Layout only](/img/screenshots/preview-actor.png)

With **Stage** set to *Layout only*, the preview draws the layout as debug overlays (cells, regions, roads, river, bounds) without realizing actors:

![Layout overlays of the Forest example](/img/screenshots/preview-layout-overlay.png)

## Buttons

| Button                   | Action                                                                                                                                                                                                                             |
| ------------------------ | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Generate**             | Generates the seed asynchronously and realizes it up to *Stage*.                                                                                                                                                                   |
| **Reroll**               | Picks a new random seed, then generates.                                                                                                                                                                                           |
| **Clear**                | Removes the overlay and the realized content.                                                                                                                                                                                      |
| **Play This Seed**       | Starts PIE in this level with this Map Type and seed. Only this preview generates (other preview actors stay idle); it realizes everything, and the players start at the layout's player start. Save the actor in the level first. |
| **Print Layout Summary** | Logs every portal, POI, path and anchor of the last layout (id, type, position, area level).                                                                                                                                       |

## Settings

| Setting                  | Default     | Description                                                                                                                         |
| ------------------------ | ----------- | ----------------------------------------------------------------------------------------------------------------------------------- |
| Map Type                 |             | The map to preview.                                                                                                                 |
| Seed                     | 1           |                                                                                                                                     |
| Variable Overrides       |             | Applied after the Map Type's own overrides.                                                                                         |
| Stage                    | Layout only | **Layout only**: debug overlays, instant. **Terrain**: overlays plus the Terrain realizer. **Full**: every realizer of the stack.   |
| Generate On Begin Play   | true        | In PIE and game worlds: generate this seed at BeginPlay and realize it at *Stage*, budgeted like at runtime. Lets you walk the map. |
| Place Players At Start   | true        | In game worlds: when realization finishes, move every player's pawn to the layout's player start.                                   |
| Play Budget Milliseconds | 12          | Realization budget in game worlds, ms per frame. The editor preview is unbudgeted.                                                  |

### Overlays

| Setting                 | Draws                                                                                  |
| ----------------------- | -------------------------------------------------------------------------------------- |
| Draw Bounds             | Bounds and the organic boundary                                                        |
| Draw Points             | Debug points emitted by nodes (for example Poisson Points)                             |
| Draw Regions            | Region outlines                                                                        |
| Draw Height Field       | The heightfield grid, coloured by height (or by *Overlay Mask*)                        |
| Draw Paths              | Paths coloured by type, with their width as edge lines                                 |
| Draw POIs               | POI footprints                                                                         |
| Draw Portals            | Pads with an arrow pointing into the map                                               |
| Draw Anchors            | Anchors with their radius                                                              |
| Draw Labels             | Text labels for portals, POIs and anchors (tag and area level); size with *Label Size* |
| Draw Other Debug Shapes | Debug shapes of other categories (for example the Connect graph)                       |
| Overlay Mask            | Colours the heightfield grid by this layout mask instead of by height                  |

*Height Field Draw Resolution*, *Overlay Height Offset* and *Line Thickness* tune how the overlay draws.

## Status and inspection

After a run the actor's details show:

- **Status**, **Layout Hash** and **Attempts**.
- **Total Milliseconds** and **Node Timings**: time per node.
- **Realizer Timings**: prepare, apply and async time per realizer, a summary line, and the wall time from Generate to fully realized against the 3 second budget.
- **Messages**: warnings from generation and realization.
- **Selected Element**: click an overlay element in the viewport (portal, POI, anchor, room, path or region) to see its id, tags, area level and **the graph node that made it**. This answers "why is this camp here?".
