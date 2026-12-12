---
title: Output, subgraphs and utility
sidebar_position: 10
---

<!-- Generated from the node headers by the docs generator; edit the C++ comments, not this table. -->

# Output, subgraphs and utility

The graph's single output, reusable subgraphs, and editing aids that cost nothing at generation time.

Numeric settings can be bound to a graph parameter, so Map Types and world nodes can override them (see [Parameters and subgraphs](../parameters-and-subgraphs.md)). Distances are in centimetres unless stated.

## Layout Output

The graph's single output: collects everything into FMapLayout, sorted by element id. A Domain with cave walls adds its WallSDF mask unless a mask of that name is connected. An optional RoomGraph (Place Room Modules) becomes FMapLayout::Rooms for the Room Kit realizer.

**Inputs:** `Domain` (Domain), `HeightField` (HeightField), `Regions` (Regions, optional), `Masks` (Mask, optional, multiple links), `Paths` (Paths, optional, multiple links), `POIs` (POIs, optional, multiple links), `Portals` (Portals, optional, multiple links), `Anchors` (Anchors, optional, multiple links), `RoomGraph` (RoomGraph, optional)  
**Outputs:** `Layout` (Layout)

## Subgraph

Runs another graph inline. Its pins mirror the Subgraph Input / Subgraph Output nodes of that graph. Inner parameters take the value of a same-named parameter of this graph, else the override list below, else their default. Inner random streams and element ids combine this node's GUID with the inner node GUIDs, so two uses of one subgraph differ.

**Pins:** mirror the Subgraph Input and Subgraph Output nodes of the referenced graph.

| Setting             | Type               | Default | Description                                                                                             |
| ------------------- | ------------------ | ------- | ------------------------------------------------------------------------------------------------------- |
| Graph               | Graph              |         | A graph with Subgraph Output nodes. Recursion (a graph that ends up running itself) is a compile error. |
| Parameter Overrides | array of Parameter |         | Values for inner parameters that this graph does not also declare.                                      |

## Subgraph Input

Data entering a subgraph: becomes an input pin of the Subgraph nodes that run this graph.

**Pins:** one pin of the configured type.

| Setting  | Type     | Default | Description                                                                                                                                                                                                                                                                                                                                                                                                                            |
| -------- | -------- | ------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Pin Name | name     | In      | Name of the pin on the Subgraph node. Unique among the graph's Subgraph Inputs.                                                                                                                                                                                                                                                                                                                                                        |
| Type     | DataType | Points  | Values: **None**; **Domain**: Bounds + organic boundary outline; **Points**: Weighted 2D points with tags; **Regions**: Polygons with tags; **Graph**: Abstract connectivity: nodes (POIs/portals) + edges; **Paths**: Splines with width + type tag; **HeightField**: Chunked heights; **Mask**: Named scalar raster; **POIs**; **Portals**; **Anchors**; **RoomGraph**: Dungeon room-kit placement; **Layout**: The final aggregate. |
| Optional | bool     | false   | The Subgraph node pin may stay unconnected. Every pin this node feeds must then be optional too.                                                                                                                                                                                                                                                                                                                                       |

## Subgraph Output

Data leaving a subgraph: becomes an output pin of the Subgraph nodes that run this graph.

**Pins:** one pin of the configured type.

| Setting  | Type     | Default | Description                                                                                                                                                                                                                                                                                                                                                                                                                            |
| -------- | -------- | ------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Pin Name | name     | Out     | Name of the pin on the Subgraph node. Unique among the graph's Subgraph Outputs.                                                                                                                                                                                                                                                                                                                                                       |
| Type     | DataType | Points  | Values: **None**; **Domain**: Bounds + organic boundary outline; **Points**: Weighted 2D points with tags; **Regions**: Polygons with tags; **Graph**: Abstract connectivity: nodes (POIs/portals) + edges; **Paths**: Splines with width + type tag; **HeightField**: Chunked heights; **Mask**: Named scalar raster; **POIs**; **Portals**; **Anchors**; **RoomGraph**: Dungeon room-kit placement; **Layout**: The final aggregate. |

## Save Cached

Names a value so it can be reused anywhere in the graph without a long link: every Use Cached node with the same cache name outputs whatever is linked into this node (like Save Cached Pose in an Animation Blueprint). Graph-editing aid only: the compiler links the users straight to the source, so it costs nothing at generation.

**Pins:** one pin of the configured type.

| Setting    | Type     | Default | Description                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                            |
| ---------- | -------- | ------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Cache Name | name     | Cache   | Name the Use Cached nodes refer to. Unique among the graph's Save Cached nodes.                                                                                                                                                                                                                                                                                                                                                                                                                                                        |
| Type       | DataType | Points  | Type of the cached value. Set from the pin when the node is created by dragging from an output. Values: **None**; **Domain**: Bounds + organic boundary outline; **Points**: Weighted 2D points with tags; **Regions**: Polygons with tags; **Graph**: Abstract connectivity: nodes (POIs/portals) + edges; **Paths**: Splines with width + type tag; **HeightField**: Chunked heights; **Mask**: Named scalar raster; **POIs**; **Portals**; **Anchors**; **RoomGraph**: Dungeon room-kit placement; **Layout**: The final aggregate. |

## Use Cached

Outputs the value saved by the Save Cached node with the same cache name. Place as many as you like.

**Pins:** one pin of the configured type.

| Setting    | Type | Default | Description                                     |
| ---------- | ---- | ------- | ----------------------------------------------- |
| Cache Name | name |         | Cache name of a Save Cached node in this graph. |

## Reroute

Passes its input through unchanged. Created by the graph editor to route links (double-click a link).

**Pins:** one pin of the configured type.
