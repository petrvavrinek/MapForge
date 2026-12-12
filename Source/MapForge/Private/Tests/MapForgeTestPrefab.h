#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "MapForgeTestPrefab.generated.h"

class UMapForgeAnchorMarker;
class UStaticMeshComponent;

/** Test-only prefab: two anchor markers ("Guard", "Loot") offset from the root. */
UCLASS(Hidden, HideDropdown, NotBlueprintable, NotPlaceable)
class AMapForgeTestPrefab : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeTestPrefab();

	UPROPERTY()
	TObjectPtr<UMapForgeAnchorMarker> Guard;

	UPROPERTY()
	TObjectPtr<UMapForgeAnchorMarker> Loot;
};

/**
 * Test-only room-kit piece: a 4 x 4 m colliding slab (Z -20..0) and a 4 m tall colliding wall 1 m behind the origin (on -X), both with M_MapForge_CaveWall when
 * it loads (so the Room Kit realizer's cut-away picks them up).
 */
UCLASS(Hidden, HideDropdown, NotBlueprintable, NotPlaceable)
class AMapForgeTestRoomPrefab : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeTestRoomPrefab();

	/** Meshes and material load here, when a piece is spawned, not when the class default object is built. */
	virtual void PostActorCreated() override;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Floor;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Wall;
};
