#pragma once

#include "CoreMinimal.h"
#include "MapForgeTypes.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeInstanceState.generated.h"

/**
 * Session state overlay of one world node.
 * Server only; survives unload, so a regenerated instance comes back as the players left it.
 * Saved with the session (FMapForgeSessionSave).
 * Element state and added things are saved with their struct type: mark the fields of your state structs SaveGame if your save archive filters on it.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeInstanceState
{
	GENERATED_BODY()

	/** Keyed by layout element / anchor id, e.g. "EnemyCamp 0x91 cleared". */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TMap<FMapForgeId, FInstancedStruct> ElementState;

	/** E.g. dropped portals, player-placed things. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TArray<FInstancedStruct> AddedThings;

	/** Node-wide flags ("BossCleared", "ShrineVisited") that link conditions can check. Sorted. */
	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TArray<FName> Flags;

	bool HasFlag(FName Flag) const { return Flags.Contains(Flag); }
};
