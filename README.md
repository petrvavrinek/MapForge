# MapForge: making a new map type

MapForge generates maps at runtime from a seed. This page is the short path from nothing to a map players can walk into.

A **Map Type** = a **Generation Graph** (the layout: regions, paths, POIs,
portals, anchors, heights) + a **Theme** (prefabs, PCG graphs and materials by tag) +
a **Realizer stack** (what turns the layout into actors). A **World asset**
links Map Types into a network through portals.

The examples in `/MapForge/Examples` are the best starting point
(`MFMT_Example_Forest`, `_Cave`, `_Crypt`; world `MFW_Example_World`). If they
are missing, run `Plugins/MapForge/Scripts/create_example_content.py` in the
editor's Python console.

Content layout:

| Folder            | Contents                                                                                                    |
| ----------------- | ----------------------------------------------------------------------------------------------------------- |
| `Materials`       | Master materials (`M_MapForge_*`); the realizers load their defaults from here                              |
| `Examples/Shared` | Debug anchor handlers, flat colour material instances, POI prefabs (`Prefabs/`)                             |
| `Examples/Basic`  | Minimal graph + map type (bounds, regions, height)                                                          |
| `Examples/Forest` | Outdoor forest: graph, theme, map type, terrain instance, scatter graphs (`PCG/`), `MapForge_ForestSandbox` |
| `Examples/Cave`   | Cave: graph, theme, map type, floor instance, scatter graph, `MapForge_CaveSandbox`                         |
| `Examples/Crypt`  | Room-kit crypt: graph, theme, map type, kit, materials, `Modules/`, `Blueprints/`, `MapForge_CryptSandbox`  |
| `Examples/World`  | `MFW_Example_World` and its `MapForge_WorldDemo` level                                                      |
| `Examples/Travel` | Small travel/portal world and `MapForge_TravelDemo` (`create_travel_example.py`)                            |

## 1. Graph

1. Content Browser → right-click → **MapForge → Generation Graph**. Or duplicate
   an example graph (`MFG_Example_Forest`, `_Cave`, `_Crypt`) and change it.
2. Build the layout from the palette (right-click in the graph). A typical
   outdoor graph: Bounds → Poisson Points → Voronoi Regions → Assign Region Tags
   → Place Portals → Place POIs → Connect → Route Paths → Noise Height →
   Carve Paths / Flatten Footprints → Player Start / Portal Arrival → Scatter
   Anchors → **Layout Output**. Caves use Cave Chambers + Tunnels; room-kit
   dungeons use Room Grammar + Place Room Modules.
3. **Portals:** every portal the map has comes from a *slot*: a Place Portals
   entry (key, placement: boundary / region with tags / cave wall, count) or a
   Room Grammar exit (`Entry`, `MainExit`, `Side0..`). Use `Entry` for the way
   in. For optional side areas add a slot (e.g. `Side`) whose count is bound to
   a graph parameter (e.g. `SideExitCount`): the world asset writes the rolled
   count into it.
4. Compile (save). Errors and warnings show on the nodes; select a node to see
   its output in the preview, with its time and size.

## 2. Map Type and theme

1. **MapForge → Map Type**. Set **Graph**, **Theme** (or **MapForge → Theme**
   for a new one: prefab sets by POI type, PCG scatter graphs by region tag,
   materials) and **Parameter Overrides** if the graph's defaults do not fit.
2. **Realizers**: copy the stack of the closest example. Outdoor: Terrain,
   Water, Path Surface, Cliffs, Prefabs, PCG Scatter, Portals, NavMesh, Anchors.
   Cave: Terrain, Cave Walls, PCG Scatter, Portals, NavMesh, Anchors, Anchor
   Lights. Room kit: Room Kit, Portals, NavMesh, Anchors, Anchor Lights.
   Keep NavMesh before Anchors (anchors wait for the navmesh).
3. **Anchor Handlers** (optional): what spawns at enemy camps, chests, the boss
   arena. EOTD's set lives in the game, not in the plugin.

## 3. Preview

Drop a `MapForgePreviewActor` (Place Actors panel, search "MapForge") in a level
(e.g. `/MapForge/Examples/Forest/MapForge_ForestSandbox`), set its
Map Type, then **Generate**. Stage `Layout only` is instant and draws the
overlays; `Full` builds everything. **Reroll** tries another seed.

- Click an overlay element (portal, POI, anchor, region, path) in the viewport
  to see its id, tags, area level and the node that made it ("why is this
  camp here?").
- **Play This Seed** starts PIE in this level with only this preview
  generating, players at its player start. Save the actor in the level first:
  the graph editor's preview cannot be played.
- The status text shows the layout hash, attempts and time per node and per
  realizer. Budget: generate → realized in under 3 s.

## 4. Wire it into the world

Open the world asset (e.g. `MFW_Example_World`, or **MapForge → World (Map Network)**):

1. Right-click the canvas → **Add Map** and pick the Map Type. The box lists
   the portal keys the Map Type places.
2. Drag from a portal pin to another map's pin to link them (e.g.
   `Forest.MainExit` ↔ `NewMap.Entry`). Select the link to set its travel
   policy (`Solo`, `ReadyCheck`, `PullParty`) and conditions.
3. Optional side areas: right-click a map → **Add Side-Area Rule**, then in the
   **Selection** panel pick the parent's slot (e.g. `Side`), its count
   parameter, Min/Max count and a weighted pool of Map Types with their
   arrival portal (usually `Entry`). Where the side portals appear is decided
   by the parent's slot, not by the rule.
4. Right-click → **Set Start Map** on the map sessions start in.
5. Fix everything red. Errors (a link to a portal the Map Type does not place,
   a rule on an unknown slot, a pool map without its arrival portal...) stop a
   session from starting. Yellow warnings (unlinked portals, unreachable maps)
   do not.
6. Type a world seed and **Roll** (with *Show rolled side areas*) to see which
   side areas that seed creates; double-click any map to preview it with the
   seed the session would use.

## Checks

- Automation tests: `MapForge` (Session Frontend, or
  `UnrealEditor-Cmd EOTD.uproject -ExecCmds="Automation RunTests MapForge;Quit" -unattended -nullrhi`).
- `MapForge.Profile.Examples` prints the generate → realized time of the
  examples for listen, client and dedicated stacks; add your Map Type there to
  measure it the same way. Run with `-trace=cpu,frame,bookmark` for an Unreal
  Insights capture.
- Determinism: the same Map Type, parameters and seed always give the same
  layout hash. A change that alters layouts changes the maps of existing seeds.
