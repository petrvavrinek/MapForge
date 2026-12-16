---
title: Caves
sidebar_position: 6
---

# Caves

A cave map is solid rock with chambers and tunnels carved out of it. The example is `MFMT_Example_Cave` (level `MapForge_CaveSandbox`).

![A cave chamber seen from above, with the rock cap cut away](/img/screenshots/cave-chamber.png)

![Cave chambers joined by tunnels](/img/screenshots/cave-overview.png)

![Close-up of a chamber wall with a light anchor and floor scatter](/img/screenshots/cave-closeup.png)

## The graph

```text
Bounds -> Poisson Points -> Select N -> Cave Chambers -> Place Portals (Wall placement)
       -> Place POIs -> Assign Area Level -> Connect -> Tunnels
       -> Noise Height -> Flatten Footprints
       -> POI Anchors, Scatter Anchors, Cave Light Anchors, Player Start / Portal Arrival
       -> Exclusion Mask -> Require Reachable, Require Count -> Layout Output
```

- [Cave Chambers](../graph/nodes/dungeon.md#cave-chambers) turns each point into a lumpy blob of open floor and outputs the walls as a signed-distance field, `WallSDF` (cm, negative = open, positive = rock), plus one region per chamber.
- [Place Portals](../graph/nodes/topology-and-pois.md#place-portals) with **Wall** placement puts portals against a chamber wall, facing into the cave.
- [Tunnels](../graph/nodes/dungeon.md#tunnels) routes every edge of the Connect graph through the rock with A* and carves it into the SDF with a varying width. Cut-off pockets get dead-end tunnels or are filled in.
- [Cave Light Anchors](../graph/nodes/dungeon.md#cave-light-anchors) spaces light anchors along the walls of chambers and tunnels, plus one at each portal.

## The realizers

| Realizer                                    | Role                                                                                                                                                                     |
| ------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Terrain                                     | The cave floor. Its *Wall Mask Name* (`WallSDF`) paints rock weight on the floor next to the walls.                                                                      |
| [Cave Walls](realizers.md#cave-walls)       | Extrudes the SDF contour into rock walls with noisy height, rough faces and a flared base, plus top caps. Walls have collision, so they block pawns and cut the navmesh. |
| PCG Scatter                                 | `PCG_MapForge_CaveScatter`: stalagmites along the walls, debris on the floor.                                                                                            |
| [Anchor Lights](realizers.md#anchor-lights) | A point light (and optionally a theme mesh, such as a torch) at every light anchor. Cosmetic, so built on every machine.                                                 |

**Ceiling.** Cave Walls can add a ceiling: *None* (open to the sky), *Shadow Only* (an invisible slab that keeps the sun out, so only local lights light the cave) or *Visible*.

## Cut-away

A top-down or steep game camera often looks through walls. With **Cutaway** on (the default), the Cave Walls realizer adds a `UMapForgeCutawayComponent` on machines with a local player. Every frame, while the local pawn is inside the instance, it traces from the camera to the pawn against the wall chunks. Only when a wall hides the pawn does a cut fade in: a small circle around the pawn (moved a little towards the camera), in which everything above the pawn's feet plus *Cutaway Height* is hidden.

The cut works through material parameters. A wall material needs:

| Parameter         | Type                              |
| ----------------- | --------------------------------- |
| `CutawayCenter`   | Vector, world space               |
| `CutawayRadius`   | Scalar                            |
| `CutawayHeight`   | Scalar (world Z of the cut plane) |
| `CutawaySoftness` | Scalar                            |

`M_MapForge_CaveWall` implements them; copy its logic or instance it. A wall material without these parameters is simply not cut. The [Room Kit](room-kits.md) realizer uses the same cut-away for room modules. The [PCG Scatter](realizers.md#pcg-scatter) realizer uses it for scattered meshes (trees) whose material has the parameters.

The component also works on its own: add a **MapForge Cutaway** component to any actor (e.g. a tree Blueprint placed by hand) and tick **Collect Owner**. On BeginPlay it takes the owner's primitives whose materials have the parameters, traces those with collision, and limits itself to the owner's bounds grown by its height and the cut radius. Code can add primitives with `AddPrimitive`.
