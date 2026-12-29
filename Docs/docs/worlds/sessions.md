---
title: Sessions
sidebar_position: 2
---

# Sessions

A **session** plays a [world](world-asset.md) in a running game. `UMapForgeSubsystem` (a world subsystem) owns it: the rolled world, the map instances with their slots and lifecycle, the session state, the anchor handlers and portal travel. The session belongs to the server; standalone counts as a server.

## Starting a session

**From a level:** place an `AMapForgeWorldStarter` in a plain level (a floor, lights and a Player Start are enough). At BeginPlay it starts a session and sends every player to the start node.

| Property            | Default | Description                                                                                                                    |
| ------------------- | ------- | ------------------------------------------------------------------------------------------------------------------------------ |
| World Asset         |         | The world to play.                                                                                                             |
| World Seed          | 1       | The seed the world is rolled with.                                                                                             |
| Random Seed         | false   | A new world seed every play.                                                                                                   |
| Start On Begin Play | true    | Off: call **Start World** yourself.                                                                                            |
| Resume Slot Name    |         | If this save game slot holds a MapForge session, resume it instead of starting a new world. See [Saving](#saving-and-loading). |

The pawn spawns at the level's Player Start and waits, frozen behind the loading screen, until the start map is realized. Then it moves to the map's player start anchors.

**From code or Blueprint:**

```cpp
UMapForgeSubsystem* MapForge = GetWorld()->GetSubsystem<UMapForgeSubsystem>();
if (MapForge->StartSession(WorldAsset, WorldSeed))
{
    MapForge->SendAllPlayersToStart();
}
```

`EndSession()` unloads every instance and forgets the state.

## Session options

`StartSessionWithOptions(World, Seed, Options)` changes the world for one session without editing the asset. `FMapForgeSessionOptions::Variables` is a list of changes to numeric [graph variables](../graph/variables-and-subgraphs.md), for example a higher area level or more camps:

| Field         | Default | Description                                                                                                             |
| ------------- | ------- | ----------------------------------------------------------------------------------------------------------------------- |
| **Name**      |         | An exposed Bool, Int or Float variable. Maps whose graph has none with this name are left alone.                        |
| **Operation** | Set     | **Set** replaces the value the map would have. **Add** adds to it (graph default, then Map Type override, then node's). |
| **Value**     | 0       | The value for every map, or for the first maps if there is an end value.                                                |
| **End Value** | off     | The value for the maps farthest from the start. The value changes evenly in between.                                    |

The distance is counted in links from the start map. Links with conditions do not count, since they are often shortcuts. A side area has the distance of its parent. Options never change [persistent maps](#going-on-to-the-next-world), and they do not change seeds. They are part of the session save.

A name that no map has is logged as a warning.

`FMapForgeSessionOptions::Complexity` (0 to 1) sets how large the [network rules](world-asset.md#network-rules) of the world make it. Worlds without such rules ignore it.

## Going on to the next world

`StartNextSession(World, Seed, Options, OutReason)` replaces the world **around** the players, with no loading screen. It is for games that return to one place between worlds, such as a town or a camp.

Turn on **Persistent** on the nodes that stay. A persistent node is kept if the next world also has a persistent node with the same id, Map Type and variable overrides. The next world can be the same asset with another seed, or another asset.

| Map                                      | What happens                                                                                          |
| ---------------------------------------- | ----------------------------------------------------------------------------------------------------- |
| Kept                                     | Same seed, session state and explored parts. A loaded instance stays loaded, with everything in it.   |
| Side areas of a kept map                 | As many and of the same kinds as before, since their portals stay. The maps themselves are new.       |
| Everything else, also with a familiar id | Unloaded; state and explored parts are forgotten. The new map starts clean, with a seed from **Seed**. |

The portals of kept maps lead into the new world at once, and `OnNextSessionStarted` fires.

It returns false with a reason, and changes nothing, if:

- a player is in a map that would not be kept, or is travelling,
- a [ready check](travel-and-portals.md) is running,
- the world has validation errors, or no session is running.

## Instances and slots

Each node of the rolled world gets at most one instance, **shared by every player who enters**. Instances live in **slots**: grid positions in the same UE world, far apart (20 km by default). Several maps can be alive at once without level streaming.

| Lifecycle      | Meaning                                                                                                        |
| -------------- | -------------------------------------------------------------------------------------------------------------- |
| **Rolled**     | Seed known, nothing generated.                                                                                 |
| **Generating** | Slot allocated; generation and realization running.                                                            |
| **Active**     | Realized; players inside or travelling in.                                                                     |
| **Dormant**    | Realized, nobody inside. Re-entering is instant. Unloaded after the dormant timeout, or when a slot is needed. |
| **Unloaded**   | Content torn down, slot freed. The session state is kept; re-entering regenerates from the seed.               |

*Max Live Instances* (default 4) limits how many instances are Generating, Active or Dormant at once. When the limit is reached, the least recently used Dormant instance is unloaded. If none is Dormant, travel to a new instance is refused. See [Settings](../tools/settings.md).

## Session state

Generated maps are rebuilt from their seed, so anything players change must be stored separately. Each world node has a **state overlay** (`FMapForgeInstanceState`), kept on the server for the whole session, including while the instance is unloaded:

| Field             | Use                                                                                                                 |
| ----------------- | ------------------------------------------------------------------------------------------------------------------- |
| **Element State** | Per element or anchor id, an instanced struct of your choice: "enemy camp 0x91 cleared", "door opened".             |
| **Flags**         | Node-wide names ("BossCleared", "ShrineVisited") that [link conditions](../extending/link-conditions.md) can check. |
| **Added Things**  | Reserved for things players add (dropped portals, placed objects).                                                  |

```cpp
MapForge->SetElementState(WorldNode, Anchor.Id, FInstancedStruct::Make(FMyCampState{ /*bCleared*/ true }));
MapForge->SetFlag(WorldNode, TEXT("BossCleared"));
```

Anchor handlers receive their anchor's state in the [anchor context](../extending/anchor-handlers.md), so a cleared camp does not respawn. The state is saved with the session, see below.

## Saving and loading

Maps are never saved: they are regenerated from their seeds. A session save holds only what cannot be regenerated:

- the world asset, world seed and [session options](#session-options),
- every node's state overlay (element state, flags, added things), with its Map Type, seed and last layout hash. Persistent maps get their saved seed back, since they can be older than the world around them,
- every player's node, and the pawn's location and yaw relative to the map's instance actor. A player that was travelling resumes at its destination's player starts,
- the [explored parts](minimap.md#saving) of the maps, if the minimap is on.

Saving and loading run on the server. Call them yourself, for example from a menu or a checkpoint:

```cpp
UMapForgeSubsystem* MapForge = GetWorld()->GetSubsystem<UMapForgeSubsystem>();
MapForge->SaveSessionToSlot(TEXT("Run1"));   // UMapForgeSaveGame in a save game slot
MapForge->LoadSessionFromSlot(TEXT("Run1")); // ends the running session and resumes the saved one
```

To keep the session inside your own save game, use the plain struct instead: `ExportSession(FMapForgeSessionSave&)` and `ImportSession(const FMapForgeSessionSave&)`. `OnSessionImported` fires after the state is restored and before any player travels.

**Players** are matched by their unique net id (`GetPlayerSaveKey`). Players whose id has no saved place take the remaining saved places in order. Players that join later are matched by id too. Everyone else goes to the start node. Loading is refused while a player is travelling.

**Content changes.** Element ids come from the graph's node GUIDs, so most graph edits keep them. When content changed since the save:

| Change                                                  | What loading does                                                                                                    |
| ------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------- |
| A world node was removed or renamed                     | Its state is dropped, with a warning. Its players go to the start node.                                              |
| A node uses another Map Type                            | Its state is dropped, with a warning.                                                                                |
| The graph changed (the regenerated layout hash differs) | Element state whose id is no longer in the layout is dropped. Players saved in that map arrive at its player starts. |

**Your state structs** are saved with their struct type inside `FInstancedStruct`. `SaveSessionToSlot` saves every property. If your own save archive filters on `SaveGame` (`ArIsSaveGame`), mark your state struct's fields `SaveGame`.

`MapForge.Save [Slot]` and `MapForge.Load [Slot]` do the same from the console.

Saves made before session options existed load with none.

## Useful queries

| Function                                               | Returns                                            |
| ------------------------------------------------------ | -------------------------------------------------- |
| `GetInstance(WorldNode)`                               | The live instance actor, or null                   |
| `GetInstanceInfo(WorldNode)` / `GetAllInstanceInfos()` | Lifecycle, seed, slot, player and traveller counts |
| `GetPlayerInstance(PlayerController)`                  | The node a player is in                            |
| `HasFlag`, `GetElementState`                           | Session state                                      |

`MapForge.Status` in the console logs the whole session.
