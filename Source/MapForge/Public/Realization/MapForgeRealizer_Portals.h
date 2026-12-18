#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Portals.generated.h"

class AMapForgePortal;
class UMapForgeMapType;
class UStaticMesh;

/**
 * Spawns an AMapForgePortal for every layout portal, on the ground, with the theme's MapForge.Theme.Portal mesh (or a placeholder pad).
 * Portal Class replaces it with a Blueprint child that has its own look and effects.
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

	/** Portal to spawn: a Blueprint child of MapForgePortal with its own look. None = the plain portal. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals")
	TSoftClassPtr<AMapForgePortal> PortalClass;

	/**
	 * Portal to spawn when the link leads to a map of this type, instead of Portal Class.
	 * Example: a hole in the ground for the portals that lead into a cave.
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals")
	TMap<TSoftObjectPtr<UMapForgeMapType>, TSoftClassPtr<AMapForgePortal>> PortalClassByDestination;

	/** The class for a portal that leads to a map of DestinationType (null = sealed or unknown). Classes that are not loaded are skipped with a warning. */
	UClass* FindPortalClass(const UMapForgeMapType* DestinationType) const;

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
