#include "Realization/MapForgeRealizer.h"

#include "Realization/MapForgeInstance.h"

#include "Engine/World.h"

FString UMapForgeRealizer::GetRealizerName() const
{
	FString Name = GetClass()->GetName();
	Name.RemoveFromStart(TEXT("MapForgeRealizer_"));
	return Name;
}

UActorComponent* UMapForgeRealizer::CreateComponentOfClass(FMapForgeApplyContext& Ctx, UClass* Class)
{
	check(IsInGameThread());
	check(Class && Class->IsChildOf<UActorComponent>());
	// Transient: never saved, never dirties the level. DuplicateTransient: not copied into PIE worlds.
	UActorComponent* Component = NewObject<UActorComponent>(&Ctx.Instance, Class, NAME_None, RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
	if (USceneComponent* SceneComponent = Cast<USceneComponent>(Component))
	{
		SceneComponent->SetupAttachment(Ctx.Instance.GetRootComponent());
	}
	CreatedComponents.Add(Component);
	return Component;
}

AActor* UMapForgeRealizer::SpawnActor(FMapForgeApplyContext& Ctx, UClass* Class, const FTransform& LocalTransform, const FString& Label)
{
	check(IsInGameThread());
	UWorld* World = Ctx.Instance.GetWorld();
	if (!World || !Class || !Class->IsChildOf<AActor>() || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	// Transient: never saved and never dirties the level. DuplicateTransient: not copied into PIE.
	Params.ObjectFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
	Params.OverrideLevel = Ctx.Instance.GetLevel();
	Params.Owner = &Ctx.Instance;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform WorldTransform = LocalTransform * Ctx.Instance.GetActorTransform();
	AActor* Actor = World->SpawnActor<AActor>(Class, WorldTransform, Params);
	if (!Actor)
	{
		return nullptr;
	}
#if WITH_EDITOR
	if (!Label.IsEmpty())
	{
		Actor->SetActorLabel(Label, /*bMarkDirty*/ false);
	}
#endif
	/**
	 * Not attached: prefabs are usually static (a static root cannot attach to the movable instance root), and an instance never moves after realization.
	 * The instance owns them and Teardown destroys them.
	 */
	SpawnedActors.Add(Actor);
	return Actor;
}

void UMapForgeRealizer::GetOwnedActors(TArray<AActor*>& OutActors) const
{
	for (AActor* Actor : SpawnedActors)
	{
		if (IsValid(Actor))
		{
			OutActors.Add(Actor);
		}
	}
}

void UMapForgeRealizer::Teardown()
{
	check(IsInGameThread());
	for (UActorComponent* Component : CreatedComponents)
	{
		if (IsValid(Component))
		{
			Component->DestroyComponent();
		}
	}
	CreatedComponents.Reset();
	for (AActor* Actor : SpawnedActors)
	{
		if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
		{
			Actor->Destroy(/*bNetForce*/ false, /*bShouldModifyLevel*/ false);
		}
	}
	SpawnedActors.Reset();
	ResetPreparedData();
}

TArray<int32> UE::MapForge::GetRealizerApplyOrder(TConstArrayView<const UMapForgeRealizer*> Realizers, TArray<int32>* OutCycles)
{
	// Stable Kahn: the first realizer in the list whose dependencies are all placed goes next.
	const int32 Num = Realizers.Num();
	TArray<TArray<int32>> DependsOn;
	DependsOn.SetNum(Num);
	for (int32 I = 0; I < Num; ++I)
	{
		TArray<TSubclassOf<UMapForgeRealizer>> Classes;
		Realizers[I]->GetDependencies(Classes);
		for (int32 J = 0; J < Num; ++J)
		{
			if (I != J && Classes.ContainsByPredicate([&](const TSubclassOf<UMapForgeRealizer>& C) { return C && Realizers[J]->IsA(C); }))
			{
				DependsOn[I].Add(J);
			}
		}
	}
	TArray<int32> Order;
	TArray<bool> Placed;
	Placed.Init(false, Num);
	while (Order.Num() < Num)
	{
		int32 Next = INDEX_NONE;
		for (int32 I = 0; I < Num && Next == INDEX_NONE; ++I)
		{
			if (!Placed[I] && !DependsOn[I].ContainsByPredicate([&Placed](int32 J) { return !Placed[J]; }))
			{
				Next = I;
			}
		}
		if (Next == INDEX_NONE)
		{
			Next = Placed.IndexOfByKey(false);
			if (OutCycles)
			{
				OutCycles->Add(Next);
			}
		}
		Placed[Next] = true;
		Order.Add(Next);
	}
	return Order;
}

FString FMapForgeRealizerTiming::ToString() const
{
	return FString::Printf(TEXT("%-12s prepare %7.1f ms | apply %7.1f ms (%d frame%s) | async %7.1f ms"),
		*Name, PrepareMilliseconds, ApplyMilliseconds, ApplyFrames, ApplyFrames == 1 ? TEXT("") : TEXT("s"), AsyncMilliseconds);
}

TArray<FString> FMapForgeRealizationStats::ToLines() const
{
	TArray<FString> Lines;
	for (const FMapForgeRealizerTiming& T : Realizers)
	{
		Lines.Add(T.ToString());
	}
	Lines.Add(FString::Printf(TEXT("Realization: prepare (parallel, wall) %.1f ms, load %.1f ms (%d assets, %d cold), total %.1f ms over %d frame%s"),
		PrepareWallMilliseconds, LoadMilliseconds, AssetCount, ColdAssetCount, TotalMilliseconds, Frames, Frames == 1 ? TEXT("") : TEXT("s")));
	return Lines;
}
