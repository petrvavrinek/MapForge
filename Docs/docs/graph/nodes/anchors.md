---
title: Anchors
sidebar_position: 7
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Anchors

Anchors are gameplay spots: player starts, portal arrivals, enemy camps, chests, bridges. MapForge only places them; your game's [anchor handlers](../../extending/anchor-handlers.md) decide what spawns there.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Scatter Anchors

Scatters tagged anchors (e.g. enemy camps) by count or density, away from portals, the entry, POIs and paths, preferring some regions. Area level comes from the region under the anchor.

**Inputs:** `Domain` (Domain), `Portals` (Portals), `POIs` (POIs, optional), `Paths` (Paths, optional), `Regions` (Regions, optional), `Density` (Mask, optional)  
**Outputs:** `Anchors` (Anchors)

| Setting                   | Type  | Default | Description                                                                                 |
| ------------------------- | ----- | ------- | ------------------------------------------------------------------------------------------- |
| Tag                       | tag   |         |                                                                                             |
| Count                     | int   | 6       |                                                                                             |
| Density Per Km 2          | float | 0       | Anchors per km² of playable area. > 0 replaces Count.                                       |
| Radius                    | float | 1200    | Anchor radius, cm.                                                                          |
| Min Spacing               | float | 8000    | Between anchors of this node, cm.                                                           |
| Min Distance From Portals | float | 8000    |                                                                                             |
| Min Distance From Entry   | float | 20000   | Extra keep-out around the entry portal, cm.                                                 |
| Entry Key                 | name  | Entry   |                                                                                             |
| Min Distance From PO Is   | float | 3000    | Gap to POI footprints, cm.                                                                  |
| Min Distance From Paths   | float | 1200    | Hard gap from path edges, cm.                                                               |
| Preferred Path Distance   | float | 5000    | Off-road preference: the score grows with path distance up to this, cm (0 = no preference). |
| Boundary Margin           | float | 2000    | Gap from the organic boundary, cm.                                                          |
| Preferred Region Tags     | tags  |         | Score bonus inside regions with one of these tags.                                          |
| Region Preference         | float | 1       |                                                                                             |
| Excluded Region Tags      | tags  |         |                                                                                             |
| Candidates Per Anchor     | int   | 32      | Random candidates scored per anchor.                                                        |

## POI Anchors

Places the anchors declared in the POI rules relative to each POI and links them to it.

**Inputs:** `POIs` (POIs)  
**Outputs:** `POIs` (POIs), `Anchors` (Anchors)

## Player Start / Portal Arrival

Arrival transform next to each portal, plus a group of player starts at the entry.

**Inputs:** `Portals` (Portals), `Domain` (Domain)  
**Outputs:** `Anchors` (Anchors)

| Setting              | Type  | Default | Description                                |
| -------------------- | ----- | ------- | ------------------------------------------ |
| Arrival Distance     | float | 600     | In front of the portal (into the map), cm. |
| Arrival Radius       | float | 300     |                                            |
| Entry Key            | name  | Entry   |                                            |
| Player Start Count   | int   | 4       | Player starts at the entry (co-op party).  |
| Player Start Spacing | float | 250     | cm.                                        |
