---
title: Custom realizers
sidebar_position: 2
---

# Custom realizers

A realizer is a C++ class derived from `UMapForgeRealizer`. It is instanced inline in a Map Type's realizer stack, and every run duplicates it into the map's `AMapForgeInstance`, so its prepared data and created components belong to one instance.

## Lifecycle

| Step                                                | Thread                                   | What to do                                                                                                                            |
| --------------------------------------------------- | ---------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| `Prepare(FMapForgePrepareContext&)`                 | Worker, in parallel with other realizers | Read the layout and theme arrays, build buffers, request soft-referenced assets with `Ctx.RequestAsset`. No loading, no world access. |
| (batched async load)                                |                                          | MapForge loads every requested asset of every realizer in one batch.                                                                  |
| `Apply(FMapForgeApplyContext&)`                     | Game thread, every frame until `Done`    | Create components and actors. Return `Continue` when `Ctx.ShouldYield()` is true to stay within the frame budget.                     |
| `IsAsyncWorkPending()` / `PumpAsyncWork(bBlocking)` | Game thread                              | Optional work after Apply, such as collision cooking.                                                                                 |
| `Teardown()`                                        | Game thread                              | Destroys everything created through `CreateComponent` and `SpawnActor`. Override `ResetPreparedData` to drop your buffers.            |

## Example: a marker mesh at every bridge anchor

```cpp
// MyBridgeRealizer.h
#pragma once

#include "Realization/MapForgeRealizer.h"
#include "MyBridgeRealizer.generated.h"

/** Places a bridge mesh at every bridge anchor (where a river crosses a road). */
UCLASS(meta = (DisplayName = "Bridges"))
class UMyBridgeRealizer : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Bridges")
	TSoftObjectPtr<UStaticMesh> BridgeMesh;

	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;

protected:
	virtual void ResetPreparedData() override { Transforms.Reset(); Next = 0; }

private:
	TArray<FTransform> Transforms;
	int32 Next = 0;
};
```

```cpp
// MyBridgeRealizer.cpp
#include "MyBridgeRealizer.h"

#include "Components/StaticMeshComponent.h"
#include "MapForgeGameplayTags.h"

void UMyBridgeRealizer::Prepare(FMapForgePrepareContext& Ctx)
{
	for (const FMapAnchor& Anchor : Ctx.Layout.Anchors)
	{
		if (Anchor.Tag.MatchesTag(MapForgeTags::Anchor_Bridge))
		{
			FTransform T = Anchor.Transform;
			T.SetLocation(FVector(T.GetLocation().X, T.GetLocation().Y, Ctx.Layout.HeightField.SampleHeight(FVector2D(T.GetLocation()))));
			Transforms.Add(T);
		}
	}
	Ctx.RequestAsset(BridgeMesh.ToSoftObjectPath());
}

EMapForgeApplyResult UMyBridgeRealizer::Apply(FMapForgeApplyContext& Ctx)
{
	UStaticMesh* Mesh = BridgeMesh.Get(); // loaded by the batched load
	for (; Next < Transforms.Num(); ++Next)
	{
		if (Ctx.ShouldYield())
		{
			return EMapForgeApplyResult::Continue;
		}
		// Transient, owned by the instance, attached to its root; destroyed by Teardown.
		UStaticMeshComponent* Component = CreateComponent<UStaticMeshComponent>(Ctx);
		Component->SetRelativeTransform(Transforms[Next]); // instance-local
		Component->SetStaticMesh(Mesh);
		Component->RegisterComponent();
	}
	return EMapForgeApplyResult::Done;
}
```

`CreateComponent<T>(Ctx)` returns a new, unregistered transient component owned by the instance: configure it, then call `RegisterComponent()`. `SpawnActor(Ctx, Class, LocalTransform, Label)` spawns a transient actor at an instance-local transform. Both are cleaned up by `Teardown`. Native tags live in `MapForgeTags` (`MapForgeGameplayTags.h`).

## Other hooks

| Override                                       | Purpose                                                                                                                                                                                                            |
| ---------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `GetRealizerName()`                            | Name in timings and messages                                                                                                                                                                                       |
| `GetStage()`                                   | `Terrain` or `Full` (default). Previews can stop after the Terrain stage.                                                                                                                                          |
| `IsCosmetic()`                                 | True for purely visual realizers: skipped on dedicated servers.                                                                                                                                                    |
| `GetDependencies(OutClasses)`                  | Realizers that must apply before this one; the stack order is adjusted.                                                                                                                                            |
| `GetThemeEntries(OutEntries)`                  | Theme entries it looks up whatever the layout contains. The Map Type editor reports the ones its theme does not have.                                                                                              |
| `GetDefaultStackOrder()`                       | Position in the default stack (*Reset To Default Realizers*); `INDEX_NONE` = not in it. Built-in: Terrain 0, Water 10, Path Surface 20, Cliffs 30, Prefabs 40, PCG Scatter 50, Portals 60, NavMesh 80, Anchors 90. |
| `GatherPrewarmAssets(InOutPaths)`              | Assets to load when a player nears a portal to this map.                                                                                                                                                           |
| `GetRealizedAnchors()`                         | Anchors this realizer adds (like prefab markers), dispatched by the Anchors realizer.                                                                                                                              |
| `GetOwnedActors()` / `SetContentHidden(bHide)` | Let the instance hide your content locally (dormant instances, client copies).                                                                                                                                     |
