---
title: The pipeline
sidebar_position: 1
---

# The pipeline

A map goes through two phases: **generation** turns a seed into a layout (plain data), and **realization** turns the layout into actors and components.

```mermaid
flowchart TB
    subgraph Generation["Generation (worker threads)"]
        direction LR
        A[Map Type + variable values + seed] --> B[Compile graph]
        B --> C[Execute nodes]
        C --> D{Validation<br/>passed?}
        D -- "Fail: attempt + 1" --> C
        D -- Success --> E[FMapLayout + layout hash]
    end
    subgraph Realization["Realization"]
        direction LR
        F["Prepare<br/>(worker threads, parallel)"] --> G["One batched<br/>async asset load"]
        G --> H["Apply<br/>(game thread, budgeted)"]
        H --> I["Async work<br/>(collision cooking, navmesh)"]
    end
    E --> F
```

## Generation

The **Generation Graph** (`UMapForgeGraph`) is compiled into an execution order. Each node reads typed data from its input pins and publishes immutable data on its output pins. Pin types are listed in [The layout](layout.md#pin-data-types).

- Nodes run on **worker threads**. They never touch the world, never create UObjects, and draw all randomness from their own random stream.
- Each node's random stream is seeded from the seed, the node's GUID and the attempt number. Inserting a node does not reshuffle the others.
- **Validation nodes** (Require Reachable, Require Count, Assert No Overlap, and Place Room Modules when its search fails) can return *Fail*. The whole graph then runs again with `Attempt + 1`, up to the Map Type's **Max Attempts** (8 by default). An *Error* (bad input, misconfiguration) stops generation without retrying.
- The single **Layout Output** node collects everything into an `FMapLayout`, sorted by element id, and computes a **layout hash** over it.

## Realization

The Map Type's **realizer stack** is duplicated into a transient `AMapForgeInstance` actor, the root of everything realized for that map. Each realizer goes through:

1. **Prepare** on a worker thread, in parallel with the other realizers. It reads the layout, builds buffers, and requests soft-referenced assets.
2. **One batched async load** of every requested asset.
3. **Apply** on the game thread, called every frame until it reports *Done*. It stops when the frame budget is used up (12 ms by default), so realizing a map never hitches the game.
4. **Async work**, such as collision cooking and the navmesh build.
5. **Teardown** when the instance unloads. It destroys everything the realizer created.

Realizers belong to a **stage**: *Terrain* (the ground) or *Full* (everything else). The editor preview can stop after either stage. Realizers marked **cosmetic** (visual only) are skipped on dedicated servers.

## Instances and sessions

In a game, the [session](../worlds/sessions.md) owns the instances. Each world node gets an instance in its own **slot**: a far-apart region of the same UE world (20 km apart by default). Several maps can be alive at once without level streaming. Instances move through *Rolled, Generating, Active, Dormant, Unloaded*. A dormant instance nobody is in is unloaded after a timeout, and its gameplay state is kept so it comes back as the players left it.

In the editor, the [preview actor](../tools/preview-actor.md) spawns an instance directly, using the same code.
