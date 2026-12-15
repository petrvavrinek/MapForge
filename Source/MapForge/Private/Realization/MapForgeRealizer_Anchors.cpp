#include "Realization/MapForgeRealizer_Anchors.h"

#include "Engine/World.h"
#include "MapForgeModule.h"
#include "MapForgeSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Realization/MapForgeRealizer_Prefabs.h"

void UMapForgeRealizer_Anchors::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	// Prefabs add the anchors of their markers. Handlers spawn agents that path right away: the navmesh is built first.
	OutDependencies.Add(UMapForgeRealizer_Prefabs::StaticClass());
	OutDependencies.Add(UMapForgeRealizer_NavMesh::StaticClass());
}

EMapForgeApplyResult UMapForgeRealizer_Anchors::Apply(FMapForgeApplyContext& Ctx)
{
	AMapForgeInstance& Instance = Ctx.Instance;
	const UWorld* World = Instance.GetWorld();
	// Handlers spawn gameplay actors: server / standalone game worlds only.
	if (!World || !World->IsGameWorld() || Instance.GetNetMode() == NM_Client)
	{
		return EMapForgeApplyResult::Done;
	}
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(&Instance);
	if (!Subsystem)
	{
		return EMapForgeApplyResult::Done;
	}
	if (!bGathered)
	{
		Instance.GatherAnchors(Pending);
		bGathered = true;
		NextAnchor = 0;
	}

	TSet<FMapForgeId> LayoutAnchorIds;
	for (const FMapAnchor& A : Ctx.Layout.Anchors)
	{
		LayoutAnchorIds.Add(A.Id);
	}
	const FName Node = Instance.GetWorldNode();
	const FTransform& Origin = Instance.GetActorTransform();
	while (Pending.IsValidIndex(NextAnchor))
	{
		const FMapAnchor& Anchor = Pending[NextAnchor++];
		UObject* Handler = Subsystem->FindAnchorHandler(Instance.GetMapType(), Anchor.Tag);
		if (!Handler)
		{
			continue;
		}
		FHandled& Entry = Handled.AddDefaulted_GetRef();
		Entry.Handler = Handler;
		FMapForgeAnchorContext& C = Entry.Context;
		C.Instance = &Instance;
		C.WorldNode = Node;
		C.Anchor = Anchor;
		FTransform Local = Anchor.Transform;
		if (LayoutAnchorIds.Contains(Anchor.Id))
		{
			/**
			 * Layout anchors stand on the ground: the heightfield gives their height.
			 * Set, not added: Layout Output already grounds them, and adding doubled the height (below-zero camps ended up under the terrain).
			 */
			const FVector L = Local.GetLocation();
			Local.SetLocation(FVector(L.X, L.Y, Ctx.Layout.HeightField.SampleHeight(FVector2D(L.X, L.Y))));
		}
		C.WorldTransform = Local * Origin;
		if (!Node.IsNone())
		{
			C.State = Subsystem->GetElementState(Node, Anchor.Id);
		}
		TArray<AActor*> Spawned;
		IMapForgeAnchorHandler::Execute_SpawnForAnchor(Handler, C, Spawned);
		for (AActor* Actor : Spawned)
		{
			if (IsValid(Actor))
			{
				Entry.Actors.Add(Actor);
			}
		}
		if (Ctx.ShouldYield())
		{
			return EMapForgeApplyResult::Continue;
		}
	}
	return EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_Anchors::GetOwnedActors(TArray<AActor*>& OutActors) const
{
	Super::GetOwnedActors(OutActors);
	for (const FHandled& Entry : Handled)
	{
		for (const TWeakObjectPtr<AActor>& Weak : Entry.Actors)
		{
			if (AActor* Actor = Weak.Get())
			{
				OutActors.Add(Actor);
			}
		}
	}
}

void UMapForgeRealizer_Anchors::Teardown()
{
	check(IsInGameThread());
	for (int32 I = Handled.Num() - 1; I >= 0; --I)
	{
		FHandled& Entry = Handled[I];
		TArray<AActor*> Actors;
		for (const TWeakObjectPtr<AActor>& Weak : Entry.Actors)
		{
			if (AActor* Actor = Weak.Get())
			{
				Actors.Add(Actor);
			}
		}
		if (UObject* Handler = Entry.Handler.Get())
		{
			IMapForgeAnchorHandler::Execute_TeardownForAnchor(Handler, Entry.Context, Actors);
		}
		for (AActor* Actor : Actors)
		{
			if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
			{
				Actor->Destroy();
			}
		}
	}
	Handled.Reset();
	Super::Teardown();
}

void UMapForgeRealizer_Anchors::ResetPreparedData()
{
	bGathered = false;
	Pending.Reset();
	NextAnchor = 0;
}
