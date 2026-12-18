---
title: Themes
sidebar_position: 2
---

# Themes

A **Theme** (`UMapForgeTheme`, prefix `MFT_`) holds assets by gameplay tag, so one generation graph can be reskinned. Realizers ask for a tag such as `MapForge.Theme.Cliff.Rim`. **The most specific entry whose tag matches wins**, so a theme can provide just `MapForge.Theme.Cliff` and have it used for the rim as well.

Lookups only read the theme's arrays and never load anything. All assets are soft references, loaded in the run's single batched async load.

## Entries

| Array                     | Entry                                                                       | Used by                                                                                                                                                                                 |
| ------------------------- | --------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Materials**             | Tag, material                                                               | Terrain (`MapForge.Theme.Terrain`), Water (`MapForge.Theme.Water.River`, `.Lake`), Cave Walls (`MapForge.Theme.CaveWall`)                                                               |
| **Mesh Sets**             | Tag, mesh variants (mesh, override materials, weight)                       | Cliffs (`MapForge.Theme.Cliff`, `.Cliff.Rim`), Path Surface edges (`MapForge.Theme.PathEdge.Road`, `.Trail`), Anchor Lights (`MapForge.Theme.Light`), Portals (`MapForge.Theme.Portal`) |
| **Terrain Region Layers** | Up to four region tags                                                      | The terrain material's region layers 1 to 4. Vertices in a region with one of these tags get that layer's weight. Other regions show the base layer.                                    |
| **Prefabs**               | Tag, prefab variants (Blueprint actor or level, optional PCG graph, weight) | Prefabs realizer: POI content by the POI's content key (usually its type, such as `MapForge.POI.Camp`). Room Kit: modules with a theme key.                                             |
| **Scatter Graphs**        | Region tag, PCG graph                                                       | PCG Scatter: the graph that dresses regions with that tag. `MapForge.Theme.Scatter` is the default for every other region. A *None* graph means no scatter there.                       |
| **Minimap Ground Colors** | Region tag, colour                                                          | [Minimap](../worlds/minimap.md#ground-colours): the ground colour of regions with that tag. The first matching entry wins.                                                              |

Mesh variants are scaled by the realizers from their bounds, so any rock mesh works as a cliff piece. Variant weights are relative pick probabilities within the set.

## The terrain material

The Terrain realizer writes everything the material needs into the mesh, so the material needs no layout data:

| Channel         | Contents                                                 |
| --------------- | -------------------------------------------------------- |
| Vertex colour R | Road weight                                              |
| Vertex colour G | Trail weight                                             |
| Vertex colour B | Riverbank / water bed weight                             |
| Vertex colour A | Rock weight (steep slopes, and floor next to cave walls) |
| UV0             | World-plane position in metres (for tiling textures)     |
| UV1             | Region layers 1 and 2 weights                            |
| UV2             | Region layers 3 and 4 weights                            |

Region weights are soft-blended across region borders. `M_MapForge_Terrain` in `/MapForge/Materials` is a working master material to copy or instance.

## Fallbacks

Realizers that need a material have a **Fallback Material** setting, used when the theme has no entry. The defaults point at the master materials in `/MapForge/Materials`, so a map type without a theme still renders. Portals without a theme mesh use a placeholder pad. Anchor lights without a mesh set place only the light.
