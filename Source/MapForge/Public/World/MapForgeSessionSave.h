#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "Minimap/MapForgeMinimap.h"
#include "World/MapForgeInstanceState.h"
#include "World/MapForgeWorldAsset.h"

#include "MapForgeSessionSave.generated.h"

/** Saved state of one world node. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSavedNode
{
	GENERATED_BODY()

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FName Id;

	/**
	 * The node's Map Type when it was saved.
	 * A node that now uses another Map Type loses its saved state: its element ids belong to another graph.
	 */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FSoftObjectPath MapType;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	int32 Seed = 0;

	/**
	 * Layout hash of the node's last generation, 0 if it was never generated.
	 * A different hash after loading means the graph changed: element state whose id is no longer in the layout is dropped.
	 */
	UPROPERTY(SaveGame, VisibleAnywhere, Category = "MapForge|Save")
	uint64 LayoutHash = 0;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FMapForgeInstanceState State;
};

/** Where one player was when the session was saved. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSavedPlayer
{
	GENERATED_BODY()

	/** UMapForgeSubsystem::GetPlayerSaveKey: the unique net id, or "Player<index>" without one. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FString PlayerKey;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FName WorldNode;

	/** False for a player that was travelling: it arrives at the node's player start anchors. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	bool bHasLocation = false;

	/** Pawn location relative to the instance actor (slots differ between sessions). */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FVector LocalLocation = FVector::ZeroVector;

	/** Pawn yaw relative to the instance actor, degrees. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	float LocalYaw = 0.f;
};

/**
 * Everything needed to resume a MapForge session: the world, its seed, every node's state overlay and where the players were.
 * Maps themselves are not saved; they are regenerated from their seeds.
 * Plain data: embed it in your own save game, or use UMapForgeSaveGame with UMapForgeSubsystem::SaveSessionToSlot.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSessionSave
{
	GENERATED_BODY()

	static constexpr int32 CurrentVersion = 2;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	int32 Version = CurrentVersion;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	TSoftObjectPtr<UMapForgeWorldAsset> WorldAsset;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	int32 WorldSeed = 0;

	/** Empty in saves of version 1. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FMapForgeSessionOptions Options;

	/**
	 * Hash of the rolled world (node ids, Map Types, seeds).
	 * A different hash after loading means the world asset changed since the save; the state of nodes that still match is kept.
	 */
	UPROPERTY(SaveGame, VisibleAnywhere, Category = "MapForge|Save")
	uint64 WorldHash = 0;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	TArray<FMapForgeSavedNode> Nodes;

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	TArray<FMapForgeSavedPlayer> Players;

	/** What the local player of the saving machine explored (UMapForgeMinimapSubsystem). Empty when the minimap is off. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	TArray<FMapForgeSavedExploration> Exploration;

	bool IsValid() const { return !WorldAsset.IsNull(); }
};

/** Save game object holding one MapForge session, used by UMapForgeSubsystem::SaveSessionToSlot and LoadSessionFromSlot. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Save")
	FMapForgeSessionSave Session;
};
