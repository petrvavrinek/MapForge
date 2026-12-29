---
title: Travel and portals
sidebar_position: 3
---

# Travel and portals

## Portals

The [Portals realizer](../realization/realizers.md#portals) spawns an `AMapForgePortal` for every portal in the layout, on the server, with the theme's `MapForge.Theme.Portal` mesh (or a placeholder pad). Portals replicate, so clients see the destination and state the server decided.

| State      | Meaning                                                                                              |
| ---------- | ---------------------------------------------------------------------------------------------------- |
| **Open**   | Linked, and every condition is met.                                                                  |
| **Locked** | Linked, but a condition is not met. The locked reason says why (for example "Requires BossCleared"). |
| **Sealed** | No link in the rolled world: leads nowhere.                                                          |

There is no walk-in trigger: the game decides how players use a portal. MapForge binds no input and shows no UI of its own.

### Your own portal

For more than a mesh, create a Blueprint child of `MapForgePortal` and set it as **Portal Class** on the Portals realizer of your Map Type. The +X axis points into the map. The placeholder pad is hidden, and the Blueprint gets:

To make portals look like the place they lead to, add entries to **Portal Class By Destination** on the same realizer: a Map Type and the portal for links to it, for example a hole in the ground for your cave Map Type. Links to other maps use Portal Class.

| Member                        | Use                                                                                                                        |
| ----------------------------- | -------------------------------------------------------------------------------------------------------------------------- |
| Event *On Portal State Changed* | Runs on every machine when the portal appears and when its state changes. Show it as open, locked or sealed.             |
| Event *On Portal Used*        | Runs on every machine when somebody leaves through the portal. Play the effect.                                            |
| *Departure Delay*             | Seconds the player stays visible (frozen, and cannot be hurt) before the screen fades out. The destination already loads. |

Show and hide parts with *Set Hidden in Game*, not *Set Visibility*: MapForge uses the visibility to hide maps nobody is in.

### Hooking up your input and UI

Every player controller in a MapForge session gets a `UMapForgeTravelComponent`. Route your game's interact action to it:

```cpp
if (UMapForgeTravelComponent* Travel = PlayerController->FindComponentByClass<UMapForgeTravelComponent>())
{
    if (Travel->IsReadyCheckPending())
    {
        Travel->AnswerReadyCheck(true);
    }
    else
    {
        Travel->UseNearestPortal(); // Or FindNearestPortalInRange() + UsePortal(Portal).
    }
}
```

| For your UI                                    | API                                                                                                      |
| ---------------------------------------------- | -------------------------------------------------------------------------------------------------------- |
| Which portal the player stands at              | `FindNearestPortalInRange()` (within *Portal Use Radius*, 400 cm), `AMapForgePortal::IsInUseRange(Pawn)` |
| What it leads to, or why it is locked          | `AMapForgePortal::GetPromptText()`, `GetDestinationText()`, `GetPortalState()`, `GetPolicy()`                                    |
| Refused portals, failed travels, cancellations | `OnTravelMessage` (owning client)                                                                        |
| Ready checks                                   | `OnReadyCheckPrompt` (owning client), answer with `AnswerReadyCheck`                                     |

For quick tests, *Show Portal Prompts* in the [settings](../tools/settings.md) shows the prompt text above portals. The demo levels use `AMapForgeExampleGameMode`, whose `AMapForgeExamplePlayerController` binds E and prints the messages on screen: a starting point for your own controller.

## What happens on travel

1. The player uses a portal. The server validates it: link, conditions and range.
2. The pawn is frozen. After the portal's *Departure Delay* (none by default) it is hidden, the screen fades out and the loading screen appears (*Loading Screen Widget*, or a plain "Loading..." screen).
3. The destination instance is generated and realized, or reused if it is already alive. The instance the player left stays visible until the screen is black, then it goes dormant when nobody else is inside. Spring arms with camera lag snap to the player on arrival.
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
