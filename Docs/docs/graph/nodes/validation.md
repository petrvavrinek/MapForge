---
title: Validation
sidebar_position: 9
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Validation

Validation nodes check the layout and return **Fail** when it does not meet a rule. The whole graph then runs again with the next attempt, up to the Map Type's *Max Attempts*. Every seed still gives one fixed result, because the attempt number is part of every node's random seed.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Require Reachable

Floods the walkable mask (inside the boundary, not too steep, not blocked by masks or rivers except at bridges) from the entry portal. Fails if a portal or POI cannot be reached. Outputs the flood as a "Reachable" mask (1 = reached, 0.35 = walkable but cut off, 0 = blocked).

**Inputs:** `Domain` (Domain), `Portals` (Portals), `POIs` (POIs), `HeightField` (HeightField, optional), `BlockerMasks` (Mask, optional), `BlockerPaths` (Paths, optional, multiple links), `Bridges` (Anchors, optional, multiple links)  
**Outputs:** `Mask` (Mask)

| Setting              | Type  | Default   | Description                                                                          |
| -------------------- | ----- | --------- | ------------------------------------------------------------------------------------ |
| Cell Size            | float | 200       |                                                                                      |
| Max Walkable Slope   | float | 0.8       | Rise / run. Needs the HeightField input.                                             |
| Mask Block Threshold | float | 0.5       | Blocker masks block where their value exceeds this.                                  |
| Blocker Path Types   | tags  |           | Path types on BlockerPaths that block (empty = all).                                 |
| Target Tolerance     | float | 400       | A target counts as reached if any reached cell lies within its radius plus this, cm. |
| Entry Key            | name  | Entry     |                                                                                      |
| Require PO Is        | bool  | true      |                                                                                      |
| Mask Name            | name  | Reachable |                                                                                      |

## Require Count

Fails unless every rule's element count is within [Min, Max] (e.g. at least 1 exit, at least 3 camps).

**Inputs:** `POIs` (POIs, optional, multiple links), `Portals` (Portals, optional, multiple links), `Anchors` (Anchors, optional, multiple links), `Paths` (Paths, optional, multiple links), `Regions` (Regions, optional, multiple links)  
**Outputs:** none

| Setting | Type               | Default | Description |
| ------- | ------------------ | ------- | ----------- |
| Rules   | array of CountRule |         |             |

### Count Rule

| Setting           | Type        | Default | Description                                                                                              |
| ----------------- | ----------- | ------- | -------------------------------------------------------------------------------------------------------- |
| Element           | ElementType | POI     | Values: **POI**; **Portal**; **Anchor**; **Path**; **Region**.                                           |
| Tag               | tag         |         | POI type / portal kind / anchor tag / path type / region tag to count (empty = all). Hierarchical match. |
| Portal Key Prefix | string      |         | Portals only: key prefix (e.g. "Side" matches Side0, Side1). Empty = any.                                |
| Min               | int         | 1       |                                                                                                          |
| Max               | int         | -1      | -1 = no maximum.                                                                                         |

## Assert No Overlap

Fails if a POI footprint overlaps a blocking path (river, lake...), another POI or a portal.

**Inputs:** `POIs` (POIs), `Paths` (Paths, optional, multiple links), `Portals` (Portals, optional)  
**Outputs:** none

| Setting                        | Type  | Default | Description                                                         |
| ------------------------------ | ----- | ------- | ------------------------------------------------------------------- |
| Path Types                     | tags  |         | Path types that must not touch a footprint (empty = all).           |
| Ignore Connected Paths         | bool  | true    | Paths that start or end at a POI may overlap it (roads leading in). |
| Margin                         | float | 200     | Extra clearance, cm.                                                |
| Check PO Is Against Each Other | bool  | true    |                                                                     |
| Portal Radius                  | float | 900     | Portal pad radius for POI-vs-portal and path-vs-portal checks, cm.  |
