---
title: Seeds and determinism
sidebar_position: 3
---

# Seeds and determinism

**The same Map Type, variable values and seed always give the same layout**, with the same layout hash, on every machine. Multiplayer depends on this: clients receive only the generation inputs and build each map themselves.

## Where seeds come from

| Context        | Seed                                                                                                                                                     |
| -------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Preview actor  | The actor's **Seed** property (Reroll picks a new one)                                                                                                   |
| World session  | Derived from the **world seed** and the world node's **id**. Renaming a node changes its maps.                                                           |
| Side areas     | Rolled from the world seed when the session starts. The full instance graph is known up front, without generating any layout.                            |
| Inside a graph | Each node's random stream = hash of (seed, node GUID, attempt). Subgraph nodes also mix in the Subgraph node's GUID, so two uses of one subgraph differ. |
| PCG scatter    | Instance seed + chunk index or POI id                                                                                                                    |

## Rules that keep it deterministic

- Nodes take randomness only from `Ctx.GetRandom()`, never from global random state or the clock.
- Outputs are sorted by element id before they leave a node.
- Realizers derive their own randomness from layout data (ids, positions), never from frame timing.

## What changes existing seeds

Anything that changes the compiled graph changes the **graph version** and usually the maps of existing seeds: node settings, links, variable defaults, adding or removing nodes, and assets that nodes reference (for example a room kit's modules). A change to the layout code itself does too.

:::caution
If your game saves world seeds (for example, a persistent campaign), treat graph changes like a save-format change.
:::

## Checking it

- The preview actor shows the **layout hash**. Generating the same seed twice must show the same hash.
- In multiplayer, a client reports its layout hash and collision hash when it is ready. If the hash differs from the server's, the server streams a compressed layout snapshot and the client realizes that instead. `MapForge.Net.ForceSnapshot 1` forces this fallback for testing. See [Multiplayer](../worlds/multiplayer.md).
