---
title: Link conditions
sidebar_position: 4
---

# Link conditions

A [world link](../worlds/world-asset.md#links) can carry **conditions**. All of them must be met to travel along the link; otherwise the portal is **locked** and shows why. The way back is never locked.

## Built-in conditions

| Condition            | Met when                                                                                                                                                                                                           |
| -------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| **Instance Flag**    | A flag is set in the session state of a world node (for example "BossCleared", set by a handler or `MapForge.SetFlag`). *World Node* None = the node the portal is in.                                             |
| **Has Gameplay Tag** | The instigator's pawn has a gameplay tag (through `IGameplayTagAssetInterface`), or any party member's pawn with *Any Party Member*. Without an instigator (when refreshing the displayed state) it counts as met. |

Both have an optional **Description** shown on the locked portal. Empty = "Requires &lt;Flag&gt;".

## Writing your own

Derive a `USTRUCT` from `FMapForgeLinkCondition` in any module. It then appears in the link's condition list.

```cpp
USTRUCT(BlueprintType, meta = (DisplayName = "Min Player Count"))
struct FMyCondition_MinPlayers : public FMapForgeLinkCondition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Condition")
	int32 MinPlayers = 2;

	virtual bool IsMet(const FMapForgeConditionContext& Context) const override
	{
		return Context.Players.Num() >= MinPlayers; // every player of the session
	}

	virtual FString Describe() const override
	{
		return FString::Printf(TEXT("Requires %d players"), MinPlayers);
	}
};
```

| Context field | Contents                                                                         |
| ------------- | -------------------------------------------------------------------------------- |
| `Subsystem`   | The MapForge subsystem (session state, flags)                                    |
| `FromNode`    | The node the portal is in                                                        |
| `Instigator`  | The player using the portal; null when the locked state is refreshed for display |
| `Players`     | Every player of the session (for party-wide checks)                              |

Conditions are evaluated on the server when a player uses a portal, and when the portal refreshes its displayed state.
