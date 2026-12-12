#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_PCGScatter.generated.h"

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

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual void GatherPrewarmAssets(TArray<FSoftObjectPath>& InOutPaths) const override;
	virtual int32 GetDefaultStackOrder() const override { return 50; }
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual bool IsAsyncWorkPending() const override;
	virtual void PumpAsyncWork(bool bBlocking) override;
	virtual void Teardown() override;

	/** Components prepared for this run (chunk + clearing). */
	int32 GetPreparedComponentCount() const { return Specs.Num(); }
	int32 GetPreparedClearingCount() const;

	TConstArrayView<TObjectPtr<UPCGComponent>> GetPCGComponents() const { return PCGComponents; }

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
};
