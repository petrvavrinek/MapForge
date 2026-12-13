---
title: Debugging
sidebar_position: 2
---

# Debugging

## In the editor

- **Graph editor**: select a node to see its output in the preview, with its time and output size. Compiler errors appear on the nodes. See [Graph editor](../graph/graph-editor.md).
- **Preview actor**: overlays, click-to-inspect, node and realizer timings, and *Print Layout Summary*. See [Preview actor](preview-actor.md).
- **World editor**: errors and warnings on the canvas, and **Roll** to see which side areas a world seed creates.

## Runtime overlay

In game worlds (PIE or packaged development builds), the runtime overlay draws the layout of every live instance on **this machine**: server instances on the server, local copies on a client. It uses the same drawing code as the editor preview. It is not available in Shipping builds.

| Console variable                       | Effect                                                      |
| -------------------------------------- | ----------------------------------------------------------- |
| `MapForge.Debug.Overlay 1`             | Turns the overlay on                                        |
| `MapForge.Debug.Overlay.Regions`       | Region outlines                                             |
| `MapForge.Debug.Overlay.Paths`         | Paths with their width                                      |
| `MapForge.Debug.Overlay.POIs`          | POI footprints                                              |
| `MapForge.Debug.Overlay.Portals`       | Portal pads and directions                                  |
| `MapForge.Debug.Overlay.Anchors`       | Anchors (including those realizers added) with their radius |
| `MapForge.Debug.Overlay.Bounds`        | Layout bounds and playable boundary                         |
| `MapForge.Debug.Overlay.HeightField`   | Heightfield grid coloured by height                         |
| `MapForge.Debug.Overlay.Mask <Name>`   | Colours a grid by this layout mask (empty = none)           |
| `MapForge.Debug.Overlay.Labels`        | Text labels near the camera                                 |
| `MapForge.Debug.Overlay.LabelDistance` | Labels farther than this from the camera are hidden, cm     |
| `MapForge.Debug.Overlay.HeightOffset`  | Height of the lines above the terrain, cm                   |
| `MapForge.Debug.Overlay.Thickness`     | Line thickness (0 = one pixel)                              |

The overlay rebuilds when an instance gets a new layout, finishes realizing, or an option changes, and hides with its instance.

## Gameplay Debugger

MapForge adds a **MapForge** category to the Gameplay Debugger (apostrophe key in PIE). For the debugged player it shows:

- the session: world asset, world seed, and every instance with its lifecycle, seed, slot, players, travellers and layout hash, plus any running ready check;
- the player's travel state on the server;
- the instance the player is in: layout and collision hashes and realization progress;
- the region under the pawn (id, area level, tags), outlined in the world;
- the nearest portal: key, distance, link and state.

**Shift+O** toggles the runtime overlay and **Shift+T** toggles the realizer timings.

## Console commands

| Command                                       | Effect                                                                                            |
| --------------------------------------------- | ------------------------------------------------------------------------------------------------- |
| `MapForge.Status`                             | Logs the session: instances, slots, players                                                       |
| `MapForge.Travel <WorldNode> [ArrivalPortal]` | Sends the first player to a node                                                                  |
| `MapForge.UsePortal`                          | The first player uses the nearest portal in range                                                 |
| `MapForge.GoToPortal <PortalKey> [use]`       | Moves the local pawn onto a portal                                                                |
| `MapForge.SetFlag <WorldNode> <Flag> [0\|1]`  | Sets a session state flag                                                                         |
| `MapForge.Ready [1\|0]`                       | Answers the running ready check                                                                   |
| `MapForge.Save [Slot]`                        | Saves the session to a save game slot (default `MapForge`)                                        |
| `MapForge.Load [Slot]`                        | Replaces the session with the one saved in a slot (default `MapForge`)                            |
| `MapForge.Net.ForceSnapshot 1`                | Server: always send the layout snapshot to travelling clients, to test the hash-mismatch fallback |

## Common problems

| Symptom                             | Likely cause                                                                                                                                         |
| ----------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- |
| Generation fails after all attempts | A validation node is too strict for the parameters (for example Require Count asks for more camps than fit). The preview's *Messages* name the node. |
| AI does not move                    | No NavMesh realizer before Anchors, or the project's navmesh is not set to *Runtime Generation: Dynamic*.                                            |
| Players fall through the map        | The pawn spawned before terrain collision existed. Keep *Place Players At Start* on for previews; sessions freeze the pawn until arrival.            |
| Walls are not cut away              | The wall material lacks the `Cutaway*` parameters. See [Caves](../realization/caves.md#cut-away).                                                    |
| A side area never appears           | Its rule's count parameter is not bound to the slot's *Count Parameter* in the parent graph, or *Max Count* is 0. Roll the seed in the world editor. |
| Clients see a different map         | A layout hash mismatch. Check the log for a snapshot fallback, and make sure clients and server run the same build and assets.                       |
