---
title: Masks
sidebar_position: 6
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Masks

Masks are named scalar rasters over the map. They feed routing costs, point filters, validation and, through the layout, the realizers and PCG graphs (for example `ForestDensity`, `RoadDistance` and `Exclusion`).

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Distance To

Distance (cm, or normalized) to the nearest connected path, POI footprint, portal or tagged region.

**Inputs:** `Domain` (Domain), `Paths` (Paths), `POIs` (POIs, optional), `Portals` (Portals, optional), `Regions` (Regions, optional)  
**Outputs:** `Mask` (Mask)

| Setting        | Type  | Default      | Description                                                                       |
| -------------- | ----- | ------------ | --------------------------------------------------------------------------------- |
| Mask Name      | name  | RoadDistance |                                                                                   |
| Cell Size      | float | 200          | Mask resolution, cm.                                                              |
| Path Types     | tags  |              | Only these path types (empty = all).                                              |
| From Path Edge | bool  | true         | Measure from the path edge (half width) instead of the centreline.                |
| Region Tags    | tags  |              | Regions with one of these tags are sources (empty = regions are ignored).         |
| Portal Radius  | float | 900          | Portal source radius, cm.                                                         |
| Normalize      | bool  | true         | Values are min(distance / MaxDistance, 1) when bNormalize, otherwise centimetres. |
| Max Distance   | float | 5000         |                                                                                   |

## Slope

Slope of the heightfield as a 0..1 mask (degrees / RangeDegrees).

**Inputs:** `HeightField` (HeightField)  
**Outputs:** `Mask` (Mask)

| Setting       | Type  | Default | Description                     |
| ------------- | ----- | ------- | ------------------------------- |
| Mask Name     | name  | Slope   |                                 |
| Range Degrees | float | 45      | Slope (degrees) that maps to 1. |

## Noise Mask

fBm noise in 0..1 over the domain.

**Inputs:** `Domain` (Domain)  
**Outputs:** `Mask` (Mask)

| Setting    | Type  | Default | Description                        |
| ---------- | ----- | ------- | ---------------------------------- |
| Mask Name  | name  | Noise   |                                    |
| Cell Size  | float | 200     |                                    |
| Wavelength | float | 15000   |                                    |
| Octaves    | int   | 4       |                                    |
| Contrast   | float | 1.5     | Multiplies the deviation from 0.5. |
| Bias       | float | 0       | Added after the contrast.          |

## Combine Masks

Combines two masks (B is resampled onto A's grid) or remaps one.

**Inputs:** `A` (Mask), `B` (Mask, optional)  
**Outputs:** `Mask` (Mask)

| Setting     | Type   | Default  | Description                                                                                                                                      |
| ----------- | ------ | -------- | ------------------------------------------------------------------------------------------------------------------------------------------------ |
| Operation   | MaskOp | Multiply | Values: **Add**; **Subtract**; **Multiply**; **Min**; **Max**; **Remap**: A only: [InMin, InMax] -> [OutMin, OutMax]; **Invert**: A only: 1 - A. |
| Invert B    | bool   | false    | Use 1 - B.                                                                                                                                       |
| In Min      | float  | 0        |                                                                                                                                                  |
| In Max      | float  | 1        |                                                                                                                                                  |
| Out Min     | float  | 0        |                                                                                                                                                  |
| Out Max     | float  | 1        |                                                                                                                                                  |
| Clamp 01    | bool   | true     |                                                                                                                                                  |
| Output Name | name   |          | Name of the result (None = A's name).                                                                                                            |

## Exclusion Mask

1 on paths, POI footprints, portals and anchor clearings (plus Margin), fading to 0 over Falloff. Feeds scatter density. Anchors (optional pin) clear a circle of their Radius, e.g. Scatter Anchors camps; anchors with Radius 0 add nothing.

**Inputs:** `Domain` (Domain), `Paths` (Paths, optional, multiple links), `POIs` (POIs, optional), `Portals` (Portals, optional), `Anchors` (Anchors, optional, multiple links)  
**Outputs:** `Mask` (Mask)

| Setting       | Type  | Default   | Description                                             |
| ------------- | ----- | --------- | ------------------------------------------------------- |
| Mask Name     | name  | Exclusion |                                                         |
| Cell Size     | float | 200       |                                                         |
| Margin        | float | 200       | Extra fully-excluded distance around every element, cm. |
| Falloff       | float | 800       | cm.                                                     |
| Portal Radius | float | 900       |                                                         |
