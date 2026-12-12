---
title: Sessions
sidebar_position: 2
---

# Sessions

A **session** plays a [world](world-asset.md) in a running game. `UMapForgeSubsystem` (a world subsystem) owns it: the rolled world, the map instances with their slots and lifecycle, the session state, the anchor handlers and portal travel. The session belongs to the server; standalone counts as a server.

## Starting a session

**From a level:** place an `AMapForgeWorldStarter` in a plain level (a floor, lights and a Player Start are enough). At BeginPlay it starts a session and sends every player to the start node.

| Property            | Default | Description                         |
| ------------------- | ------- | ----------------------------------- |
| World Asset         |         | The world to play.                  |
| World Seed          | 1       | The seed the world is rolled with.  |
| Random Seed         | false   | A new world seed every play.        |
| Start On Begin Play | true    | Off: call **Start World** yourself. |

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

Anchor handlers receive their anchor's state in the [anchor context](../extending/anchor-handlers.md), so a cleared camp does not respawn. It is a plain struct, so saving it with your save game is straightforward.

## Useful queries

| Function                                               | Returns                                            |
| ------------------------------------------------------ | -------------------------------------------------- |
| `GetInstance(WorldNode)`                               | The live instance actor, or null                   |
| `GetInstanceInfo(WorldNode)` / `GetAllInstanceInfos()` | Lifecycle, seed, slot, player and traveller counts |
| `GetPlayerInstance(PlayerController)`                  | The node a player is in                            |
| `HasFlag`, `GetElementState`                           | Session state                                      |

`MapForge.Status` in the console logs the whole session.
