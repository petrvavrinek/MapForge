#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_PCGScatter.generated.h"

class UMapForgeCutawayComponent;
class UPCGComponent;
struct FMapForgePCGSource;

/**
 * PCG Scatter: trees, rocks and grass from designer PCG graphs fed by the layout.
 *
 * One UPCGComponent (GenerateOnDemand) per heightfield chunk and graph, plus one per POI clearing whose content has a PCG graph.
 * The theme picks each region's graph (UMapForgeTheme::ScatterGraphs; MapForge.Theme.Scatter is the default): a chunk whose regions use different graphs gets
 * one component per graph, each limited to its regions.
 * Seeds come from the instance seed + chunk index / POI id, so every machine scatters the same content.
 * The graphs read the layout through the MapForge PCG nodes (Get MapForge Mask / Paths / Regions / Exclusion), which clip to the component's chunk or clearing.
 * Scattered content is cosmetic or static collision; never replicated.
 *
 * Cut-away (as the Cave Walls realizer's): on machines with a local player, scattered meshes whose material has the CutawayRadius parameter (e.g. trees with
 * M_MapForge_CaveWall or a project material with the same parameters) get dynamic instances that a UMapForgeCutawayComponent drives.
 * Those with collision are its occluders: only while one of them hides the player is it cut open above the player's feet.
 */
UCLASS(meta = (DisplayName = "PCG Scatter"))
class MAPFORGEPCG_API UMapForgeRealizer_PCGScatter : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Per-chunk scatter with the theme's region graphs. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG")
	bool bChunkScatter = true;

	/** Per-POI clearing scatter with the POI content's PCG graph. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG")
	bool bPOIClearings = true;

	/**
	 * Where regions with different scatter graphs meet, each graph thins out over this distance on both sides of the border (dithered per point) instead of
	 * stopping at the polygon edge, cm. 0 = hard edges.
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG", meta = (ClampMin = "0"))
	float RegionBlendDistance = 1500.f;

	/** Cut scattered meshes with a cut-away material near the player while they hide the player from the camera (local players only, game worlds). */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway")
	bool bCutaway = true;

	/** Radius of the cut around the player, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway", meta = (ClampMin = "0"))
	float CutawayRadius = 450.f;

	/** Meshes are cut above this height over the player's feet, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway", meta = (ClampMin = "0"))
	float CutawayHeight = 150.f;

	/** Width of the dithered fade at the edge of the cut, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway", meta = (ClampMin = "0"))
	float CutawaySoftness = 120.f;

	/** The cut's centre moves this far from the player towards the camera, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway", meta = (ClampMin = "0"))
	float CutawayCameraOffset = 150.f;

	/** Seconds for the cut to open or close when the view gets blocked or clear. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PCG|Cutaway", meta = (ClampMin = "0"))
	float CutawayFadeTime = 0.2f;

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual void GatherPrewarmAssets(TArray<FSoftObjectPath>& InOutPaths) const override;
	virtual int32 GetDefaultStackOrder() const override { return 50; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual bool IsAsyncWorkPending() const override;
	virtual void PumpAsyncWork(bool bBlocking) override;
	virtual void Teardown() override;

	/** Components prepared for this run (chunk + clearing). */
	int32 GetPreparedComponentCount() const { return Specs.Num(); }
	int32 GetPreparedClearingCount() const;

	TConstArrayView<TObjectPtr<UPCGComponent>> GetPCGComponents() const { return PCGComponents; }

	/** The cut-away component (game worlds with a possible local player and bCutaway only). */
	UMapForgeCutawayComponent* GetCutaway() const { return Cutaway; }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FSpec
	{
		FSoftObjectPath Graph;
		FBox2D Bounds = FBox2D(ForceInit);
		int32 ChunkIndex = INDEX_NONE;
		int32 POIIndex = INDEX_NONE;
		TArray<int32> RegionFilter;
		double RegionBlend = 0.0;
		int32 Seed = 0;
	};

	/** Chunk specs in chunk order, then clearing specs in POI id order. */
	TArray<FSpec> Specs;
	int32 NextSpec = 0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UPCGComponent>> PCGComponents;

	void SetUpCutaway(FMapForgeApplyContext& Ctx);

	/** Hands the meshes a component generated to the cut-away. */
	void HandleGenerated(UPCGComponent* Component);

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeCutawayComponent> Cutaway;
};
