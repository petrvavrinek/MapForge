#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "MapForgeWorldStarter.generated.h"

class UMapForgeWorldAsset;

/**
 * Place in a plain level to play a MapForge world: at BeginPlay (server / standalone) it starts a session with the World asset and seed and sends every player
 * to the start node, or resumes the session saved in ResumeSlotName.
 */
UCLASS(hidecategories = (Rendering, Physics, Collision, HLOD, Input, LOD, Cooking, DataLayers, WorldPartition))
class MAPFORGE_API AMapForgeWorldStarter : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeWorldStarter();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	TObjectPtr<UMapForgeWorldAsset> WorldAsset;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (EditCondition = "!bRandomSeed"))
	int32 WorldSeed = 1;

	/** A new world seed every play. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	bool bRandomSeed = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	bool bStartOnBeginPlay = true;

	/**
	 * Save game slot to resume from: if it holds a MapForge session, StartWorld loads it (world, seed, state and player places) instead of starting a new
	 * world.
	 * Empty: always a new world.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FString ResumeSlotName;

	/** Starts the session now (server / standalone). */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|World")
	bool StartWorld();

	virtual void BeginPlay() override;
};
