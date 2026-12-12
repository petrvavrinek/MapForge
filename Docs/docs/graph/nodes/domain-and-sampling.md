---
title: Domain and sampling
sidebar_position: 1
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Domain and sampling

Every graph starts with a **domain**: the map's extent and its organic playable boundary. Sampling nodes scatter and filter points inside it; the points usually become region sites, cave chambers or candidates for later nodes.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Bounds

Map extent centred on the instance origin, with an optional noise-warped organic boundary (impassable rim outside it).

**Inputs:** none  
**Outputs:** `Domain` (Domain)

| Setting              | Type  | Default | Description                                                     |
| -------------------- | ----- | ------- | --------------------------------------------------------------- |
| Size X               | float | 50000   | Full extent along X, cm.                                        |
| Size Y               | float | 50000   | Full extent along Y, cm.                                        |
| Organic Edge         | bool  | true    |                                                                 |
| Edge Inset           | float | 2000    | Minimum distance from the bounds rectangle to the boundary, cm. |
| Edge Noise Amplitude | float | 5000    | Extra inward warp at the noise peaks, cm.                       |
| Edge Noise Frequency | float | 3       | Roughly the number of bulges around the outline.                |
| Corner Squareness    | float | 4       | Superellipse exponent: 2 = ellipse, higher = squarer outline.   |
| Boundary Segments    | int   | 128     |                                                                 |

## Poisson Points

Blue-noise points over the domain (Bridson sampling): no two points closer than MinDistance.

**Inputs:** `Domain` (Domain)  
**Outputs:** `Points` (Points)

| Setting              | Type  | Default | Description                                                                                                                             |
| -------------------- | ----- | ------- | --------------------------------------------------------------------------------------------------------------------------------------- |
| Min Distance         | float | 4000    | cm.                                                                                                                                     |
| Max Points           | int   | 4096    |                                                                                                                                         |
| Attempts Per Point   | int   | 30      | Candidates tried around an active point before it is retired (Bridson's k).                                                             |
| Inside Boundary Only | bool  | false   | Keep only points inside the organic boundary. Leave off when feeding Voronoi Regions, so the cells outside the boundary become the rim. |
| Point Tags           | tags  |         |                                                                                                                                         |

## Jitter Points

Moves every point by a random offset. Optionally keeps points inside the organic boundary.

**Inputs:** `Points` (Points), `Domain` (Domain)  
**Outputs:** `Points` (Points)

| Setting              | Type  | Default | Description                                                                                               |
| -------------------- | ----- | ------- | --------------------------------------------------------------------------------------------------------- |
| Amount               | float | 500     | Max offset, cm.                                                                                           |
| Keep Inside Boundary | bool  | true    | With a Domain connected: a point whose jittered position would leave the boundary keeps its old position. |

## Filter Points

Keeps the points that pass every enabled test (boundary, region tags, mask range, point tags).

**Inputs:** `Points` (Points), `Domain` (Domain, optional), `Regions` (Regions, optional), `Mask` (Mask, optional)  
**Outputs:** `Points` (Points)

| Setting                    | Type  | Default | Description                                                                                         |
| -------------------------- | ----- | ------- | --------------------------------------------------------------------------------------------------- |
| Inside Boundary Only       | bool  | true    | Needs the Domain input.                                                                             |
| Min Distance From Boundary | float | 0       | Needs the Domain input. Distance the point must keep from the organic boundary, cm.                 |
| Region Tags                | tags  |         | Needs the Regions input. The region containing the point must have one of these tags (empty = any). |
| Excluded Region Tags       | tags  |         | Needs the Regions input. The region containing the point must have none of these tags.              |
| Mask Min                   | float | 0.5     | Needs the Mask input. Mask value at the point must be in [MaskMin, MaskMax].                        |
| Mask Max                   | float | 1       |                                                                                                     |
| Point Tags                 | tags  |         | The point must have one of these tags (empty = any).                                                |
| Excluded Point Tags        | tags  |         |                                                                                                     |

## Select N

Seeded selection of N points, optionally weighted by point weight and spaced apart.

**Inputs:** `Points` (Points)  
**Outputs:** `Points` (Points)

| Setting     | Type  | Default | Description                                                              |
| ----------- | ----- | ------- | ------------------------------------------------------------------------ |
| Count       | int   | 8       |                                                                          |
| Use Weights | bool  | true    | Points with a higher weight are more likely to be picked.                |
| Min Spacing | float | 0       | Picked points keep at least this distance from each other, cm (0 = off). |
