---
title: World asset
sidebar_position: 1
---

# World asset

A **World** (`UMapForgeWorldAsset`, prefix `MFW_`) is a network of maps: authored **nodes** (one map each), **links** between their portal slots, and **side-area rules** that add optional maps per world seed. Create one with **Content Browser > MapForge > World (Map Network)**.

## The world editor

Double-click a world asset to open it. The editor has a **network view** (maps as boxes, portals as pins, links as wires), a **Selection** panel for the selected map or link, and the asset's full details.

![The world editor with MFW_Example_World open](/img/screenshots/world-editor.png)

Selecting a map shows its settings, variable overrides and portal slots:

![The world editor with the Forest map selected](/img/screenshots/world-editor-selection.png)

| Action            | How                                                                                                       |
| ----------------- | --------------------------------------------------------------------------------------------------------- |
| Add a map         | Right-click the canvas > **Add Map**, pick a Map Type. The box lists the portal keys the Map Type places. |
| Link two maps     | Drag from a portal pin to another map's pin (for example `Forest.MainExit` to `Crypt.Entry`).             |
| Edit a link       | Select it: travel policy each way, and conditions.                                                        |
| Add side areas    | Right-click a map > **Add Side-Area Rule**, then edit it in the Selection panel.                          |
| Set the start map | Right-click a map > **Set As Start Map**.                                                                 |
| Preview a map     | Double-click it: generates it in the open level, with the seed the session would use.                     |
| Roll a seed       | Type a **World Seed** or press **Reroll**. **Side Areas** shows the side areas that seed creates.         |

## Nodes

