#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Prefabs.generated.h"

class ULevelStreamingDynamic;
class UMapForgeAnchorMarker;

/**
 * Prefabs: hand-made POI content on the flattened POI pads.
 *
 * Content comes from the POI's own content (PrefabActor / PrefabLevel) or from the theme's prefab set for the POI's ThemeKey (see
 * UMapForgeTheme::ResolvePOIContent).
 * Blueprint prefab actors and Packed Level Actor Blueprints spawn in one step; PrefabLevel POIs are streamed in as runtime Level Instances
 * (ULevelStreamingDynamic::LoadLevelInstance) and must hold only static/cosmetic content.
 *
 * Every UMapForgeAnchorMarker inside a prefab becomes an anchor (GetRealizedAnchors) with an id derived from the POI id and the marker name, so it is stable on
 * every machine.
 * This realizer only collects them; the Anchors realizer dispatches them.
 */
UCLASS(meta = (DisplayName = "Prefabs"))
class MAPFORGE_API UMapForgeRealizer_Prefabs : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Raises every prefab above the pad, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Prefabs")
	float HeightOffset = 0.f;

	/** Stream PrefabLevel POIs in as Level Instances (off = such POIs stay empty). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Prefabs")
	bool bLevelInstances = true;

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual int32 GetDefaultStackOrder() const override { return 40; }
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual bool IsAsyncWorkPending() const override;
	virtual void PumpAsyncWork(bool bBlocking) override;
	virtual TConstArrayView<FMapAnchor> GetRealizedAnchors() const override { return Anchors; }
	virtual void Teardown() override;
	/** Also the actors of the loaded Level Instance levels. */
	virtual void GetOwnedActors(TArray<AActor*>& OutActors) const override;

	/** POIs that resolved to a prefab actor or level in Prepare. */
	int32 GetPreparedPrefabCount() const { return Placements.Num(); }

	/** Level Instances streamed in by this run (loaded or not). */
	int32 GetLevelInstanceCount() const { return StreamedLevels.Num(); }

	/** Anchor ids created from the markers of one POI's prefab, or null. */
	const TArray<FMapForgeId>* FindPOIAnchors(FMapForgeId POIId) const { return POIAnchors.Find(POIId); }

	/** Anchor id of a marker: derived from the POI id and the marker name only. Never 0. */
	static FMapForgeId MakeMarkerAnchorId(FMapForgeId POIId, const FString& MarkerName);

protected:
	virtual void ResetPreparedData() override;

private:
	struct FPlacement
	{
		FMapForgeId POIId;
		FGameplayTag Type;
		int32 AreaLevel = 0;
		/** Instance-local: the POI transform at pad height. */
		FTransform Transform;
		FSoftObjectPath ActorClass;
		FSoftObjectPath Level;
	};

	/** Marker found in a prefab, before ids are assigned. */
	struct FFoundMarker
	{
		FString Name;
		const UMapForgeAnchorMarker* Marker = nullptr;
	};

	void AddMarkerAnchors(const FPlacement& Placement, TArray<FFoundMarker>& Markers);
	void CollectLoadedLevels();

	UFUNCTION()
	void HandleLevelShown();

	/** Sorted by POI id. */
	TArray<FPlacement> Placements;
	int32 NextPlacement = 0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ULevelStreamingDynamic>> StreamedLevels;

	/** Parallel to StreamedLevels: placement index, and whether its markers were collected (or it failed). */
	TArray<int32> StreamedPlacement;
	TArray<bool> StreamedDone;

	/** Instance transform at Apply time (marker world transforms are converted back to instance-local). */
	FTransform InstanceTransform;
	FString InstanceName;

	TArray<FMapAnchor> Anchors;
	TMap<FMapForgeId, TArray<FMapForgeId>> POIAnchors;
};
