---
title: The layout
sidebar_position: 2
---

# The layout

`FMapLayout` is the full output of generation. It holds **plain data only**: no actors, no asset loads. Coordinates are centimetres, local to the instance origin, and X/Y is the map plane.

| Field         | Type                 | Contents                                                                                                                          |
| ------------- | -------------------- | --------------------------------------------------------------------------------------------------------------------------------- |
| `Header`      | `FMapLayoutHeader`   | Seed, map type id, graph version (content hash of the compiled graph), bounds, organic boundary polygon, attempt, layout hash     |
| `HeightField` | `FMapHeightField`    | Heights on a regular vertex grid, stored in square chunks (64 x 64 cells by default). Optional hole mask per chunk.               |
| `Masks`       | `FMapMask[]`         | Named scalar rasters (`ForestDensity`, `RoadDistance`, `Exclusion`, `WallSDF`...), sorted by name                                 |
| `Regions`     | `FMapRegion[]`       | Counter-clockwise polygons with tags and an area level                                                                            |
| `Paths`       | `FMapPath[]`         | Polylines with a width per point, a type tag (Road, Trail, River...) and optional endpoints. Closed paths are lakes.              |
| `POIs`        | `FMapPOI[]`          | Points of interest: type, transform, footprint, content (prefab actor, prefab level, PCG graph or theme key), anchors, area level |
| `Portals`     | `FMapPortal[]`       | Named portal slots (`Entry`, `MainExit`, `Side0`...) with a transform (forward points into the map), a kind and a link            |
| `Anchors`     | `FMapAnchor[]`       | Gameplay spots: tag, transform, radius, area level and handler-specific params                                                    |
| `Rooms`       | `FMapRoomGraph`      | Room-kit dungeons only: placed rooms (module, transform, used sockets) and their connections                                      |
| `Extensions`  | `FInstancedStruct[]` | Project-specific data                                                                                                             |

Every element has a stable `FMapForgeId` derived from the node that made it and its index in that node's sorted output. Ids are the same on every machine, which is how [session state](../worlds/sessions.md#session-state) and anchor handlers refer to elements.

## Pin data types

Data flows between graph nodes along typed pins. Pins are coloured by type in the graph editor.

| Type          | Contents                                                                                                              |
| ------------- | --------------------------------------------------------------------------------------------------------------------- |
| `Domain`      | Bounds plus the organic boundary outline. In caves and room kits it also carries the walls (a signed-distance field). |
| `Points`      | Weighted 2D points with tags                                                                                          |
| `Regions`     | Polygons with tags                                                                                                    |
| `Graph`       | Abstract connectivity: nodes (POIs and portals) and edges with a type                                                 |
| `Paths`       | Polylines with width and a type tag                                                                                   |
| `HeightField` | Chunked heights                                                                                                       |
| `Mask`        | A named scalar raster                                                                                                 |
| `POIs`        | Points of interest                                                                                                    |
| `Portals`     | Named portal slots                                                                                                    |
| `Anchors`     | Gameplay spots                                                                                                        |
| `RoomGraph`   | Room-kit placement                                                                                                    |
| `Layout`      | The final aggregate                                                                                                   |
