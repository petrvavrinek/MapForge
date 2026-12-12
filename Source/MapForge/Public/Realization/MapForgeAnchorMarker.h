#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeAnchorMarker.generated.h"

/**
 * Marks a gameplay spot inside a prefab (Blueprint prefab, Packed Level Actor Blueprint or a Level Instance level).
 * Gameplay actors (enemies, chests, NPCs) are never baked into prefabs: the Prefabs realizer turns each marker into an FMapAnchor (tag, transform, radius,
 * params) with an id derived from the POI id and the marker name, and the anchor then goes through the same server-side handler path as layout anchors.
 * The marker's transform (including yaw) becomes the anchor transform.
 */
UCLASS(ClassGroup = (MapForge), meta = (BlueprintSpawnableComponent, DisplayName = "MapForge Anchor Marker"), hidecategories = (Rendering, Physics, LOD, Activation, Cooking, Mobility))
class MAPFORGE_API UMapForgeAnchorMarker : public USceneComponent
{
	GENERATED_BODY()

public:
	UMapForgeAnchorMarker();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** Anchor radius, cm (e.g. the area an enemy camp spreads over). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor", meta = (ClampMin = "0"))
	float Radius = 300.f;

	/**
	 * Name the anchor id is derived from (with the POI id); must be unique inside one prefab.
	 * None = the component name, prefixed with the actor name when the marker lives in a Level Instance level.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FName MarkerName;

	/** Handler-specific data copied into FMapAnchor::Params. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FInstancedStruct Params;
};

/** An actor holding one anchor marker, for placing anchors directly in Level Instance prefab levels. */
UCLASS(meta = (DisplayName = "MapForge Anchor Marker Actor"))
class MAPFORGE_API AMapForgeAnchorMarkerActor : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeAnchorMarkerActor();

	UMapForgeAnchorMarker* GetMarker() const { return Marker; }

private:
	UPROPERTY(VisibleAnywhere, Category = "MapForge|Anchor")
	TObjectPtr<UMapForgeAnchorMarker> Marker;
};
