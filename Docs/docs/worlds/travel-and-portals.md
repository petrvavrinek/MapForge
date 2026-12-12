---
title: Travel and portals
sidebar_position: 3
---

# Travel and portals

## Portals

The [Portals realizer](../realization/realizers.md#portals) spawns an `AMapForgePortal` for every portal in the layout, on the server, with the theme's `MapForge.Theme.Portal` mesh (or a placeholder pad). Portals replicate, so clients see the destination and state the server decided.

| State      | Meaning                                                                                        |
| ---------- | ---------------------------------------------------------------------------------------------- |
| **Open**   | Linked, and every condition is met.                                                            |
| **Locked** | Linked, but a condition is not met. The prompt shows why (for example "Requires BossCleared"). |
| **Sealed** | No link in the rolled world: leads nowhere.                                                    |

Players use a portal with the **interact key**; there is no walk-in trigger. Local players in range (*Portal Use Radius*, 400 cm) see a prompt.

### Hooking up your interact input

Every player controller in a MapForge session gets a `UMapForgeTravelComponent`. Route your game's interact action to it:

```cpp
if (UMapForgeTravelComponent* Travel = PlayerController->FindComponentByClass<UMapForgeTravelComponent>())
{
    Travel->UseNearestPortal();
}
```

If your game does not, set *Fallback Interact Key* in the [settings](../tools/settings.md) and MapForge binds it on local player controllers.

## What happens on travel

1. The player uses a portal. The server validates it: link, conditions and range.
2. The pawn is frozen and hidden. The screen fades out and the loading screen appears (*Loading Screen Widget*, or a plain "Loading..." screen).
3. The destination instance is generated and realized, or reused if it is already alive. The instance the player left stays alive until it goes dormant.
4. The pawn is teleported to the destination's arrival anchor for that portal, and the screen fades in.

If the destination is not ready within *Travel Timeout Seconds* (30), the travel is cancelled and the player stays where they were.

**Pre-warming:** a local player within *Prewarm Radius* (30 m) of a portal starts loading the destination Map Type's theme assets, so realization after the travel does not wait for them.

## Travel policies

| Policy          | Who travels                                                                            |
| --------------- | -------------------------------------------------------------------------------------- |
| **Solo**        | Only the player who used the portal. The party may split across maps.                  |
| **Ready Check** | Every party member confirms, then the whole party travels. For example boss entrances. |
| **Pull Party**  | The whole party travels at once, without a vote.                                       |

In single player, Ready Check and Pull Party behave like Solo. Answer a ready check with `UMapForgeTravelComponent::AnswerReadyCheck(bool)` from your UI, or with `MapForge.Ready 1` in the console. It times out after *Ready Check Timeout Seconds* (30).

## Debug commands

| Command                                       | Effect                                                     |
| --------------------------------------------- | ---------------------------------------------------------- |
| `MapForge.Travel <WorldNode> [ArrivalPortal]` | Sends the first player to a node                           |
| `MapForge.UsePortal`                          | The first player uses the nearest portal in range          |
| `MapForge.GoToPortal <PortalKey> [use]`       | Moves the local pawn onto a portal, and optionally uses it |
| `MapForge.SetFlag <WorldNode> <Flag> [0\|1]`  | Sets a session flag, for example to unlock a link          |
| `MapForge.Ready [1\|0]`                       | Answers the running ready check                            |
