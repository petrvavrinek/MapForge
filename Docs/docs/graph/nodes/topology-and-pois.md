---
title: Topology and POIs
sidebar_position: 3
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Topology and POIs

These nodes decide the map's structure: where the portals are, where points of interest (camps, shrines, ruins) stand, how they connect, and how the area level rises from the entry to the exit.

Settings can be bound to graph variables, so Map Types and world nodes can override them (see [Variables and subgraphs](../variables-and-subgraphs.md)). Distances are in centimetres unless stated.

## Place Portals

Places the map's portal slots on the boundary or inside regions, keeping a minimum distance between portals.

**Inputs:** `Domain` (Domain), `Regions` (Regions)  
**Outputs:** `Portals` (Portals)

| Setting        | Type                | Default | Description                                                                                                                                      |
| -------------- | ------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------ |
| Slots          | array of PortalSlot |         | Placed in order: put the entry first.                                                                                                            |
| Min Spacing    | float               | 20000   | cm.                                                                                                                                              |
| Boundary Inset | float               | 1200    | Boundary placement: distance from the boundary into the map, cm. Region placement: smallest distance to it. In a cave: clearance from the walls. |
| Candidates     | int                 | 32      | Random candidates evaluated per portal.                                                                                                          |

### Portal Slot

One named portal slot of the map (entry, main exit, side exits...).

| Setting           | Type            | Default  | Description                                                                                                                                                                                                                                                                                                                            |
| ----------------- | --------------- | -------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Key               | name            | Entry    | Slot key. With Count > 1 the portals are named Key0, Key1...                                                                                                                                                                                                                                                                           |
| Kind              | tag             |          |                                                                                                                                                                                                                                                                                                                                        |
| Placement         | PortalPlacement | Boundary | Values: **Boundary**: On the organic boundary, moved inward by BoundaryInset; **Region**: Inside a region with one of RegionTags; **Wall**: Caves: against a cave wall inside a region with one of RegionTags (e.g. a chamber), BoundaryInset from the wall, facing away from it. Needs a Domain with walls (Cave Chambers / Tunnels). |
| Count             | int             | 1        | Bind this to an exposed variable for slots that side areas of a World asset use: they write their rolled count to it.                                                                                                                                                                                                                  |
| Region Tags       | tags            |          | Region placement: allowed region tags (empty = any region inside the boundary).                                                                                                                                                                                                                                                        |
| Far From Others   | bool            | true     | Pick the candidate farthest from the portals placed so far (e.g. the main exit opposite the entry).                                                                                                                                                                                                                                    |
| Target Portal Key | name            |          | Written to Link.TargetPortalKey: the portal of the destination map to arrive at.                                                                                                                                                                                                                                                       |

## Place POIs

Places POIs from a rule list: count, footprint, regions, spacing, progression band and content.

**Inputs:** `Domain` (Domain), `Regions` (Regions, optional), `Portals` (Portals, optional)  
**Outputs:** `POIs` (POIs)

| Setting            | Type             | Default | Description                                        |
| ------------------ | ---------------- | ------- | -------------------------------------------------- |
| Rules              | array of POIRule |         |                                                    |
| Entry Key          | name             | Entry   | Portal key of the entry, for the progression band. |
| Candidates Per POI | int              | 200     | Random candidates tried per POI.                   |

### POI Rule

One POI rule of Place POIs.

