---
title: Parameters and subgraphs
sidebar_position: 2
---

# Parameters and subgraphs

## Graph parameters

A graph **exposes parameters**: named numeric values with a default. Any numeric node setting can be **bound** to a parameter, so one graph can make small and large maps, sparse and dense forests, or maps with zero to three side exits.

1. Open the **Graph Parameters** panel and add a parameter (for example `MapSizeX`, default `50000`).
2. On a node, bind the setting to it (for example Bounds > *Size X*).

Values are resolved in this order (later wins):

```mermaid
flowchart LR
    A[Graph default] --> B[Map Type<br/>Parameter Overrides] --> C["World node overrides<br/>(and rolled side-area counts)"] --> D[Preview actor<br/>Parameter Overrides]
```

The preview actor's overrides apply only to editor previews.

### Side-area counts

World [side-area rules](../worlds/world-asset.md#side-areas) write their rolled count into a parameter of the parent map, such as `SideExitCount`. Bind a portal slot's **Count Parameter** (on [Place Portals](nodes/topology-and-pois.md#place-portals), or Room Grammar's *Side Exit Count*) to the same parameter, so the map places exactly as many side portals as the world rolled.

## Subgraphs

A **Subgraph** node runs another graph inline. Use it to share a piece of logic, such as "roads with junctions and clipping", between several map types.

1. In the reusable graph, add **Subgraph Input** nodes for the data it receives and **Subgraph Output** nodes for what it returns. Each has a pin name and a type. Inputs can be optional.
2. In the using graph, add a **Subgraph** node and set its **Graph**. Its pins mirror the inner Input and Output nodes.

Parameters:
- An inner parameter takes the value of a **same-named parameter of the outer graph** if one exists.
- Otherwise it uses the Subgraph node's **Parameter Overrides**, otherwise its own default.

Determinism: the inner nodes' random streams and element ids combine the Subgraph node's GUID with the inner node GUIDs, so two uses of the same subgraph produce different results.

A graph that ends up running itself is a compile error.

See [Output, subgraphs and utility](nodes/utility.md) for the node settings.
