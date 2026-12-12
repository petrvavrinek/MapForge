---
title: Regions
sidebar_position: 2
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Regions

Regions partition the map into tagged polygons. Tags decide what grows where: the theme picks terrain layers and scatter graphs by region tag, and POIs, anchors and routing costs can prefer or avoid regions.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Voronoi Regions

Voronoi cells around the input points, Lloyd-relaxed and clipped to the domain bounds.

**Inputs:** `Points` (Points), `Domain` (Domain)  
**Outputs:** `Regions` (Regions)

| Setting          | Type | Default | Description                                                                                 |
| ---------------- | ---- | ------- | ------------------------------------------------------------------------------------------- |
| Lloyd Iterations | int  | 2       | Lloyd relaxation passes (0 = raw Voronoi). Each pass moves every site to its cell centroid. |
| Cell Tag         | tag  |         | Tag for cells whose site lies inside the organic boundary.                                  |
| Rim Tag          | tag  |         | Tag for cells whose site lies outside the organic boundary.                                 |

## Assign Region Tags

Adds tags to regions by noise, distance from the entry portal or count rules ("1-2 swamp cells, never adjacent to entry").

**Inputs:** `Regions` (Regions), `Portals` (Portals)  
**Outputs:** `Regions` (Regions)

| Setting   | Type                   | Default | Description                                        |
| --------- | ---------------------- | ------- | -------------------------------------------------- |
| Rules     | array of RegionTagRule |         |                                                    |
| Entry Key | name                   | Entry   | Portal key of the entry (needs the Portals input). |

### Region Tag Rule

One rule of Assign Region Tags. Rules run in order.

| Setting                 | Type          | Default | Description                                                                                                                                                                                                                                                     |
| ----------------------- | ------------- | ------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Tag                     | tag           |         | Tag added to the selected regions.                                                                                                                                                                                                                              |
| Mode                    | RegionTagMode | Count   | Values: **Noise**: Regions whose centroid noise value (0..1) is at least NoiseThreshold; **DistanceFromEntry**: Regions whose centroid lies in [MinDistance, MaxDistance] from the entry portal; **Count**: A random number of regions in [CountMin, CountMax]. |
| Required Tags           | tags          |         | Candidates must have one of these tags (empty = any).                                                                                                                                                                                                           |
| Excluded Tags           | tags          |         | Candidates must have none of these tags. Defaults to the rim.                                                                                                                                                                                                   |
| Exclusive               | bool          | true    | Skip regions that an earlier rule of this node already tagged.                                                                                                                                                                                                  |
| Never Adjacent To Entry | bool          | false   | Never the region containing the entry portal, nor its neighbours.                                                                                                                                                                                               |
| Noise Wavelength        | float         | 25000   |                                                                                                                                                                                                                                                                 |
| Noise Threshold         | float         | 0.6     |                                                                                                                                                                                                                                                                 |
| Min Distance            | float         | 0       |                                                                                                                                                                                                                                                                 |
| Max Distance            | float         | 5000    |                                                                                                                                                                                                                                                                 |
| Count Min               | int           | 1       |                                                                                                                                                                                                                                                                 |
| Count Max               | int           | 2       |                                                                                                                                                                                                                                                                 |
| Spread Out              | bool          | true    | Count mode: picked regions are never neighbours of each other.                                                                                                                                                                                                  |

## Merge Regions

Merges edge-adjacent regions that carry identical tags into one polygon.

**Inputs:** `Regions` (Regions)  
**Outputs:** `Regions` (Regions)

| Setting       | Type  | Default | Description                                                   |
| ------------- | ----- | ------- | ------------------------------------------------------------- |
| Tags To Merge | tags  |         | Only regions with one of these tags are merged (empty = all). |
| Tolerance     | float | 1       | Vertex matching tolerance, cm.                                |

## Warp Region Borders

Bends the borders between regions with noise so they look organic instead of straight Voronoi edges. Shared borders bend identically on both sides (regions stay a seamless partition); the outer edge of the map stays straight and every corner where borders meet stays in place. Place it after Merge Regions.

**Inputs:** `Regions` (Regions)  
**Outputs:** `Regions` (Regions)

| Setting              | Type  | Default | Description                                                                                       |
| -------------------- | ----- | ------- | ------------------------------------------------------------------------------------------------- |
| Amplitude            | float | 1500    | Largest sideways offset of a border, cm (also capped by MaxFractionOfEdge).                       |
| Wavelength           | float | 5000    | Size of the largest bends, cm.                                                                    |
| Octaves              | int   | 3       | Noise detail: 1 = smooth curves, more = rougher, coastline-like borders.                          |
| Segment Length       | float | 250     | Spacing of the new border vertices, cm.                                                           |
| Max Fraction Of Edge | float | 0.25    | The offset of an edge never exceeds this fraction of its length, so short edges cannot fold over. |
| Tolerance            | float | 1       | Vertex matching tolerance, cm.                                                                    |
