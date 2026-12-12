#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_NavMesh.generated.h"

class ANavMeshBoundsVolume;
class UNavigationSystemV1;

/**
 * Runtime navigation for one instance.
 * Spawns a navigation bounds volume over the instance's layout, lets the navigation system build the tiles in it and waits until they are built, so the Anchors
 * realizer (which runs after this one) can spawn agents that path right away.
 * Teardown removes the volume, which drops the instance's tiles.
 *
 * Needs a navmesh with Runtime Generation = Dynamic (Project Settings > Navigation Mesh).
 * Game worlds only, never in editor previews.
 * Server and standalone only unless UMapForgeSettings::bBuildNavMeshOnClients.
 *
 * Geometry: every collidable primitive of the instance that can affect navigation (terrain chunks, cliffs, prefabs, blocking scatter).
 * Cosmetic scatter (grass) is created with CanEverAffectNavigation = false and no collision.
 */
UCLASS(meta = (DisplayName = "NavMesh"))
class MAPFORGE_API UMapForgeRealizer_NavMesh : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Added around the layout bounds on X and Y, cm (content at the very edge, e.g. rim cliffs). */
	UPROPERTY(EditAnywhere, Category = "MapForge|NavMesh", meta = (ClampMin = "0"))
	float BoundsMarginXY = 500.f;

	/** Below the lowest terrain vertex, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|NavMesh", meta = (ClampMin = "0"))
	float BoundsMarginBelow = 500.f;

	/** Above the highest terrain vertex, cm (walkable prefab roofs, bridges). */
	UPROPERTY(EditAnywhere, Category = "MapForge|NavMesh", meta = (ClampMin = "0"))
	float BoundsMarginAbove = 2000.f;

	/** The run stops waiting for the build after this long and logs what was still pending (agents then path on a partial navmesh). */
	UPROPERTY(EditAnywhere, Category = "MapForge|NavMesh", meta = (ClampMin = "1"))
	float BuildTimeoutSeconds = 20.f;

	/**
	 * Recast starts new tile tasks only when the navigation system ticks, once per frame, which ties the build time to the frame rate (1 km forest: about 1.4 s
	 * at 150 fps, 2.5 s at 60 fps).
	 * When set, the realizer also ticks the tile generator for the rest of its realization slice each frame (budgeted realization only), so the worker threads
	 * stay busy.
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|NavMesh")
	bool bFeedTileGenerator = true;

	virtual int32 GetDefaultStackOrder() const override { return 80; }
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual void GetOwnedActors(TArray<AActor*>& OutActors) const override;
	virtual void Teardown() override;

	/** True once the instance's tiles are built (false if skipped, e.g. on a client, or timed out). */
	bool IsNavMeshReady() const { return bReady; }

	/** World-space bounds given to the navigation system (invalid before Apply). */
	const FBox& GetNavBounds() const { return WorldBounds; }

	/** Wall time from adding the bounds until the tiles were built, ms. */
	double GetBuildMilliseconds() const { return BuildMilliseconds; }

	/** Wall time spent waiting for earlier realizers' async work (collision cooking) before the build could start, ms. */
	double GetContentWaitMilliseconds() const { return ContentWaitMilliseconds; }

	/** The spawned bounds volume, or null. */
	ANavMeshBoundsVolume* GetBoundsVolume() const { return BoundsVolume.Get(); }

	/** True if this machine builds navigation for MapForge instances in World (game world; server, standalone or clients if enabled). */
	static bool ShouldBuildIn(const UWorld* World);

protected:
	virtual void ResetPreparedData() override;

private:
	enum class EStep : uint8
	{
		WaitForContent,
		AddBounds,
		WaitForBuild,
		Done
	};

	/** True while realizers before this one still have async work (collision cooking, PCG generation). */
	bool IsContentPending(const FMapForgeApplyContext& Ctx, bool bBlocking) const;

	void AddBounds(FMapForgeApplyContext& Ctx, UNavigationSystemV1& NavSys);

	/** True once the bounds are registered and no tile in them is dirty or building. */
	bool IsBuildDone(UNavigationSystemV1& NavSys) const;

	/** Dirty + building tiles in the bounds, over all navmeshes. */
	int32 CountPendingTiles(UWorld& World) const;

	/** Ticks the navmesh tile generators until the slice ends or no build task is left (see bFeedTileGenerator). */
	void FeedTileGenerator(const FMapForgeApplyContext& Ctx, UWorld& World) const;

	void Finish(FMapForgeApplyContext& Ctx, bool bInReady, const FString& Message);

	/** Instance-local, from Prepare. */
	FBox LocalBounds = FBox(ForceInit);
	FBox WorldBounds = FBox(ForceInit);
	EStep Step = EStep::WaitForContent;
	double StepStartSeconds = 0.0;
	double BuildMilliseconds = 0.0;
	double ContentWaitMilliseconds = 0.0;
	bool bReady = false;

	UPROPERTY(Transient)
	TObjectPtr<ANavMeshBoundsVolume> BoundsVolume;
};
