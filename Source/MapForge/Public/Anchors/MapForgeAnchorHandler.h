#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"
#include "UObject/Interface.h"

#include "MapForgeAnchorHandler.generated.h"

class AActor;
class AMapForgeInstance;

/** Everything a handler gets for one anchor. Server / standalone only. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeAnchorContext
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Anchor")
	TObjectPtr<AMapForgeInstance> Instance;

	/** World node of the instance (the key of its session state). */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Anchor")
	FName WorldNode;

	/** Instance-local, as in the layout. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Anchor")
	FMapAnchor Anchor;

	/** On the ground: layout anchors get the heightfield height, prefab anchors keep their own. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Anchor")
	FTransform WorldTransform;

	/**
	 * This anchor's entry of the instance state overlay (empty if none was written).
	 * Read it before spawning: a cleared camp does not spawn, an opened door spawns open.
	 * Write with UMapForgeSubsystem::SetElementState.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Anchor")
	FInstancedStruct State;
};

UINTERFACE(BlueprintType, MinimalAPI)
class UMapForgeAnchorHandler : public UInterface
{
	GENERATED_BODY()
};

/**
 * Game-provided spawning for anchor tags.
 * One handler object serves every instance, so keep per-anchor data in the actors it spawns or in the session state, not in the handler.
 */
class MAPFORGE_API IMapForgeAnchorHandler
{
	GENERATED_BODY()

public:
	/**
	 * Called on the server (or standalone) for each anchor whose tag matches, after the rest of the instance is realized.
	 * Actors added to OutSpawned are destroyed after TeardownForAnchor if the handler left them alive.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "MapForge|Anchor")
	void SpawnForAnchor(const FMapForgeAnchorContext& Context, TArray<AActor*>& OutSpawned);

	/** The instance is torn down (unload). Spawned actors are passed back. */
	UFUNCTION(BlueprintNativeEvent, Category = "MapForge|Anchor")
	void TeardownForAnchor(const FMapForgeAnchorContext& Context, const TArray<AActor*>& Spawned);
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeAnchorHandlerEntry
{
	GENERATED_BODY()

	/** Also matches child tags; the most specific entry wins. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** An object implementing MapForgeAnchorHandler, configured inline. */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "MapForge|Anchor", meta = (MustImplement = "/Script/MapForge.MapForgeAnchorHandler"))
	TObjectPtr<UObject> Handler;
};

/** Tag -> handler table listed on a Map Type. Takes precedence over handlers registered in code. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeAnchorHandlerSet : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeAnchorHandlerEntry> Handlers;

	/** Handler of the most specific entry matching Tag, or null. */
	UObject* FindHandler(const FGameplayTag& Tag) const;
};
