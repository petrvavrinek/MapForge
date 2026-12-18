---
title: Settings
sidebar_position: 4
---

# Settings

**Project Settings > Plugins > MapForge** (`UMapForgeSettings`, saved to `DefaultGame.ini`) controls runtime sessions, slots and travel.

## Instances

| Setting                     | Default              | Description                                                                                                                                                                             |
| --------------------------- | -------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Slot Spacing                | 2,000,000 cm (20 km) | Distance between instance slots. The content of one instance must stay inside half of it.                                                                                               |
| Slot Grid Width             | 4                    | Slots per grid row.                                                                                                                                                                     |
| Max Live Instances          | 4                    | Most instances alive at once (Generating, Active or Dormant). When full, the least recently used Dormant instance is unloaded; if none is Dormant, travel to a new instance is refused. |
| Dormant Timeout Seconds     | 60                   | How long an instance nobody is in stays loaded. Re-entering a Dormant instance is instant.                                                                                              |
| Realize Budget Milliseconds | 12                   | Game-thread milliseconds per frame for realizing instances at runtime.                                                                                                                  |

## Travel

| Setting                     | Default | Description                                                                                                                                    |
| --------------------------- | ------- | ---------------------------------------------------------------------------------------------------------------------------------------------- |
| Loading Screen Widget       |         | Shown while travelling. Empty = a plain black screen with "Loading...". Any UMG widget class works.                                            |
| Fade Seconds                | 0.35    | Fade to and from black.                                                                                                                        |
| Travel Timeout Seconds      | 30      | A travel whose destination is not ready by then is cancelled; the player stays where they were.                                                |
| Portal Use Radius           | 400 cm  | How close a pawn must be to use a portal.                                                                                                      |
| Show Portal Prompts         | false   | Portals show their state (destination, locked reason, sealed) as world text to local players in range. Off when the game shows its own prompt. |
| Ready Check Timeout Seconds | 30      | Time players have to answer a ready check.                                                                                                     |
| Prewarm Radius              | 3000 cm | A local player this close to a portal starts loading the destination's theme assets. 0 = off.                                                  |

## Networking

| Setting                     | Default | Description                                                                                                                                                   |
| --------------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Snapshot Chunk Bytes        | 16384   | Layout snapshots (hash mismatch fallback) are sent in reliable chunks of this size...                                                                         |
| Snapshot Chunks In Flight   | 4       | ...with at most this many chunks not yet acknowledged, so the reliable buffer never overflows.                                                                |
| Client Copy Timeout Seconds | 60      | Client copies of instances the local player left are destroyed after this long (and when over *Max Live Instances*).                                          |
| Build NavMesh On Clients    | false   | The NavMesh realizer also builds navigation on clients (for example for click-to-move). Clients also need *Navigation System > Allow Client Side Navigation*. |

## Minimap

*Enable Minimap* and the settings of its textures: see [Minimap data](../worlds/minimap.md#settings).

```ini
; DefaultGame.ini
[/Script/MapForge.MapForgeSettings]
MaxLiveInstances=6
DormantTimeoutSeconds=120.0
bShowPortalPrompts=True
```
