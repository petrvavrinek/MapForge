#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"

#include "MapForgeTravelPawn.generated.h"

UINTERFACE(BlueprintType, MinimalAPI)
class UMapForgeTravelPawn : public UInterface
{
	GENERATED_BODY()
};

/**
 * Optional, for pawns that travel through portals.
 * The travel component hides the pawn actor itself; a pawn implements this to hide what that does not reach, such as attached weapon actors.
 */
class MAPFORGE_API IMapForgeTravelPawn
{
	GENERATED_BODY()

public:
	/**
	 * The travel component hid the pawn (departure) or showed it again (arrival or a cancelled travel).
	 * Called on every machine that runs the travel for this pawn, right after the pawn's own hidden state changed.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "MapForge|Travel")
	void OnTravelHiddenChanged(bool bNewHidden);
};
