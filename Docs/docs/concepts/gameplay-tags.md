---
title: Gameplay tags
sidebar_position: 4
---

# Gameplay tags

MapForge describes almost everything with gameplay tags: region kinds, path types, POI types, anchors, room roles and theme keys. Matching is **hierarchical**: a rule for `MapForge.Path` matches `MapForge.Path.Road`, and a theme entry for `MapForge.Theme.Cliff` also serves `MapForge.Theme.Cliff.Rim` when nothing more specific exists.

You can add your own tags under any of these roots, or use tags from your game.

## Native tags

| Root              | Tags                                                                                                                                                           |
| ----------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `MapForge.Region` | `Interior`, `Rim`, `Clearing`, `DenseForest`, `Swamp`, `Cave`, `Cave.Chamber`, `Room`                                                                          |
| `MapForge.Path`   | `Road`, `Trail`, `River`, `Lake`, `Tunnel`                                                                                                                     |
| `MapForge.POI`    | `Camp`, `Shrine`, `Ruins`                                                                                                                                      |
| `MapForge.Portal` | `Edge`, `Door`, `CaveMouth`                                                                                                                                    |
| `MapForge.Anchor` | `PlayerStart`, `PortalArrival`, `EnemyCamp`, `BossArena`, `Chest`, `Shrine`, `Bridge`, `Junction`, `Light`                                                     |
| `MapForge.Room`   | `Entry`, `Exit`, `Chamber`, `Corridor`, `DeadEnd`, `Boss`, `Treasure`                                                                                          |
| `MapForge.Socket` | `Door`                                                                                                                                                         |
| `MapForge.Theme`  | `Terrain`, `Water`, `Water.River`, `Water.Lake`, `Cliff`, `Cliff.Rim`, `PathEdge`, `PathEdge.Road`, `PathEdge.Trail`, `CaveWall`, `Light`, `Portal`, `Scatter` |

## How tags are used

- **Regions** get tags from Voronoi Regions (interior or rim), [Assign Region Tags](../graph/nodes/regions.md#assign-region-tags), cave chambers and rooms. Later nodes filter by them (POIs only in clearings, anchors prefer dense forest), and the theme picks terrain layers and scatter graphs by them.
- **Path types** decide routing width, carving (flatten for roads, channel for rivers), terrain paint and edge pieces.
- **Anchor tags** pick the [anchor handler](../extending/anchor-handlers.md) that spawns gameplay there.
- **Theme tags** are the keys realizers use to ask the [theme](../realization/themes.md) for assets.
