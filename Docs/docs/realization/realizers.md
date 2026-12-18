---
title: Realizer reference
sidebar_position: 3
---

<!-- Generated from the realizer headers by the docs generator; edit the C++ comments, not this page's tables. -->

# Realizer reference

Realizers turn the layout into actors and components. A Map Type lists them in order; each run duplicates the stack into the map's instance. See [The pipeline](../concepts/pipeline.md#realization) for the Prepare, load, Apply and Teardown lifecycle, and [Custom realizers](../extending/custom-realizers.md) to write your own.

| Realizer                        | Runs on                                         | Stage   |
| ------------------------------- | ----------------------------------------------- | ------- |
| [Terrain](#terrain)             | Every machine                                   | Terrain |
| [Water](#water)                 | Every machine (cosmetic)                        | Full    |
| [Path Surface](#path-surface)   | Every machine (cosmetic unless Collision is on) | Full    |
| [Cliffs / Rim](#cliffs--rim)    | Every machine (cosmetic if Collision is off)    | Full    |
| [Prefabs](#prefabs)             | Every machine                                   | Full    |
| [PCG Scatter](#pcg-scatter)     | Every machine                                   | Full    |
| [Cave Walls](#cave-walls)       | Every machine                                   | Full    |
| [Room Kit](#room-kit)           | Every machine                                   | Terrain |
| [Portals](#portals)             | Server / standalone (replicated)                | Full    |
| [NavMesh](#navmesh)             | Server / standalone (clients optional)          | Full    |
| [Anchors](#anchors)             | Server / standalone, game worlds only           | Full    |
| [Anchor Lights](#anchor-lights) | Every machine (cosmetic)                        | Full    |

**Default outdoor stack** (Map Type > *Reset To Default Realizers*): Terrain, Water, Path Surface, Cliffs, Prefabs, PCG Scatter (when the MapForgePCG module is loaded), Portals, NavMesh, Anchors. Keep NavMesh before Anchors: anchor handlers spawn AI that needs the navmesh.

**Cosmetic** realizers are skipped on dedicated servers (and when a run sets *Skip Cosmetic*).

Every realizer has an **Enabled** checkbox, so you can switch one off without removing it from the stack.

## Terrain

*Runs on:* Every machine. *Stage:* Terrain.

Terrain: one UDynamicMeshComponent per heightfield chunk (64 x 64 m by default), with complex-as-simple collision cooked asynchronously in game worlds. Mesh data the terrain material reads (see M_MapForge_Terrain): Vertex colour R = road, G = trail, B = riverbank / water bed, A = rock (steep slope). UV0 world-plane position in metres (tiling textures). UV1 region layers 1 and 2 weight (UMapForgeTheme::TerrainRegionLayers). UV2 region layers 3 and 4 weight. Region weights are soft-blended across region borders so the material needs no index decoding.

| Setting               | Type                   | Default | Description                                                                                                            |
| --------------------- | ---------------------- | ------- | ---------------------------------------------------------------------------------------------------------------------- |
| Material Tag          | tag                    |         | Theme key of the terrain material.                                                                                     |
| Fallback Material     | soft MaterialInterface |         | Used when the theme has no material for MaterialTag.                                                                   |
| Road Types            | tags                   |         | Path types painted with the road weight (vertex colour R).                                                             |
| Trail Types           | tags                   |         | Path types painted with the trail weight (vertex colour G).                                                            |
| Water Types           | tags                   |         | Path types whose bed and banks get the riverbank weight (vertex colour B). Closed paths are filled.                    |
| Path Edge Softness    | float                  | 150     | Road/trail weight fades from 1 to 0 over this distance outside the path edge, cm.                                      |
| Path Edge Noise       | float                  | 80      | Noise on the path edge distance, cm (ragged edges).                                                                    |
| Bank Width            | float                  | 500     | Riverbank weight reaches this far beyond the water edge, cm (full weight up to half of it).                            |
| Rock Slope Start      | float                  | 28      | Slope (degrees) where the rock weight starts.                                                                          |
| Rock Slope Full       | float                  | 40      | Slope (degrees) of full rock weight.                                                                                   |
| Wall Mask Name        | name                   | WallSDF | Cave wall mask (signed distance, > 0 = rock). Floor within WallRockBand of a wall gets rock weight. Ignored if absent. |
| Wall Rock Band        | float                  | 150     | Width of the rock blend in front of cave walls, cm (0 = off).                                                          |
| Region Blend Distance | float                  | 800     | Width of the blend between region layers, cm.                                                                          |
| Collision             | bool                   | true    |                                                                                                                        |
| Async Cooking         | bool                   | true    | Cook collision off the game thread (game worlds only; editor worlds always cook synchronously).                        |
| Cast Shadows          | bool                   | true    |                                                                                                                        |

## Water

*Runs on:* Every machine (cosmetic). *Stage:* Full.

Water: a ribbon mesh along every river path and a flat polygon for every lake (closed water path). The layout stores no water level, so it is recovered from the carved heightfield: Carve Paths leaves the bank edge (half width from the centreline) at the water line, and a lake's shore at its surface height. River levels never rise along the flow or above either bank, and the surface ends at the highest ground next to the water, so its edge stays buried in the bank. Water has no collision. Ribbon UV0: U across (0..1), V along the flow in metres / ribbon width (scrolling flow textures).

| Setting            | Type                   | Default | Description                                                                                 |
| ------------------ | ---------------------- | ------- | ------------------------------------------------------------------------------------------- |
| River Types        | tags                   |         | Water surfaces have no collision.                                                           |
| Lake Types         | tags                   |         | Closed paths of these types become lakes.                                                   |
| River Material Tag | tag                    |         |                                                                                             |
| Lake Material Tag  | tag                    |         |                                                                                             |
| Fallback Material  | soft MaterialInterface |         | Used when the theme has no water material.                                                  |
| Surface Offset     | float                  | 30      | Surface sits this far below the recovered water line, cm (hides the exact shoreline).       |
| Shore Overlap      | float                  | 200     | The surface extends up to this far past the water edge into the bank, cm; it stops at the highest ground within this distance. |
| River Step         | float                  | 200     | River ribbon sample spacing, cm.                                                            |
| Level Smoothing    | float                  | 1500    | Moving average of the river level along the flow, cm. Only ever lowers the level. |

## Path Surface

*Runs on:* Every machine (cosmetic unless Collision is on). *Stage:* Full.

Path surface: roads and trails get their look from the terrain material weights (painted by the Terrain realizer). This realizer adds optional spline-mesh edge pieces (curbs, stones, logs) from the theme along both edges. Pieces are left out over water (bridges) and next to portals.

| Setting         | Type                  | Default | Description                                                             |
| --------------- | --------------------- | ------- | ----------------------------------------------------------------------- |
| Edges           | array of PathEdgeRule |         |                                                                         |
| Water Clearance | float                 | 300     | No edge pieces within this distance of water paths (rivers, lakes), cm. |
| Water Types     | tags                  |         |                                                                         |
| Collision       | bool                  | false   |                                                                         |

### Path Edge Rule

Edge pieces for one path type.

| Setting        | Type  | Default | Description                                                                         |
| -------------- | ----- | ------- | ----------------------------------------------------------------------------------- |
| Path Type      | tag   |         |                                                                                     |
| Theme Tag      | tag   |         | Theme mesh set of the edge pieces. No meshes in the theme = no edges for this type. |
| Edge Offset    | float | 40      | Distance of the piece centreline outside the path edge, cm.                         |
| Segment Length | float | 400     | Length of one spline-mesh piece, cm. The mesh is stretched along its X axis to fit. |
| Height Offset  | float | 0       | Raises (or sinks) the pieces relative to the ground, cm.                            |
| Gap Chance     | float | 0       | Fraction of pieces left out at random (0..1), for broken edges.                     |

## Cliffs / Rim

*Runs on:* Every machine (cosmetic if Collision is off). *Stage:* Full.

Cliffs / Rim: instanced cliff kit pieces (theme mesh sets) along plateau risers and around the map boundary. Pieces are scaled from their mesh bounds to the riser they cover, so any rock mesh works. Risers: samples on a jittered grid where the final ground is steeper than MinSlopeDegrees and the Cliff mask (from Plateaus / Cliffs) is set; Exclusion keeps them off paths, POIs and portals. Rim: rows of taller pieces just outside the playable boundary, with gaps at portals and water. Instances are grouped per mesh variant and heightfield chunk (one ISM each) for later chunk streaming.

| Setting             | Type  | Default   | Description                                                                                 |
| ------------------- | ----- | --------- | ------------------------------------------------------------------------------------------- |
| Plateau Tag         | tag   |           |                                                                                             |
| Rim Tag             | tag   |           | Falls back to the PlateauTag set when the theme has no rim pieces.                          |
| Cliff Mask Name     | name  | Cliff     | Riser pieces only where this mask is >= 0.4 (None or missing mask = slope only).            |
| Exclusion Mask Name | name  | Exclusion | No pieces where this mask is >= 0.5 (paths, POIs, portals). None or missing = no exclusion. |
| Min Slope Degrees   | float | 33        |                                                                                             |
| Min Riser Height    | float | 150       | Risers lower than this get no pieces, cm.                                                   |
| Piece Spacing       | float | 300       | Sample grid spacing along risers, cm.                                                       |
| Width Factor        | float | 1.6       | Piece width as a multiple of PieceSpacing (> 1 overlaps neighbours).                        |
| Top Offset          | float | 30        | Pieces reach this far above the riser top, cm.                                              |
| Bury Depth          | float | 100       | Pieces start this far below the ground, cm.                                                 |
| Yaw Jitter          | float | 12        | Random yaw (degrees, +-) and tilt (pitch/roll, +-).                                         |
| Tilt Jitter         | float | 6         |                                                                                             |
| Rim                 | bool  | true      |                                                                                             |
| Rim Spacing         | float | 700       | Spacing of rim pieces along the boundary, cm.                                               |
| Rim Offset          | float | 300       | Distance of the first row outside the boundary, cm.                                         |
| Rim Rows            | int   | 2         |                                                                                             |
| Rim Row Spacing     | float | 450       |                                                                                             |
| Rim Height          | float | 1200      | Height of the first row above the ground, cm (later rows are taller).                       |
| Rim Depth           | float | 500       |                                                                                             |
| Portal Clearance    | float | 2500      | Gap around portals, cm.                                                                     |
| Collision           | bool  | true      |                                                                                             |
| Max Pieces          | int   | 30000     | Safety cap on the number of pieces.                                                         |

## Prefabs

*Runs on:* Every machine. *Stage:* Full.

Prefabs: hand-made POI content on the flattened POI pads. Content comes from the POI's own content (PrefabActor / PrefabLevel) or from the theme's prefab set for the POI's ThemeKey (see UMapForgeTheme::ResolvePOIContent). Blueprint prefab actors and Packed Level Actor Blueprints spawn in one step; PrefabLevel POIs are streamed in as runtime Level Instances (ULevelStreamingDynamic::LoadLevelInstance) and must hold only static/cosmetic content. Every UMapForgeAnchorMarker inside a prefab becomes an anchor (GetRealizedAnchors) with an id derived from the POI id and the marker name, so it is stable on every machine. This realizer only collects them; the Anchors realizer dispatches them.

| Setting         | Type  | Default | Description                                                                 |
| --------------- | ----- | ------- | --------------------------------------------------------------------------- |
| Height Offset   | float | 0       | Raises every prefab above the pad, cm.                                      |
| Level Instances | bool  | true    | Stream PrefabLevel POIs in as Level Instances (off = such POIs stay empty). |

## PCG Scatter

*Runs on:* Every machine. *Stage:* Full.

PCG Scatter: trees, rocks and grass from designer PCG graphs fed by the layout. One UPCGComponent (GenerateOnDemand) per heightfield chunk and graph, plus one per POI clearing whose content has a PCG graph. The theme picks each region's graph (UMapForgeTheme::ScatterGraphs; MapForge.Theme.Scatter is the default): a chunk whose regions use different graphs gets one component per graph, each limited to its regions. Seeds come from the instance seed + chunk index / POI id, so every machine scatters the same content. The graphs read the layout through the MapForge PCG nodes (Get MapForge Mask / Paths / Regions / Exclusion), which clip to the component's chunk or clearing. Scattered content is cosmetic or static collision; never replicated. Cut-away (as the Cave Walls realizer's): on machines with a local player, scattered meshes whose material has the CutawayRadius parameter (e.g. trees using M_MapForge_CaveWall or a project material with the same parameters) get dynamic instances that a UMapForgeCutawayComponent drives. Those with collision are its occluders: only while one of them hides the player is it cut open above the player's feet. Meshes without collision are cut only when something else blocks the view.

| Setting               | Type  | Default | Description                                                                                                                                                                                             |
| --------------------- | ----- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Chunk Scatter         | bool  | true    | Per-chunk scatter with the theme's region graphs.                                                                                                                                                       |
| POI Clearings         | bool  | true    | Per-POI clearing scatter with the POI content's PCG graph.                                                                                                                                              |
| Region Blend Distance | float | 1500    | Where regions with different scatter graphs meet, each graph thins out over this distance on both sides of the border (dithered per point) instead of stopping at the polygon edge, cm. 0 = hard edges. |
| Cutaway               | bool  | true    | Cut scattered meshes with a cut-away material near the player while they hide the player from the camera (local players only, game worlds).                                                                 |
| Cutaway Radius        | float | 450     | Radius of the cut around the player, cm.                                                                                                                                                                    |
| Cutaway Height        | float | 150     | Meshes are cut above this height over the player's feet, cm.                                                                                                                                                |
| Cutaway Softness      | float | 120     | Width of the dithered fade at the edge of the cut, cm.                                                                                                                                                      |
| Cutaway Camera Offset | float | 150     | The cut's centre moves this far from the player towards the camera, cm.                                                                                                                                     |
| Cutaway Fade Time     | float | 0.2     | Seconds for the cut to open or close when the view gets blocked or clear.                                                                                                                                   |

## Cave Walls

*Runs on:* Every machine. *Stage:* Full.

Cave Walls: extrudes the layout's WallSDF mask (Cave Chambers / Tunnels) into rock walls. Marching squares on the SDF give the wall contour; every contour segment becomes a strip of quads from below the floor to WallHeight (with noisy height, roughness and a flared base), and the solid side gets a top cap at the same height. Split into heightfield-sized chunks: walls with complex collision (they block pawns and cut the navmesh), caps without collision. Readability with the steep game camera: the wall material is given to a UMapForgeCutawayComponent. Every frame it traces from the camera to the local player's pawn against the wall chunks; only while a wall hides the pawn does the material hide the walls and cap above CutawayHeight within a small CutawayRadius of the pawn (fading in and out over CutawayFadeTime; see M_MapForge_CaveWall).

| Setting                 | Type                   | Default | Description                                                                                                                                                                                                                                                                                                         |
| ----------------------- | ---------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Mask Name               | name                   | WallSDF | Mask with the signed distance to the walls (cm, > 0 = rock).                                                                                                                                                                                                                                                        |
| Material Tag            | tag                    |         | Theme key of the wall material (walls, cap, visible ceiling).                                                                                                                                                                                                                                                       |
| Fallback Material       | soft MaterialInterface |         | Used when the theme has no material for MaterialTag.                                                                                                                                                                                                                                                                |
| Wall Height             | float                  | 550     | Wall height above the floor, cm.                                                                                                                                                                                                                                                                                    |
| Height Noise            | float                  | 150     | +- variation of the wall top, cm.                                                                                                                                                                                                                                                                                   |
| Height Noise Wavelength | float                  | 900     |                                                                                                                                                                                                                                                                                                                     |
| Bury Depth              | float                  | 100     | Walls start this far below the floor, cm.                                                                                                                                                                                                                                                                           |
| Rows                    | int                    | 4       | Vertical subdivisions of the walls (more = rougher faces).                                                                                                                                                                                                                                                          |
| Roughness               | float                  | 45      | +- sideways bulges of the wall face, cm (the top edge stays on the contour).                                                                                                                                                                                                                                        |
| Roughness Wavelength    | float                  | 350     |                                                                                                                                                                                                                                                                                                                     |
| Base Flare              | float                  | 60      | The wall foot leans this far into the cave (sloped walls read better from above), cm.                                                                                                                                                                                                                               |
| Collision               | bool                   | true    |                                                                                                                                                                                                                                                                                                                     |
| Async Cooking           | bool                   | true    |                                                                                                                                                                                                                                                                                                                     |
| Cast Shadows            | bool                   | true    |                                                                                                                                                                                                                                                                                                                     |
| Ceiling                 | CaveCeiling            | None    | Off by default. ShadowOnly keeps the sun out without hiding anything. Values: **None**: Open to the sky; **ShadowOnly**: An invisible slab that only casts shadows: the sun does not light the cave, local lights do; **Visible**: A visible slab with the wall material (the cut-away opens it around the player). |
| Ceiling Offset          | float                  | 200     | Above the highest wall top, cm.                                                                                                                                                                                                                                                                                     |
| Cutaway                 | bool                   | true    | Cut the walls near the player while they hide the player from the camera (local players only, game worlds).                                                                                                                                                                                                         |
| Cutaway Radius          | float                  | 350     | Radius of the cut around the player, cm.                                                                                                                                                                                                                                                                            |
| Cutaway Height          | float                  | 150     | Walls are cut above this height over the player's feet, cm.                                                                                                                                                                                                                                                         |
| Cutaway Softness        | float                  | 120     | Width of the dithered fade at the edge of the cut, cm.                                                                                                                                                                                                                                                              |
| Cutaway Camera Offset   | float                  | 120     | The cut's centre moves this far from the player towards the camera (walls between them matter most), cm.                                                                                                                                                                                                            |
| Cutaway Fade Time       | float                  | 0.2     | Seconds for the cut to open or close when the view gets blocked or clear.                                                                                                                                                                                                                                           |

## Room Kit

*Runs on:* Every machine. *Stage:* Terrain.

Room Kit: assembles a room-kit dungeon (FMapLayout::Rooms, from Place Room Modules). Spawns each room's module prefab at its placement (the theme's prefab set for the module's ThemeKey replaces the module's own prefab), a wall cap in every socket no connection or nothing else uses (the kit's cap for the socket's size), and the kit's optional door frame once per connection. Pieces are keyed by the heightfield chunk their position falls into and spawned chunk by chunk. The kit is read on the game thread at the start of Apply; the prefab classes then load asynchronously (Apply returns Continue until they are in). Cut-away (as the Cave Walls realizer's): on machines with a local player, module materials that have the CutawayRadius parameter (M_MapForge_CaveWall and its instances) are swapped for per-instance dynamic instances that a UMapForgeCutawayComponent drives, and the module primitives with collision are its occluders.

| Setting               | Type  | Default | Description                                 |
| --------------------- | ----- | ------- | ------------------------------------------- |
| Height Offset         | float | 0       | Raises every piece, cm.                     |
| Spawn Doors           | bool  | true    | Spawn the kit's door frames at connections. |
| Cutaway               | bool  | true    |                                             |
| Cutaway Radius        | float | 350     |                                             |
| Cutaway Height        | float | 150     |                                             |
| Cutaway Softness      | float | 120     |                                             |
| Cutaway Camera Offset | float | 120     |                                             |
| Cutaway Fade Time     | float | 0.2     |                                             |

## Portals

*Runs on:* Server / standalone (replicated). *Stage:* Full.

Spawns an AMapForgePortal for every layout portal, on the ground, with the theme's MapForge.Theme.Portal mesh (or a placeholder pad). Portal Class replaces it with a Blueprint child that has its [own look and effects](../worlds/travel-and-portals.md#your-own-portal). The destination and locked state come from the session's rolled world. Server / standalone only: clients receive the portals through replication.

| Setting       | Type  | Default | Description                                                                                             |
| ------------- | ----- | ------- | ------------------------------------------------------------------------------------------------------- |
| Height Offset | float | 0       | Lifts the portal above the heightfield, cm.                                                             |
| Portal Class  | class | None    | Portal to spawn: a Blueprint child of MapForgePortal with its own look. None = the plain portal.        |
| Portal Class By Destination | map | empty | Portal to spawn when the link leads to a map of that Map Type, instead of Portal Class.            |

## NavMesh

*Runs on:* Server / standalone (clients optional). *Stage:* Full.

Runtime navigation for one instance. Spawns a navigation bounds volume over the instance's layout, lets the navigation system build the tiles in it and waits until they are built, so the Anchors realizer (which runs after this one) can spawn agents that path right away. Teardown removes the volume, which drops the instance's tiles. Needs a navmesh with Runtime Generation = Dynamic (Project Settings > Navigation Mesh). Game worlds only, never in editor previews. Server and standalone only unless UMapForgeSettings::bBuildNavMeshOnClients. Geometry: every collidable primitive of the instance that can affect navigation (terrain chunks, cliffs, prefabs, blocking scatter). Cosmetic scatter (grass) is created with CanEverAffectNavigation = false and no collision.

| Setting               | Type  | Default | Description                                                                                                                                                                                                                                                                                                                                                 |
| --------------------- | ----- | ------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Bounds Margin XY      | float | 500     | Added around the layout bounds on X and Y, cm (content at the very edge, e.g. rim cliffs).                                                                                                                                                                                                                                                                  |
| Bounds Margin Below   | float | 500     | Below the lowest terrain vertex, cm.                                                                                                                                                                                                                                                                                                                        |
| Bounds Margin Above   | float | 2000    | Above the highest terrain vertex, cm (walkable prefab roofs, bridges).                                                                                                                                                                                                                                                                                      |
| Build Timeout Seconds | float | 20      | The run stops waiting for the build after this long and logs what was still pending (agents then path on a partial navmesh).                                                                                                                                                                                                                                |
| Feed Tile Generator   | bool  | true    | Recast starts new tile tasks only when the navigation system ticks, once per frame, which ties the build time to the frame rate (1 km forest: about 1.4 s at 150 fps, 2.5 s at 60 fps). When set, the realizer also ticks the tile generator for the rest of its realization slice each frame (budgeted realization only), so the worker threads stay busy. |

## Anchors

*Runs on:* Server / standalone, game worlds only. *Stage:* Full.

Dispatches every anchor of the instance (layout anchors plus prefab anchor markers) to the game's anchor handlers: the Map Type's UMapForgeAnchorHandlerSet first, then handlers registered on UMapForgeSubsystem. Runs last. Server / standalone only, and only in game worlds (not in editor previews). Teardown calls TeardownForAnchor and destroys what the handlers left alive.

## Anchor Lights

*Runs on:* Every machine (cosmetic). *Stage:* Full.

Anchor Lights: a point light (and optionally a theme mesh, e.g. a torch or a glowing crystal) at every layout anchor with Tag (MapForge.Anchor.Light, from the Cave Light Anchors node). Cosmetic: built on every machine, unlike the server-only anchor handlers, because lights are not replicated gameplay. The mesh comes from the theme's MapForge.Theme.Light mesh set; without one only the light is placed.

| Setting             | Type   | Default         | Description                                     |
| ------------------- | ------ | --------------- | ----------------------------------------------- |
| Anchor Tag          | tag    |                 |                                                 |
| Mesh Tag            | tag    |                 | Theme mesh set placed at each light (optional). |
| Light Height        | float  | 220             | Light height above the floor, cm.               |
| Color               | colour | (1, 0.62, 0.32) |                                                 |
| Intensity           | float  | 60              | Candela.                                        |
| Default Radius      | float  | 1400            | Used when the anchor has no radius, cm.         |
| Intensity Variation | float  | 0.25            | +- random intensity variation per light (0..1). |
| Cast Shadows        | bool   | false           | Dynamic shadows are expensive with many lights. |
