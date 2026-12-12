#pragma once

#include "CoreMinimal.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "GameplayDebuggerCategory.h"

/**
 * Gameplay Debugger category "MapForge" (the ' key in PIE / development builds).
 * The server collects the session (every instance with its lifecycle, seed, slot, players), the debugged player's instance, region, nearest portal and link,
 * travel state and realization progress, and draws the region outline, the way to the nearest portal and the instance bounds.
 * On a client it adds the local copy: its hashes against the server's, and the local travel state.
 * Shift+O toggles the runtime overlay (MapForge.Debug.Overlay), Shift+T the realizer timings.
 */
class FGameplayDebuggerCategory_MapForge : public FGameplayDebuggerCategory
{
public:
	FGameplayDebuggerCategory_MapForge();

	virtual void CollectData(APlayerController* OwnerPC, AActor* DebugActor) override;
	virtual void DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext) override;

	static TSharedRef<FGameplayDebuggerCategory> MakeInstance();

private:
	struct FRepData
	{
		FName Node;
		uint64 LayoutHash = 0;
		uint64 CollisionHash = 0;
		TArray<FString> RealizerLines;

		void Serialize(FArchive& Ar);
	};

	void ToggleOverlay();
	void ToggleRealizerTimings();

	FRepData DataPack;
	bool bShowRealizerTimings = false;
};

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