| Setting                   | Type                    | Default | Description                                                                                                              |
| ------------------------- | ----------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------ |
| Type                      | tag                     |         |                                                                                                                          |
| Count Min                 | int                     | 1       | Fewer than this fails validation. For an exact count bind Count Min and Count Max to the same variable.                  |
| Count Max                 | int                     | 2       |                                                                                                                          |
| Footprint Radius          | float                   | 1500    | Circular footprint radius, cm (flattening + exclusion).                                                                  |
| Allowed Region Tags       | tags                    |         | Needs the Regions input. The POI centre must lie in a region with one of these tags (empty = any).                       |
| Excluded Region Tags      | tags                    |         |                                                                                                                          |
| Min Spacing               | float                   | 6000    | Gap between this POI's footprint and any other POI footprint, cm.                                                        |
| Min Distance From Portals | float                   | 6000    | Gap between the footprint and any portal, cm.                                                                            |
| Boundary Margin           | float                   | 1500    | Gap between the footprint and the organic boundary or a cave wall, cm.                                                   |
| Entry Band Min            | float                   | 0       | Progression band: distance from the entry as a fraction of the farthest boundary point (0 = at the entry, 1 = farthest). |
| Entry Band Max            | float                   | 1       |                                                                                                                          |
| Beside Road               | bool                    | false   | Roads that continue to another POI or portal pass beside this one instead of running through it, and a short branch path leads in. The POI itself does not move. Off = roads run to the POI's centre, so a POI in the middle of a route interrupts it. |
| Road Gap Min              | float                   | 200     | Smallest gap between the footprint and the edge of a passing road, cm. No road comes closer unless there is no other way. |
| Road Gap Max              | float                   | 800     | Largest gap between the footprint and the edge of the passing road where the branch path starts, cm (seeded per POI).    |
| Content Pool              | array of FMapPOIContent |         | Prefabs to pick from (seeded). Empty = resolved by the Theme through ContentTag.                                         |
| Content Tag               | tag                     |         | Theme key used when ContentPool is empty. Empty = Type.                                                                  |
| Anchors                   | array of POIAnchorSpec  |         | Anchors placed relative to each POI by the POI Anchors node (camp centre, boss arena...).                                |

### POI Anchor Spec

An anchor declared by a POI rule, placed relative to each POI of that rule by the POI Anchors node.

| Setting      | Type      | Default | Description                                             |
| ------------ | --------- | ------- | ------------------------------------------------------- |
| Tag          | tag       |         |                                                         |
| Local Offset | vector 2D | (0, 0)  | Offset in the POI's local frame, cm.                    |
| Radius       | float     | -1      | Anchor radius, cm. Negative = the POI footprint radius. |

## Connect

Abstract connectivity over portals + POIs: minimum spanning tree plus K loop edges.

**Inputs:** `Portals` (Portals), `POIs` (POIs, optional)  
**Outputs:** `Graph` (Graph)

| Setting            | Type          | Default | Description                                                                                                                                                                                                   |
| ------------------ | ------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Loop Edges         | int           | 2       | Extra edges that close loops.                                                                                                                                                                                 |
| Max Edge Length    | float         | 40000   | Loop edges longer than this are never added, cm. Longer tree edges produce a warning.                                                                                                                         |
| Loop Min Detour    | float         | 1.6     | A loop edge is only added if the existing route between its ends is at least this many times longer.                                                                                                          |
| Main Route Keys    | array of name |         | Portal keys of the main route, in order. Tree edges on the route between them get MainEdgeType.                                                                                                               |
| Main Edge Type     | tag           |         |                                                                                                                                                                                                               |
| Branch Edge Type   | tag           |         |                                                                                                                                                                                                               |
| Portals End Routes | bool          | false   | Every portal is the end of one route, to its nearest POI, and no route continues through it. For portals inside the map, where they would otherwise become stops on the way. Without POIs this has no effect. |

## Assign Area Level

Area level gradient from the entry to the exit portal, written to regions, POIs and anchors.

**Inputs:** `Portals` (Portals), `Regions` (Regions, optional), `POIs` (POIs, optional), `Anchors` (Anchors, optional)  
**Outputs:** `Regions` (Regions), `POIs` (POIs), `Anchors` (Anchors)

| Setting    | Type | Default  | Description                                                                      |
| ---------- | ---- | -------- | -------------------------------------------------------------------------------- |
| Base Level | int  | 1        | Level at the entry.                                                              |
| Level Span | int  | 2        | Levels added between the entry and the exit.                                     |
| Entry Key  | name | Entry    |                                                                                  |
| Exit Key   | name | MainExit | Without an exit portal the gradient runs to the farthest element from the entry. |
