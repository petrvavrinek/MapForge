---
title: Prefabs and anchor markers
sidebar_position: 5
---

# Prefabs and anchor markers

POIs (camps, shrines, ruins) get **hand-made content**: a prefab placed on the flattened POI pad by the [Prefabs realizer](realizers.md#prefabs).

## Prefab kinds

| Kind                         | Set as                    | Notes                                                                                      |
| ---------------------------- | ------------------------- | ------------------------------------------------------------------------------------------ |
| Blueprint actor              | Prefab Actor (soft class) | Spawned in one step.                                                                       |
| Packed Level Actor Blueprint | Prefab Actor (soft class) | Spawned in one step. Good for many static meshes.                                          |
| Level                        | Prefab Level (soft world) | Streamed in as a runtime Level Instance. For large POIs. Static and cosmetic content only. |

Where the prefab comes from:
1. The POI's own content, set in the [Place POIs](../graph/nodes/topology-and-pois.md#place-pois) rule's **Content Pool** (picked by seed).
2. Otherwise the [theme's](themes.md) prefab set for the rule's **Content Tag** (by default the POI type, such as `MapForge.POI.Camp`).

A theme prefab variant can also name a **PCG graph** that dresses the clearing around the POI. See [PCG scatter](pcg-scatter.md).

## Anchor markers: gameplay inside prefabs

Prefabs never contain gameplay actors such as enemies, chests or NPCs. Instead, they mark where gameplay goes with a **MapForge Anchor Marker** component (or an `AMapForgeAnchorMarkerActor` in a prefab level).

| Marker setting | Description                                                                                                                |
| -------------- | -------------------------------------------------------------------------------------------------------------------------- |
| Tag            | Anchor tag, for example `MapForge.Anchor.EnemyCamp`. Picks the [anchor handler](../extending/anchor-handlers.md).          |
| Radius         | Anchor radius, cm (for example the area an enemy camp spreads over).                                                       |
| Marker Name    | The anchor id is derived from the POI id and this name, so it must be unique inside one prefab. None = the component name. |
| Params         | Handler-specific data (an instanced struct) copied into the anchor.                                                        |

The Prefabs realizer turns every marker into an anchor, with an id derived from the POI id and the marker name, so it is the same on every machine. The [Anchors realizer](realizers.md#anchors) then sends prefab anchors and layout anchors through the same server-side handlers. The marker's transform, including yaw, becomes the anchor transform.

```mermaid
flowchart LR
    L["Layout anchors<br/>(Scatter Anchors, POI Anchors,<br/>Player Start, Cave Light Anchors...)"] --> A
    P["Prefab anchor markers<br/>(Prefabs realizer)"] --> A
    R["Room module markers<br/>(Place Room Modules)"] --> L
    A["Anchors realizer<br/>(server, last)"] --> H["Your anchor handlers<br/>spawn enemies, chests..."]
```

## Anchors without prefabs

POI rules can also declare anchors directly (**Anchors** on the rule, placed by the [POI Anchors](../graph/nodes/anchors.md#poi-anchors) node), relative to each POI: a camp centre, a boss arena. Use this when the POI has no prefab, or when you want the anchor to show in layout-only previews.
