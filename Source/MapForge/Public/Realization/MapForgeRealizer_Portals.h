#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Portals.generated.h"

class AMapForgePortal;
class UStaticMesh;

/**
 * Spawns an AMapForgePortal for every layout portal, on the ground, with the theme's MapForge.Theme.Portal mesh (or a placeholder pad).
 * The destination and locked state come from the session's rolled world.
 * Server / standalone only: clients receive the portals through replication.
 */
UCLASS(meta = (DisplayName = "Portals"))
class MAPFORGE_API UMapForgeRealizer_Portals : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Lifts the portal above the heightfield, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals")
	float HeightOffset = 0.f;

	virtual int32 GetDefaultStackOrder() const override { return 60; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;

	TConstArrayView<TObjectPtr<AMapForgePortal>> GetPortals() const { return Portals; }

protected:
	virtual void ResetPreparedData() override;

private:
	FSoftObjectPath MeshPath;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AMapForgePortal>> Portals;
};
