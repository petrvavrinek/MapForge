---
title: Paths
sidebar_position: 4
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Paths

Paths are polylines with a width and a type tag: roads and trails routed between POIs and portals, rivers that run downhill, and lakes. Path types drive carving, terrain paint, edge pieces and scatter exclusion.

Settings can be bound to graph variables, so Map Types and world nodes can override them (see [Variables and subgraphs](../variables-and-subgraphs.md)). Distances are in centimetres unless stated.

## Route Paths

Routes every Graph edge with A* over a cost field (slope, cost masks, region costs, boundary). Wider path types route first; later routes reuse their cells, and the shared stretches are emitted only once. Routes pass beside POIs whose rule has [Beside Road](topology-and-pois.md#poi-rule) set, with a short branch path leading in.

**Inputs:** `Graph` (Graph), `Domain` (Domain), `HeightField` (HeightField), `Regions` (Regions, optional), `CostMasks` (Mask, optional)  
**Outputs:** `Paths` (Paths), `CostMask` (Mask)

| Setting          | Type                | Default | Description                                                                                                     |
| ---------------- | ------------------- | ------- | --------------------------------------------------------------------------------------------------------------- |
| Cell Size        | float               | 400     | Routing grid spacing, cm.                                                                                       |
| Base Cost        | float               | 4       | Cost of a flat, unremarkable cell.                                                                              |
| Slope Weight     | float               | 40      | Cost added per unit slope (rise / run). Needs the HeightField input.                                            |
| Max Slope        | float               | 0.9     | Cells steeper than this (rise / run) are impassable.                                                            |
| Boundary Margin  | float               | 2000    | Cells closer than this to the organic boundary cost BoundaryCost extra, cm. Outside the boundary is impassable. |
| Boundary Cost    | float               | 12      |                                                                                                                 |
| Region Costs     | array of RegionCost |         |                                                                                                                 |
| Mask Costs       | array of MaskCost   |         |                                                                                                                 |
| Portal Clearance | float               | 0       | Routes that do not end at a portal keep this distance from it unless there is no other way, cm (0 = off).       |
| Reuse Factor     | float               | 0.3     | Cells used by an earlier route cost this fraction (min 1): routes merge into shared segments.                   |
| Share Segments   | bool                | true    | Emit stretches already covered by an earlier route only once.                                                   |
| Widths           | array of PathWidth  |         |                                                                                                                 |
| Default Width    | float               | 400     | Width of edge types missing from Widths, cm.                                                                    |

### Region Cost

Extra routing cost inside regions with a tag.

| Setting    | Type  | Default | Description                                          |
| ---------- | ----- | ------- | ---------------------------------------------------- |
| Tag        | tag   |         |                                                      |
| Cost       | float | 4       | Added to the cell cost (a flat cell costs BaseCost). |
| Impassable | bool  | false   |                                                      |

### Mask Cost

Routing cost from a mask connected to CostMasks.

| Setting     | Type  | Default | Description                                                      |
| ----------- | ----- | ------- | ---------------------------------------------------------------- |
| Mask Name   | name  |         |                                                                  |
| Weight      | float | 10      | Cost added per unit of mask value.                               |
| Block Above | float | 2       | Cells with a mask value above this are impassable (> 1 = never). |

### Path Width

Width of a path type.

| Setting | Type  | Default | Description     |
| ------- | ----- | ------- | --------------- |
| Type    | tag   |         |                 |
| Width   | float | 500     | Full width, cm. |

## River

Rivers that follow the downhill gradient with meander noise and momentum, avoiding POIs and portals. A river ends where it leaves the boundary, or in a lake where it would have to climb or run back into its own course. Emits a bridge anchor wherever it crosses a road.

**Inputs:** `Domain` (Domain), `HeightField` (HeightField), `Roads` (Paths, optional, multiple links), `POIs` (POIs, optional), `Portals` (Portals, optional)  
**Outputs:** `Rivers` (Paths), `Bridges` (Anchors)

| Setting            | Type        | Default | Description                                                                                                                     |
| ------------------ | ----------- | ------- | ------------------------------------------------------------------------------------------------------------------------------- |
| Count              | int         | 1       |                                                                                                                                 |
| Source             | RiverSource | MapEdge | Values: **MapEdge**: Enters at a random boundary point and heads inland; **HighGround**: Starts at a high point inside the map. |
| Width              | float       | 800     | Width at the source, cm.                                                                                                        |
| Width Growth       | float       | 600     | Width added by the end of the river, cm.                                                                                        |
| Step Length        | float       | 400     |                                                                                                                                 |
| Momentum           | float       | 0.85    | How strongly the river keeps its heading (0..1).                                                                                |
| Downhill Weight    | float       | 0.5     | Pull towards the downhill direction.                                                                                            |
| Meander Strength   | float       | 0.45    |                                                                                                                                 |
| Meander Wavelength | float       | 9000    | cm.                                                                                                                             |
| Max Climb          | float       | 600     | Ends in a lake once the river would climb more than this above the lowest ground it passed, cm.                                 |
| Lake Radius        | float       | 3000    |                                                                                                                                 |
| Min Length         | float       | 30000   | Rivers shorter than this are rerolled (up to 8 sources), cm.                                                                    |
| Avoid Margin       | float       | 2500    | Clearance kept from POI footprints and portals, cm.                                                                             |
| Bridged Path Types | tags        |         | Path types in the Roads input that get bridges (empty = all).                                                                   |

## Smooth Paths

Chaikin corner cutting. Endpoints of open paths stay fixed (junctions keep connecting).

**Inputs:** `Paths` (Paths)  
**Outputs:** `Paths` (Paths)

| Setting    | Type | Default | Description                          |
| ---------- | ---- | ------- | ------------------------------------ |
| Iterations | int  | 2       |                                      |
| Types      | tags |         | Only these path types (empty = all). |

## Simplify Paths

Douglas-Peucker simplification. Endpoints stay fixed.

**Inputs:** `Paths` (Paths)  
**Outputs:** `Paths` (Paths)

| Setting   | Type  | Default | Description                          |
| --------- | ----- | ------- | ------------------------------------ |
| Tolerance | float | 150     | Max deviation, cm.                   |
| Types     | tags  |         | Only these path types (empty = all). |

## Path Junctions

Turns roads that end near another road into proper junctions, and roads that cross into crossroads. Run it after Simplify / Smooth Paths: they move each road on its own, so a branch no longer ends exactly on the road it joins. A branch end within SnapDistance of another road is bent onto it (over BlendLength) and a shared vertex is added to both; crossing roads get a shared vertex at the crossing. Every meeting point becomes a Junction anchor.

**Inputs:** `Paths` (Paths)  
**Outputs:** `Paths` (Paths), `Junctions` (Anchors)

| Setting         | Type  | Default | Description                                                              |
| --------------- | ----- | ------- | ------------------------------------------------------------------------ |
| Types           | tags  |         | Path types that join each other (others pass through unchanged).         |
| Snap Distance   | float | 1200    | A path end this close to another path joins it, cm.                      |
| Blend Length    | float | 2000    | The last stretch of a joining path bends gradually over this length, cm. |
| Split Crossings | bool  | true    | Also add junctions where two paths cross.                                |
| Merge Distance  | float | 600     | Meeting points closer than this become one junction, cm.                 |
| Radius Scale    | float | 1       | Junction anchor radius = widest meeting path width * this.               |
| Junction Tag    | tag   |         |                                                                          |

## Clip Paths To POIs

Roads are routed to POI centres; this stops them just inside each POI's footprint instead, so they lead up to a camp or shrine rather than running through it. Only path ends inside a footprint are cut.

**Inputs:** `Paths` (Paths), `POIs` (POIs, optional)  
**Outputs:** `Paths` (Paths)

| Setting            | Type  | Default | Description                                                            |
| ------------------ | ----- | ------- | ---------------------------------------------------------------------- |
| Types              | tags  |         | Path types to clip (others pass through unchanged).                    |
| End Inset          | float | 200     | How far past the footprint edge a path still reaches into the POI, cm. |
| Excluded POI Types | tags  |         | POIs with one of these tags keep paths running to their centre.        |

## Align Portals To Paths

Turns portals to face along the path that reaches them, so a road runs straight into a portal instead of meeting it at an angle. Portals without a path keep the direction they were placed with. If several paths reach a portal, the widest wins; between equal ones, the direction closest to the one the portal was placed with. Run it after the last node that moves paths, and connect its output to the nodes that read a portal's direction (Player Start / Portal Arrival, Layout Output).

**Inputs:** `Portals` (Portals), `Paths` (Paths, optional, multi)  
**Outputs:** `Portals` (Portals)

| Setting        | Type  | Default | Description                                                                                                    |
| -------------- | ----- | ------- | -------------------------------------------------------------------------------------------------------------- |
| Types          | tags  |         | Path types that turn a portal (empty = all).                                                                   |
| Max Distance   | float | 300     | A path reaches a portal if it comes this close to the portal's position, cm.                                   |
| Look Ahead     | float | 600     | The portal faces the point this far along the path, cm. Larger values ignore small bends right at the portal. |
| Excluded Kinds | tags  |         | Portals of these kinds keep the direction they were placed with.                                               |
