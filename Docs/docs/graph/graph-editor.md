---
title: Graph editor
sidebar_position: 1
---

# Graph editor

Double-click a Generation Graph asset (`MFG_`) to open the MapForge graph editor:

![The graph editor with MFG_Example_Forest open](/img/screenshots/graph-editor.png)

It has these panels:

| Panel                | Purpose                                                                                           |
| -------------------- | ------------------------------------------------------------------------------------------------- |
| **Graph**            | The node graph. Pins and links are coloured by [data type](../concepts/layout.md#pin-data-types). |
| **Palette**          | Every node, grouped by category. Drag into the graph, or right-click the canvas to search.        |
| **Details**          | Settings of the selected node (or the graph, when nothing is selected).                           |
| **Variables**        | The graph's variables. See [Variables and subgraphs](variables-and-subgraphs.md).                 |
| **Preview**          | A 3D preview of the graph's output, with its own preview settings.                                |
| **Compiler Results** | Errors and warnings from the last compile. Click one to jump to its node.                         |

## Working with nodes

A small graph, `MFG_Example_Basic`. Each node shows its time and output size from the last run:

![The nodes of MFG_Example_Basic](/img/screenshots/graph-basic.png)

- **Add**: right-click the canvas, or drag from a pin to get only the nodes that accept that type.
- **Link**: drag from an output pin to an input pin of the same type. Inputs marked *multiple links* (for example Layout Output's `Paths`) accept several.
- **Reroute**: double-click a link to add a reroute point.
- **Comment**: select nodes and press `C`.
- **Rename**: `F2` renames a node. Names appear in diagnostics and in the click-to-inspect overlay ("made by Route Paths (Roads)").
- **Long links**: instead of dragging a link across the graph, put a [Save Cached](nodes/utility.md#save-cached) node on the value and read it anywhere with [Use Cached](nodes/utility.md#use-cached). The compiler links them directly, so they cost nothing.
- Copy, paste, duplicate and undo work as in other Unreal graph editors.

## Compile, inspect, iterate

**Compile** checks the graph: pin type mismatches, variable bindings whose type does not fit, unconnected required inputs, too many links on a single-link input, unique node names and cache names, exactly one Layout Output, subgraphs without outputs, and subgraph recursion. Saving compiles too. Diagnostics appear on the nodes and in Compiler Results.

**Select a node** to inspect its output: the preview draws that node's data (its points, regions, paths or mask) together with the node's run time and output size. The graph editor and the preview actors in the open level stay in sync, so you can tune a node and watch the level preview update.

**Generate Preview** on the toolbar regenerates the graph with the current preview settings.

:::tip
A graph that takes long to generate is usually one node. The node timings in the preview status (and in the preview actor's *Node Timings*) show which.
:::

## Editing graphs from Python

The graph is also editable from Python (this is how the example content is built):

```python
graph = unreal.load_asset("/Game/Maps/MFG_MyForest")
graph.add_node(unreal.load_class(None, "/Script/MapForge.MapForgeNode_Bounds"), "Bounds")
graph.add_node(unreal.load_class(None, "/Script/MapForge.MapForgeNode_PoissonPoints"), "Poisson")
graph.add_link("Bounds", "Domain", "Poisson", "Domain")
graph.bind_number("Bounds", "SizeX", "MapSizeX", 50000.0)  # adds the exposed variable MapSizeX
graph.validate()  # compiles and logs the result
```

`bind_number` is for numeric settings. For other types, add the variable first with `add_variable_by_type_name("Biome", "GameplayTag", "")` and bind it with `bind_variable(node, setting, variable)`. Fields of list entries are written as `"Slots[2].Count"`.

`unreal.MapForgeVariableLibrary.set_number_override` and `set_text_override` set overrides for a Map Type or a world node.
