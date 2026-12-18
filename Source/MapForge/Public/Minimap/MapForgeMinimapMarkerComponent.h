#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"

#include "MapForgeMinimapMarkerComponent.generated.h"

/** When a marker is part of the minimap. */
UENUM(BlueprintType)
enum class EMapForgeMinimapVisibility : uint8
{
	/** Once its place was explored, even when nobody looks at it. For things that do not move. */
	Explored,
	/** Only while the player sees its place. For things that move. */
	InSight,
	/** Always, also in the fog. */
	Always
};

/**
 * Puts its actor on the minimap (UMapForgeMinimapSubsystem::GetMarkers).
 * The tag says what it is; the game decides how a tag looks.
 * Works on every machine the actor exists on. Hidden actors are not shown.
 */
UCLASS(ClassGroup = "MapForge", meta = (BlueprintSpawnableComponent))
class MAPFORGE_API UMapForgeMinimapMarkerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	/** What the actor is. Any tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Minimap")
	FGameplayTag MarkerTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Minimap")
	EMapForgeMinimapVisibility Visibility = EMapForgeMinimapVisibility::Explored;

	/** Turns the marker on and off while playing, for example when a chest was emptied. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Minimap")
	bool bShowMarker = true;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
};
