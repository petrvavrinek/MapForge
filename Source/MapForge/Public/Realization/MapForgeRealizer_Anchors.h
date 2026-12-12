#pragma once

#include "CoreMinimal.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Anchors.generated.h"

/**
 * Dispatches every anchor of the instance (layout anchors plus prefab anchor markers) to the game's anchor handlers: the Map Type's UMapForgeAnchorHandlerSet
 * first, then handlers registered on UMapForgeSubsystem.
 * Runs last.
 * Server / standalone only, and only in game worlds (not in editor previews).
 * Teardown calls TeardownForAnchor and destroys what the handlers left alive.
 */
UCLASS(meta = (DisplayName = "Anchors"))
class MAPFORGE_API UMapForgeRealizer_Anchors : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual int32 GetDefaultStackOrder() const override { return 90; }
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual void GetOwnedActors(TArray<AActor*>& OutActors) const override;
	virtual void Teardown() override;

	/** Anchors a handler was called for. */
	int32 GetHandledAnchorCount() const { return Handled.Num(); }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FHandled
	{
		FMapForgeAnchorContext Context;
		TWeakObjectPtr<UObject> Handler;
		TArray<TWeakObjectPtr<AActor>> Actors;
	};

	bool bGathered = false;
	TArray<FMapAnchor> Pending;
	int32 NextAnchor = 0;
	TArray<FHandled> Handled;
};
