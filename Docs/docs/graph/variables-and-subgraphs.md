---
title: Variables and subgraphs
sidebar_position: 2
---

# Variables and subgraphs

## Graph variables

A graph can have **variables**: named, typed values with a default. Node settings can be **bound** to them, so one graph can make small and large maps, sparse and dense forests, or maps with zero to three side exits.

Types: Bool, Int, Float, Vector 2D, Name, Gameplay Tag, Gameplay Tag Container, enums and asset references.

Variables are set before generation starts and keep their value for the whole run. There is no node that sets one.

### Add and bind

1. In the **Variables** panel press **+ Variable** and pick a type.
2. Select it to edit its name, default value, category, tooltip and limits in the **Details** panel.
3. Select a node, open the bind menu next to a setting in **Details**, and pick the variable. Only variables whose type fits are listed.

The bind menu also has:

| Entry                   | Effect                                                                                                       |
| ----------------------- | ------------------------------------------------------------------------------------------------------------ |
| **Promote to Variable** | Adds an exposed variable with the setting's type and value, and binds the setting to it.                     |
| **Show as Pin**         | Adds a value pin to the node. While nothing is linked to the pin, the setting keeps its own value.            |
| **Unbind**              | The setting uses its own value again.                                                                        |

Fields of list entries, such as the *Count* of one portal slot, bind the same way. The binding belongs to the entry, so reordering the list keeps it.

Bindings and overrides refer to the variable itself, not to its name, so renaming a variable breaks nothing. Deleting it gives the bound settings their own values back.

### Compute values

To calculate with variables, drag one from the Variables panel into the graph. This adds a **Get** node. Link it to a setting's value pin directly, or through [value nodes](nodes/utility.md#values) such as Math or Map Range. For example, *MapSize* x 0.1 can drive Poisson Points > *Min Distance*.

Value nodes run when the graph is compiled or its variable values change, never during generation.

### Expose

An **exposed** variable can be overridden from outside the graph. Click the icon at the end of its row in the Variables panel, or use **Exposed** in its details. A variable that is not exposed is private to the graph: an override of it is ignored with a warning.

Values are resolved in this order (later wins):

```mermaid
flowchart LR
    A[Graph default] --> B[Map Type<br/>Variable Overrides] --> C["World node overrides<br/>(and rolled side-area counts)"] --> D[Preview actor<br/>Variable Overrides]
```

Each of these lists the exposed variables of its graph. Tick a variable to override it. Unticked variables follow the level before. The preview actor's overrides apply only to editor previews.

### Side-area counts

World [side-area rules](../worlds/world-asset.md#side-areas) write their rolled count into the variable that the portal slot's count is bound to. Bind the slot's **Count** (on [Place Portals](nodes/topology-and-pois.md#place-portals), or Room Grammar's *Side Exit Count*) to an **exposed** variable, such as `SideExitCount`, and the map places exactly as many side portals as the world rolled.

## Subgraphs

A **Subgraph** node runs another graph inline. Use it to share a piece of logic, such as "roads with junctions and clipping", between several map types.

1. In the reusable graph, add **Subgraph Input** nodes for the data it receives and **Subgraph Output** nodes for what it returns. Each has a pin name and a type. Inputs can be optional.
2. In the using graph, add a **Subgraph** node and set its **Graph**. Its pins mirror the inner Input and Output nodes.

The inner graph's exposed variables are settings of the Subgraph node. Each one uses its own default unless you override it there, or bind it to a variable of the outer graph. Variables with the same name in both graphs are **not** connected automatically.

Determinism: the inner nodes' random streams and element ids combine the Subgraph node's GUID with the inner node GUIDs, so two uses of the same subgraph produce different results.

A graph that ends up running itself is a compile error.

See [Output, subgraphs and utility](nodes/utility.md) for the node settings.
