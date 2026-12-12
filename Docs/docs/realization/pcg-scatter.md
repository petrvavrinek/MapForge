---
title: PCG scatter
sidebar_position: 4
---

# PCG scatter

Trees, rocks and grass come from ordinary **PCG graphs** that you author, fed with layout data through four MapForge PCG nodes. The [PCG Scatter realizer](realizers.md#pcg-scatter) (module `MapForgePCG`) runs them.

## How the realizer runs your graphs

- **Per chunk**: one `UPCGComponent` (Generate On Demand) per heightfield chunk and graph. The [theme](themes.md) chooses each region's graph through **Scatter Graphs**. `MapForge.Theme.Scatter` is the default for regions that match no other entry. A chunk whose regions use different graphs gets one component per graph, each limited to its regions.
- **Per POI clearing**: one component per POI whose content has a PCG graph (set on the theme's prefab variant, or the POI rule's content). This dresses the area around a camp or shrine.
- **Region borders**: where regions with different graphs meet, each graph thins out over *Region Blend Distance* (dithered per point) instead of stopping at the polygon edge.
- **Seeds** come from the instance seed plus the chunk index or POI id, so every machine scatters the same content.

## MapForge PCG nodes

All four nodes clip their output to the component's chunk or clearing.

### Get MapForge Mask

A jittered point grid over the component's area. Each point's **density** is the value of a layout mask (1 without a mask). Other masks can be written as float attributes named after them. The grid is aligned to the whole map, so neighbouring chunks continue it seamlessly.

| Setting            | Default         | Description                                                                                                                                                        |
| ------------------ | --------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Mask Name          | `ForestDensity` | Mask that becomes the point density. None = density 1.                                                                                                             |
| Point Spacing      | 400             | Grid spacing, cm.                                                                                                                                                  |
| Jitter             | 0.8             | Random offset of each point as a fraction of the spacing (0 = regular grid).                                                                                       |
| Min Density        | 0               | Points whose density is at or below this are dropped.                                                                                                              |
| Attribute Masks    |                 | Further masks written as float attributes (missing masks write 0).                                                                                                 |
| Filters            |                 | Keep a point only where a mask lies in [Min, Max]. Channel `FootprintDistance` is 0 at a POI clearing's centre and 1 at its footprint edge. All filters must pass. |
| Only Playable Area | false           | Drop points outside the playable boundary and inside cave rock.                                                                                                    |
| Point Extents      | 50              | Point extents, cm.                                                                                                                                                 |

Example: trees where `ForestDensity > 0.5` and roads are more than 4 m away. Use **Get MapForge Mask** (Mask `ForestDensity`) and a Density Filter 0.5 to 1, plus a filter on `RoadDistance`.

### Get MapForge Exclusion

One point per excluded cell of the `Exclusion` mask (paths, POI footprints, portals), with the cell as its bounds. Feed it into a **Difference** node's *Differences* pin to keep scatter off roads, rivers and POIs.

| Setting    | Default     | Description                                |
| ---------- | ----------- | ------------------------------------------ |
| Mask Name  | `Exclusion` |                                            |
| Threshold  | 0.5         | Cells at or above this value are excluded. |
| Cell Size  | 0           | Output cell size, cm (0 = the mask's own). |
| Box Height | 2000        | Height of the exclusion boxes, cm.         |

### Get MapForge Paths

The layout's paths as linear splines cut to the component's area, one spline per piece. Each spline is tagged with its path type (for example `MapForge.Path.Road`). Control point scale Y is width / 100, so spline samplers and Difference see the path's real width.

| Setting     | Default | Description                                                                  |
| ----------- | ------- | ---------------------------------------------------------------------------- |
| Path Types  |         | Types to output (children match). Empty = all.                               |
| Clip Margin | 0       | Grows the clip area, cm, so splines reach a little into neighbouring chunks. |

### Get MapForge Regions

The component's regions as closed linear splines (polygon outlines), cut to its area and tagged with the region's tags. Use a **Spline Sampler (Interior)** to scatter inside them.

| Setting                | Default | Description                                                               |
| ---------------------- | ------- | ------------------------------------------------------------------------- |
| Region Tags            |         | Regions with any of these tags. Empty = all.                              |
| Only Component Regions | true    | Only the regions this component dresses (the theme gave them this graph). |

## Example graphs

`/MapForge/Examples/Forest/PCG` holds `PCG_MapForge_ForestScatter`, `_MeadowScatter` and `_ClearingScatter`, and `/MapForge/Examples/Cave` holds `PCG_MapForge_CaveScatter` (stalagmites along the walls, debris on the floor). Open them to see the nodes in use.

## Collision, navigation and networking

Scattered content is cosmetic or static collision, and it is never replicated: every machine scatters its own identical copy. Give grass and other cosmetic meshes no collision and turn off *Can Ever Affect Navigation*, so the [NavMesh realizer](realizers.md#navmesh) ignores them. Blocking scatter, such as trees and large rocks, keeps its collision and cuts the navmesh.

Check the PCG Scatter line in the preview actor's realizer timings when a theme feels slow to realize.
