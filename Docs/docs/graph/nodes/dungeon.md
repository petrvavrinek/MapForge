---
title: Caves and room kits
sidebar_position: 8
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Caves and room kits

Two kinds of enclosed maps. **Caves** carve chambers and tunnels out of solid rock as a signed-distance field (`WallSDF`) that the [Cave Walls](../../realization/realizers.md#cave-walls) realizer extrudes. **Room-kit dungeons** first build an abstract room graph (Room Grammar), then fit hand-made [room modules](../../realization/room-kits.md) to it (Place Room Modules).

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Cave Chambers

Cave chambers: a blob of metaballs around each point (a core ball plus a few lobes), warped by noise and smoothed by a cellular-automaton pass, become open floor; everything else is solid rock. Outputs the Domain with these walls, the WallSDF mask (signed distance to the walls, cm, negative = open) and one region per chamber (its Voronoi cell, so the regions still cover the whole map). Chambers are not connected to each other yet: Tunnels does that.

**Inputs:** `Domain` (Domain), `Points` (Points)  
**Outputs:** `Domain` (Domain), `Regions` (Regions), `WallSDF` (Mask)

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Cell Size | float | 100 | Resolution of the wall SDF, cm. |
| Radius Min | float | 1100 | Radius of a chamber's core ball, cm (rolled per chamber). |
| Radius Max | float | 1900 |  |
| Lobes Min | int | 2 | Extra balls around the core that make the outline lumpy. |
| Lobes Max | int | 4 |  |
| Noise Amount | float | 0.35 | Relative noise on the metaball field (0 = smooth blobs). |
| Noise Wavelength | float | 1600 |  |
| Smoothing Passes | int | 3 | Cellular-automaton passes (majority of the 3 x 3 neighbourhood) that remove jaggies and specks. |
| Edge Margin | float | 1500 | Solid rock kept between the cave and the map edge (bounds or organic boundary), cm. |
| Chamber Tags | tags |  | Tags of the chamber regions. |

## Tunnels

Tunnels: routes every Graph edge (Connect) through the rock with A* (open floor is cheap, rock costs more, noise makes the route wander) and carves it into the wall SDF with a width that varies along the tunnel. Afterwards every pocket of open floor that is still cut off (a chamber no edge passes through) gets a dead-end tunnel to the rest of the cave; pockets smaller than MinPocketArea are filled with rock instead. Outputs the carved Domain, the tunnels as paths and the final WallSDF mask.

**Inputs:** `Domain` (Domain), `Graph` (Graph)  
**Outputs:** `Domain` (Domain), `Paths` (Paths), `WallSDF` (Mask)

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Path Type | tag |  |  |
| Width Min | float | 380 | Full tunnel width, cm (varies between min and max along the tunnel). |
| Width Max | float | 700 |  |
| Width Wavelength | float | 2500 | Length over which the width swings once, cm. |
| Route Cell Size | float | 200 | Routing grid spacing, cm. |
| Rock Cost | float | 5 | Extra routing cost of rock cells relative to open floor (1). Higher = tunnels reuse chambers and other tunnels more. |
| Wander Cost | float | 6 | Noise added to the rock cost (makes tunnels wander). |
| Wander Wavelength | float | 3000 |  |
| Smoothing Passes | int | 3 | Corner-cutting passes on the routed centreline. |
| Edge Margin | float | 1000 | Solid rock kept along the map edge, cm (tunnels never route closer). |
| Connect Pockets | bool | true | Connect cut-off pockets of open floor to the rest of the cave with dead-end tunnels. |
| Min Pocket Area | float | 40 | Pockets smaller than this are filled with rock instead of connected, m². |

## Cave Light Anchors

Light anchors for caves: spots on the open floor a short distance from the walls (torches, glowing crystals), spaced evenly through chambers and tunnels, plus one next to each portal. The Anchor Lights realizer turns them into lights.

**Inputs:** `Domain` (Domain), `Portals` (Portals), `POIs` (POIs)  
**Outputs:** `Anchors` (Anchors)

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Tag | tag |  |  |
| Spacing | float | 1600 | Distance between lights, cm. |
| Wall Distance Min | float | 60 | Lights stand this far from the wall, cm. |
| Wall Distance Max | float | 180 |  |
| Light Radius | float | 1400 | Anchor radius: the light's reach, cm. |
| Light Portals | bool | true | One light next to each portal (Portals input). |
| Min Distance From PO Is | float | 200 | Keeps lights out of POI footprints (POIs input), cm. |
| Max Lights | int | 128 | Safety cap. |

## Room Grammar

Room Grammar: an abstract room graph. A main path from the entry room to the exit room (its length in rooms is rolled), branches leaving it, single dead-end rooms, special rooms (boss, treasure...) by distance along the main path, side exits at branch ends, and corridors inserted between connected rooms by chance. Every room gets a role tag that Place Room Modules matches against module tags. Portal slots: the entry room holds "Entry", the exit room "MainExit" (MainExitCount > 0) and side exits "Side0", "Side1"...

**Inputs:** none  
**Outputs:** `RoomGraph` (RoomGraph)

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Main Path Min | int | 5 | Rooms on the main path, entry and exit included (corridors not counted). |
| Main Path Max | int | 8 |  |
| Branch Count Min | int | 1 | Branches leaving the main path. |
| Branch Count Max | int | 2 |  |
| Branch Length Min | int | 1 | Rooms per branch. |
| Branch Length Max | int | 2 |  |
| Dead End Count Min | int | 1 | Single dead-end rooms hanging off the main path or a branch. |
| Dead End Count Max | int | 2 |  |
| Max Attachments Per Room | int | 2 | Extra rooms (branches, dead ends, side exits) one room may have hanging off it, besides the main path. |
| Corridor Chance | float | 0.5 | Probability of a corridor between two connected rooms. |
| Main Exit Count | int | 1 | 0 = the main path ends in an ordinary room without an exit portal. |
| Side Exit Count | int | 0 | Side exits ("Side0"...) at branch ends (new one-room branches if there are not enough). |
| Special Rooms | array of RoomSpecialRule |  |  |
| Entry Role | tag |  | Role tags. |
| Exit Role | tag |  |  |
| Chamber Role | tag |  |  |
| Corridor Role | tag |  |  |
| Dead End Role | tag |  |  |

### Room Special Rule

A special room (boss, treasure...) Room Grammar places by distance along the main path.

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Role | tag |  | The room's role (MapForge.Room.Boss, Treasure...): Place Room Modules picks a module with this tag. |
| Count | int | 1 |  |
| On Branch | bool | false | Off: replaces a chamber on the main path whose progress (0 = entry, 1 = exit) is in the band. On: the end of a branch leaving the main path within the band (a new one-room branch if no branch fits). |
| Progress Min | float | 0 |  |
| Progress Max | float | 1 |  |

## Place Room Modules

Place Room Modules: realizes the Room Grammar's abstract graph with the modules of a room kit. Each room gets a module that has its role tag and enough door sockets; it connects to a free socket of its parent with a socket of the same size (the doorways meet, facing each other), and footprints may not overlap. The search backtracks within MaxSteps; if it fails the node returns Fail and the graph retries with the next attempt. Outputs: the placed RoomGraph (for the Room Kit realizer), one region per room (its footprint), portals in front of a free socket of each portal room (facing into the room), anchors from the modules' markers and the anchor rules, a Domain whose WallSDF is negative on the rooms' walkable floor (footprints minus walls, plus doorways), the same floor as the Walkable mask, and a flat heightfield at Z = 0.

**Inputs:** `RoomGraph` (RoomGraph)  
**Outputs:** `RoomGraph` (RoomGraph), `Domain` (Domain), `Regions` (Regions), `Portals` (Portals), `Anchors` (Anchors), `HeightField` (HeightField), `Walkable` (Mask)

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Kit | RoomKit |  |  |
| Fallback Role | tag |  | Rooms whose role no module has (with enough sockets) use modules with this tag. |
| Max Steps | int | 4000 | Candidates tried before giving up (the graph then retries). |
| Max Size | float | 30000 | Largest side of the dungeon, cm (0 = unlimited). |
| Margin | float | 2000 | Solid space kept around the rooms inside the map bounds, cm. |
| Cell Size | float | 50 | Resolution of the wall SDF and the walkable mask, cm. |
| Portal Inset | float | 250 | Portals stand this far inside the room from their socket, cm. |
| Portal Kind | tag |  |  |
| Region Tags | tags |  | Added to every room region (besides the room's role and its module's tags). |
| Anchor Rules | array of RoomAnchorRule |  |  |
| Walkable Mask Name | name | Walkable |  |

### Room Anchor Rule

An anchor Place Room Modules adds at the centre of every room that matches (besides the modules' own markers).

| Setting | Type | Default | Description |
| --- | --- | --- | --- |
| Tag | tag |  |  |
| Room Tags | tags |  | Rooms whose role or module has one of these tags (empty = every room). |
| Excluded Room Tags | tags |  |  |
| Chance | float | 1 | Probability per matching room. |
| Radius | float | 300 |  |
| Skip If Module Has Marker | bool | true | Skip rooms whose module already has a marker with this tag. |
