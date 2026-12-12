---
title: Anchor handlers
sidebar_position: 3
---

# Anchor handlers

MapForge places **anchors**; your game decides what spawns there. An anchor handler is any object implementing the `MapForgeAnchorHandler` interface (C++ or Blueprint). The [Anchors realizer](../realization/realizers.md#anchors) calls it for every anchor whose tag matches.

Handlers run **only on the server (or standalone), only in game worlds** (not in editor previews), and **after the rest of the instance is realized**, so the terrain, collision and navmesh exist. Spawned actors replicate like any other actor.

## Registering handlers

**Per Map Type (data):** create an **Anchor Handler Set** asset (`MFH_`), add entries (tag, handler object configured inline), and set it as the Map Type's *Anchor Handlers*. A tag also matches its child tags, and the most specific entry wins.

**In code (global):**

```cpp
UMapForgeSubsystem* MapForge = World->GetSubsystem<UMapForgeSubsystem>();
MapForge->RegisterAnchorHandler(MapForgeTags::Anchor_EnemyCamp, MyCampHandler);
```

Handler sets on the Map Type take precedence over handlers registered in code.

## Implementing a handler

```cpp
UCLASS(EditInlineNew, DefaultToInstanced, meta = (DisplayName = "Enemy Camp Handler"))
class UMyCampHandler : public UObject, public IMapForgeAnchorHandler
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Camp")
	TSubclassOf<AActor> EnemyClass;

	UPROPERTY(EditAnywhere, Category = "Camp")
	int32 BaseCount = 3;

	virtual void SpawnForAnchor_Implementation(const FMapForgeAnchorContext& Context, TArray<AActor*>& OutSpawned) override
	{
		// Session state survives unloads: a cleared camp stays cleared.
		if (const FMyCampState* State = Context.State.GetPtr<FMyCampState>(); State && State->bCleared)
		{
			return;
		}

		const int32 Count = BaseCount + Context.Anchor.AreaLevel;
		UWorld* World = Context.Instance->GetWorld();
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector Offset = FVector(FMath::RandPointInCircle(Context.Anchor.Radius), 0.0);
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
			if (AActor* Enemy = World->SpawnActor<AActor>(EnemyClass, Context.WorldTransform.GetLocation() + Offset, FRotator::ZeroRotator, Params))
			{
				OutSpawned.Add(Enemy);
			}
		}
	}

	virtual void TeardownForAnchor_Implementation(const FMapForgeAnchorContext& Context, const TArray<AActor*>& Spawned) override
	{
		// Optional: save progress. Actors still alive are destroyed after this returns.
	}
};
```

When the camp is cleared, write its state so it does not respawn after the instance is unloaded and regenerated:

```cpp
MapForge->SetElementState(Context.WorldNode, Context.Anchor.Id, FInstancedStruct::Make(FMyCampState{ true }));
```

:::tip
For gameplay randomness that must not change between visits (which enemy type, which loot table), seed a stream from the anchor id instead of using `FMath::Rand`. Anchor ids are stable for a given seed.
:::

## Anchor context

| Field            | Contents                                                                                                 |
| ---------------- | -------------------------------------------------------------------------------------------------------- |
| `Instance`       | The map instance                                                                                         |
| `WorldNode`      | The world node of the instance (the key of its session state)                                            |
| `Anchor`         | The anchor: id, tag, instance-local transform, radius, area level, params                                |
| `WorldTransform` | World transform on the ground. Layout anchors get the heightfield height; prefab anchors keep their own. |
| `State`          | This anchor's entry of the session state (empty if none was written)                                     |

## The debug handler

`UMapForgeDebugAnchorHandler` (*Debug Marker Handler*) spawns a labelled marker per anchor. A marker turns green when a player walks into it and remembers that in the session state, so it is still green after leaving the map and coming back. *Flag On Visit* also sets a node flag, which can unlock a [link condition](link-conditions.md). `MFH_Example_Debug` uses it for every anchor tag.
