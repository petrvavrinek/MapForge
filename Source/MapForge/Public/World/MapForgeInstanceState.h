#pragma once

#include "CoreMinimal.h"
#include "MapForgeTypes.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeInstanceState.generated.h"

/**
 * Session state overlay of one world node.
 * Server only; survives unload, so a regenerated instance comes back as the players left it.
 * A plain struct: SaveGame serialization later is easy.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeInstanceState
{
	GENERATED_BODY()

	/** Keyed by layout element / anchor id, e.g. "EnemyCamp 0x91 cleared". */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TMap<FMapForgeId, FInstancedStruct> ElementState;

	/** E.g. dropped portals, player-placed things (later). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TArray<FInstancedStruct> AddedThings;

	/** Node-wide flags ("BossCleared", "ShrineVisited") that link conditions can check. Sorted. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|State")
	TArray<FName> Flags;

	bool HasFlag(FName Flag) const { return Flags.Contains(Flag); }
};