| Field                  | Description                                                                                                         |
| ---------------------- | ------------------------------------------------------------------------------------------------------------------- |
| **Id**                 | Stable id. Instance seeds are derived from it, so renaming a node changes its maps.                                 |
| **Name**               | What players read on portals that lead here. Empty = the id.                                                        |
| **Map Type**           | The map this node generates.                                                                                        |
| **Variable Overrides** | Applied after the Map Type's own overrides (for example an area level or density).                                  |
| **Final Changes**      | Changes to numeric variables, like those of [session options](sessions.md#session-options), but after them.         |
| **Persistent**         | Off by default. The map stays when the session goes on to the [next world](sessions.md#going-on-to-the-next-world). |

## Links

A link connects a portal of one node to a portal of another, **both ways**.

| Field                       | Description                                                                                                                                                     |
| --------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **From Node / From Portal** | For example `Forest` / `MainExit`                                                                                                                               |
| **To Node / To Portal**     | For example `Crypt` / `Entry`                                                                                                                                   |
| **Policy**                  | Who travels when a player uses the portal going From to To. See [Travel policies](travel-and-portals.md#travel-policies).                                       |
| **Return Policy**           | Policy for the way back.                                                                                                                                        |
| **Conditions**              | All must be met to travel From to To; otherwise the portal is **locked**. The way back is never locked. See [Link conditions](../extending/link-conditions.md). |

A portal that the rolled world does not link is **sealed**: it leads nowhere.

## Side areas

A side-area rule says something like "0 to 2 side dungeons from the pool {Cave, Ruin}" on a node.

| Field                     | Default | Description                                                                                                                                                                 |
| ------------------------- | ------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Portal Slot**           | `Side`  | Portal slot key in the parent's layout (a Place Portals or Room Grammar slot). The slot decides where the portals go. Its count must be bound to an exposed graph variable. |
| **Min Count / Max Count** | 0 / 2   | Range of the rolled count.                                                                                                                                                  |
| **Pool**                  |         | Weighted choices: a name (used in the rolled node id), a Map Type and variable overrides.                                                                                   |
| **Arrival Portal**        | `Entry` | Portal of the side area that the link arrives at (and leaves from on the way back).                                                                                         |
| **Policy**                | Solo    | Travel policy.                                                                                                                                                              |

When a session starts, each rule rolls its count from the world seed and writes it to the variable that the slot's count is bound to, so the parent places that many portals (`Side` for one, `Side0`, `Side1`... for more; Room Grammar always numbers them). Each side area is linked from one of those portals, both ways, and gets the id `<Parent>.<Choice><Index>` (for example `Forest.Cave0`).

**Where** the side portals appear is decided by the slot in the parent's graph, not by the rule. Use several slots (for example `Side` in clearings and `SideDeep` near the exit), with one rule each, to put different pools in different places.

## Network rules

With **Network Rules** a world differs in size and shape from session to session: they roll more maps and links from the world seed, in addition to the authored ones. Rolled maps behave like authored ones, with portals, travel, side areas, session options and saving.

**Layered** puts layers of maps between two authored nodes. Every map leads to at least one map of the next layer and is reached from at least one of the layer before, so there are no dead ends:

```text
          Forest1 --- Swamp3
        /         \          \
From ---            \          --- To
        \             \       /
          Ruins2 --- Forest4
```

| Field                         | Default | Description                                                                                                             |
| ----------------------------- | ------- | ----------------------------------------------------------------------------------------------------------------------- |
| **From Node / To Node**       |         | The authored maps at both ends. Do not link their portals to each other: the rules do that.                             |
| **Min Layers / Max Layers**   | 1 / 3   | Layers at [complexity](sessions.md#session-options) 0 and 1. With no layer the two authored maps are linked directly.   |
| **Min Width / Max Width**     | 1 / 2   | Maps side by side, rolled for each layer.                                                                               |
| **Cross Link Chance**         | 0.5     | Chance of a link from one way to the one beside it.                                                                     |
| **Pool**                      |         | Weighted choices: a name, a Map Type and variable overrides. A layer has none twice as long as there are others.        |
| **Side Areas**                |         | Side-area rules for some of the rolled maps.                                                                            |
| **Min / Max Side Area Maps**  | 0 / 0   | How many rolled maps get them at complexity 0 and 1.                                                                    |
| **Special Changes**           |         | Changes to variables that make some of the rolled maps stand out, such as a higher area level and more treasure.        |
| **Min / Max Special Maps**    | 0 / 0   | How many rolled maps get them at complexity 0 and 1.                                                                    |
| **Entry Portal, Exit Portal** |         | `Entry` and `MainExit`: the portals of the first link into and out of a map.                                            |
| **Extra Entry / Exit Slot**   |         | `ExtraEntry` and `ExtraExit`: portal slots for further links. Their counts must be bound to exposed graph variables, like those of side areas. |

Rolled maps have the id `<Choice><Number>` (for example `Swamp3`). The graphs of the pool and of both authored nodes need the two extra slots as soon as a layer can have more than one map. If **From Node** or **To Node** is [persistent](sessions.md#going-on-to-the-next-world) and its number of portals changes, it is not kept: put an ordinary map between it and the rolled ones.

Special maps are always a choice: wherever a way leads to one, another leads to a map that is not special. A world can have fewer of them than asked for when there are not enough such places. To tell players which way is which, change a variable that the [Destination Format](#what-portals-say) shows.

The network view shows the authored nodes only; `Roll` and the log of a session list all maps. For your own rules, make a C++ child of `UMapForgeNetworkRules` and override `AddToNetwork`.

## What portals say

**Destination Format** is the text for the map a portal leads to, for `AMapForgePortal::GetPromptText()` and `GetDestinationText()`. `{Name}` is the name of the map, any other name in braces is a numeric variable of its graph: `{Name}, level {AreaLevel}` becomes "Swamp, level 7". The argument modifiers of Unreal's text formatting work too, so a variable can choose a word: `{Name}, {IsHard}|plural(one=hard,other=normal)`. Unreal ignores a modifier with an empty word. Maps without that variable, and all maps when the format is empty, show their name.

## Validation

The editor shows problems on the canvas:

- **Errors** (red) stop a session from starting: a link to a portal the Map Type does not place, a rule on an unknown slot or on one whose count is not bound to an exposed variable, a pool map without its arrival portal.
- **Warnings** (yellow) do not: unlinked portals, maps that cannot be reached from the start.

With network rules, a few of the smallest and largest networks they roll are checked too.

## Rolling

`Roll(WorldSeed)` (callable from Blueprint and Python) returns the full instance graph for a seed: the authored nodes in asset order, the maps of the network rules, then the side areas sorted by id, each with its seed and overrides, and both directions of every link. It is deterministic and generates no layouts, so the whole world is known as soon as a session starts. `RollWithOptions` does the same with [session options](sessions.md#session-options).
