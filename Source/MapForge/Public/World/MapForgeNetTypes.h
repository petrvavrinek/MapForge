#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeVariables.h"

#include "MapForgeNetTypes.generated.h"

class APlayerState;
class UMapForgeMapType;

/**
 * Everything a client needs to generate an instance itself: the layout is never replicated, only its inputs and the server's hash.
 * Sent with ClientBeginTravel (so the client starts generating at once, in parallel with the server) and replicated on AMapForgeInstance.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeInstanceNetInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	FName WorldNode;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	TObjectPtr<UMapForgeMapType> MapType;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	int32 Seed = 0;

	/** World node overrides, applied after the Map Type's own. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	FMapForgeVariableOverrides VariableOverrides;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	int32 Slot = INDEX_NONE;

	/** World origin of the slot: the instance actor's location. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	FVector Origin = FVector::ZeroVector;

	/** Compiled graph version of the server's layout; 0 until the server has generated it. */
	UPROPERTY()
	uint64 GraphVersion = 0;

	/** Server's layout hash; 0 until the server has generated it. */
	UPROPERTY()
	uint64 LayoutHash = 0;

	bool IsValid() const { return !WorldNode.IsNone() && MapType != nullptr && Slot != INDEX_NONE; }

	/** Same inputs (seed, map type, variable values, slot): a client copy generated from one serves the other. */
	bool SameInputs(const FMapForgeInstanceNetInfo& Other) const;
};

/** Where a player of an instance is. Coarse and about once a second, for maps: pawns far away are not replicated. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePlayerPosition
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	TObjectPtr<APlayerState> Player;

	/** Layout coordinates, cm. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Net")
	FIntPoint Position = FIntPoint::ZeroValue;

	bool operator==(const FMapForgePlayerPosition& Other) const { return Player == Other.Player && Position == Other.Position; }
};
