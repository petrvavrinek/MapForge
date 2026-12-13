#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"

#include "MapForgeExamplePlayerController.generated.h"

class UMapForgeTravelComponent;

/**
 * Example player controller of the demo levels: shows how a game hooks its own input and UI to MapForge travel.
 * The interact key (E) answers a pending ready check or uses the nearest portal in range; travel messages and ready checks are printed on screen.
 * MapForge itself binds no input: copy this into your game's controller, with your own input action and UI.
 */
UCLASS()
class MAPFORGE_API AMapForgeExamplePlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AMapForgeExamplePlayerController();

	/** Ready check pending: accept it. Otherwise: use the nearest portal in range. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Example")
	void Interact();

	virtual void PlayerTick(float DeltaTime) override;

protected:
	virtual void SetupInputComponent() override;

private:
	/** Binds the on-screen messages once the travel component exists (on clients it arrives by replication). */
	void BindTravelComponent();
	void ShowMessage(const FText& Message) const;

	TWeakObjectPtr<UMapForgeTravelComponent> BoundTravel;
};

/** Example game mode of the demo levels: the example player controller with a free-flying default pawn. */
UCLASS()
class MAPFORGE_API AMapForgeExampleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AMapForgeExampleGameMode();
};
