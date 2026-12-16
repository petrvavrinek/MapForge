---
title: Room kits
sidebar_position: 7
---

# Room kits

A **room-kit dungeon** is assembled from hand-made rooms and corridors. The example is `MFMT_Example_Crypt` (level `MapForge_CryptSandbox`, kit `MFRK_Example_Crypt`).

## Assets

| Asset                                   | Prefix  | Contents                                                                                                                         |
| --------------------------------------- | ------- | -------------------------------------------------------------------------------------------------------------------------------- |
| **Room Module** (`UMapForgeRoomModule`) | `MFRM_` | One room or corridor: role tags, footprint polygon, door sockets, gameplay markers, wall thickness, prefab, weight and max count |
| **Room Kit** (`UMapForgeRoomKit`)       | `MFRK_` | The modules of a dungeon, plus a cap (wall piece) and an optional door frame per socket size                                     |

### Room module

| Property                  | Description                                                                                                                                                                                                                        |
| ------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Tags**                  | What the module can be used as: `MapForge.Room.Chamber`, `Corridor`, `Entry`, `Exit`, `Boss`, `Treasure`, `DeadEnd`...                                                                                                             |
| **Footprint**             | Outer outline including the walls, module space, cm. Placed modules never overlap, but may touch. Sockets lie on its edges.                                                                                                        |
| **Sockets**               | Doorways on the footprint edge: location, yaw (facing out of the room, perpendicular to its edge), size tag (`MapForge.Socket.*`) and clear width. Two sockets connect only when their size tags match; they then face each other. |
| **Markers**               | Gameplay spots (tag, location, yaw, radius, chance, params) that become layout anchors. **Refresh Markers From Prefab** reads them from the prefab's anchor marker components.                                                     |
| **Wall Thickness**        | The walkable floor is the footprint shrunk by this.                                                                                                                                                                                |
| **Prefab**                | Visuals and collision (Blueprint or Packed Level Actor), spawned at the room's transform.                                                                                                                                          |
| **Theme Key**             | Optional: the theme's prefab set for this tag replaces Prefab, to reskin a kit per theme.                                                                                                                                          |
| **Weight**, **Max Count** | Relative pick probability among modules that fit, and the most copies in one dungeon (0 = unlimited).                                                                                                                              |

### Room kit

| Property    | Description                                                                                                                                                                                   |
| ----------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Modules** | The modules to assemble from.                                                                                                                                                                 |
| **Caps**    | Per socket size tag: a **Wall Cap** spawned in every unused socket (X points out of the room; the piece fills the doorway on -X), and an optional **Door** frame spawned once per connection. |

## Editors

**Room Module editor** (double-click a module): a 3D viewport with the prefab and the editable footprint, sockets and markers, the module's details and a live validation list. The toolbar has *Fit Footprint* (to the prefab), *Add Socket*, *Add Marker*, *Markers from Prefab*, *Sockets on Edges* and grid and angle snapping.

![The Room Module editor with MFRM_Crypt_PillaredHall](/img/screenshots/room-module-editor.png)

**Room Kit editor** (double-click a kit): a gallery of the kit's modules (drop Room Modules from the Content Browser to add them, double-click one to open it), a summary of socket sizes and their caps, the live validation list, and a **test assembly** viewport that assembles a dungeon from the kit with its own settings.

![The Room Kit editor with MFRK_Example_Crypt and its test assembly](/img/screenshots/room-kit-editor.png)

The realized crypt in `MapForge_CryptSandbox`, and a close-up of rooms joined by door frames and corridors:

![The realized crypt](/img/screenshots/crypt-overview.png)

![Crypt rooms close up](/img/screenshots/crypt-closeup.png)

## The graph

```text
Room Grammar -> Place Room Modules -> Assign Area Level -> Player Start / Portal Arrival
             -> Require Reachable, Require Count -> Layout Output
```

1. [Room Grammar](../graph/nodes/dungeon.md#room-grammar) builds an **abstract** room graph: a main path from the entry room to the exit room, branches, dead ends, special rooms (boss, treasure) placed by progress along the main path, side exits, and corridors between connected rooms by chance. Every room gets a role tag. Portal slots: the entry room holds `Entry`, the exit room `MainExit`, side exits `Side0`, `Side1`...
2. [Place Room Modules](../graph/nodes/dungeon.md#place-room-modules) fits modules to it. Each room gets a module with its role tag and enough sockets, connected to a free socket of its parent with a matching socket, without footprint overlaps. The search backtracks. If it fails within *Max Steps*, the node returns *Fail* and the graph retries with the next attempt. It outputs the placed room graph, one region per room, portals, anchors (module markers plus anchor rules), a domain whose wall field is negative on the walkable floor, a flat heightfield and a `Walkable` mask.

## The realizer

The [Room Kit realizer](realizers.md#room-kit) spawns each room's prefab, a wall cap in every unused socket, and a door frame per connection, chunk by chunk. It uses the same [cut-away](caves.md#cut-away) as caves: module materials that have the `CutawayRadius` parameter are swapped for dynamic instances that the cut-away drives.
