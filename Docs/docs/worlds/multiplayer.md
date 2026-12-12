---
title: Multiplayer
sidebar_position: 4
---

# Multiplayer

MapForge works with listen servers and dedicated servers. The key idea: **layouts are never replicated**. Clients receive only the inputs (map type, seed, parameter overrides, slot) and generate and realize their own copy of each map, in parallel with the server.

## What runs where

| Work                                                                      | Server / standalone                                             | Client                                |
| ------------------------------------------------------------------------- | --------------------------------------------------------------- | ------------------------------------- |
| Generation (layout)                                                       | Yes                                                             | Yes, its own copy                     |
| Terrain, cliffs, prefabs, scatter, cave walls, room kit                   | Yes                                                             | Yes                                   |
| Cosmetic realizers (Water, Anchor Lights, Path Surface without collision) | Listen server and standalone only; skipped on dedicated servers | Yes                                   |
| Portals                                                                   | Spawned, replicated                                             | Receives them                         |
| NavMesh                                                                   | Yes                                                             | Only with *Build NavMesh On Clients*  |
| Anchors (gameplay spawns)                                                 | Yes                                                             | No: spawned actors replicate as usual |
| Session state                                                             | Yes                                                             | No                                    |

## Travel handshake

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server
    C->>S: ServerUsePortal(portal)
    S->>S: Validate link, conditions, range
    S->>C: ClientBeginTravel(instance inputs)
    Note over C,S: Both generate and realize in parallel
    C->>S: ServerReady(layout hash, collision hash)
    alt hashes match
        S->>C: ClientEndTravel(arrival transform)
    else mismatch
        S-->>C: Compressed layout snapshot (throttled chunks)
        C->>C: Realize the snapshot
        S->>C: ClientEndTravel(arrival transform)
    end
```

- The server resends `ClientBeginTravel` until the client acknowledges it, because a client that just joined may miss the first one.
- **Hash mismatch fallback:** if the client's layout hash differs from the server's (for example a build mismatch or a floating-point difference between platforms), the server streams a compressed snapshot of its layout in reliable chunks (*Snapshot Chunk Bytes* 16 KB, at most *Snapshot Chunks In Flight* 4 unacknowledged), and the client realizes that. `MapForge.Net.ForceSnapshot 1` always takes this path, for testing.
- Meanwhile the frozen pawn waits at the arrival point, so the client never falls through missing collision.

## Pawns without replicated movement

Some pawns (for example `DefaultPawn` with floating movement) do not replicate their movement to the server. Their owning client sends its position with `ServerSyncPawnLocation`, so the server's copy follows it for portal range checks and arrival.

## Client copies

Clients keep a local copy of every instance they enter. Copies of instances the local player left are destroyed after *Client Copy Timeout Seconds* (60), and when there are more than *Max Live Instances*.

## Testing

- PIE with *Number of Players* 2 or more and *Play As Listen Server* or *Play As Client*.
- The travel example (`MapForge_TravelDemo`) has one portal per policy.
- `MapForge.Profile.Examples` measures generate-to-realized time for listen, client and dedicated stacks. See [Testing and profiling](../tools/testing-and-profiling.md).
