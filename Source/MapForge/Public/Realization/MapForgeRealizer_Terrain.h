#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Terrain.generated.h"

class UDynamicMeshComponent;
class UMaterialInterface;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Terrain: one UDynamicMeshComponent per heightfield chunk (64 x 64 m by default), with complex-as-simple collision cooked asynchronously in game worlds.
 *
 * Mesh data the terrain material reads (see M_MapForge_Terrain):
 *   Vertex colour  R = road, G = trail, B = riverbank / water bed, A = rock (steep slope).
 *   UV0            world-plane position in metres (tiling textures).
 *   UV1            region layers 1 and 2 weight (UMapForgeTheme::TerrainRegionLayers).
 *   UV2            region layers 3 and 4 weight.
 * Region weights are soft-blended across region borders so the material needs no index decoding.
 */
UCLASS(meta = (DisplayName = "Terrain"))
class MAPFORGE_API UMapForgeRealizer_Terrain : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UMapForgeRealizer_Terrain();

	/** Theme key of the terrain material. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain", meta = (Categories = "MapForge.Theme"))
	FGameplayTag MaterialTag;

	/** Used when the theme has no material for MaterialTag. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain")
	TSoftObjectPtr<UMaterialInterface> FallbackMaterial;

	/** Path types painted with the road weight (vertex colour R). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer RoadTypes;

	/** Path types painted with the trail weight (vertex colour G). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer TrailTypes;

	/** Path types whose bed and banks get the riverbank weight (vertex colour B). Closed paths are filled. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer WaterTypes;

	/** Road/trail weight fades from 1 to 0 over this distance outside the path edge, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0"))
	float PathEdgeSoftness = 150.f;

	/** Noise on the path edge distance, cm (ragged edges). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0"))
	float PathEdgeNoise = 80.f;

	/** Riverbank weight reaches this far beyond the water edge, cm (full weight up to half of it). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0"))
	float BankWidth = 500.f;

	/** Slope (degrees) where the rock weight starts. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0", ClampMax = "90"))
	float RockSlopeStart = 28.f;

	/** Slope (degrees) of full rock weight. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0", ClampMax = "90"))
	float RockSlopeFull = 40.f;

	/** Cave wall mask (signed distance, > 0 = rock). Floor within WallRockBand of a wall gets rock weight. Ignored if absent. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights")
	FName WallMaskName = TEXT("WallSDF");

	/** Width of the rock blend in front of cave walls, cm (0 = off). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0"))
	float WallRockBand = 150.f;

	/** Width of the blend between region layers, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain|Weights", meta = (ClampMin = "0"))
	float RegionBlendDistance = 800.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain")
	bool bCollision = true;

	/** Cook collision off the game thread (game worlds only; editor worlds always cook synchronously). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain")
	bool bAsyncCooking = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Terrain")
	bool bCastShadows = true;

	virtual EMapForgeRealizerStage GetStage() const override { return EMapForgeRealizerStage::Terrain; }
	virtual int32 GetDefaultStackOrder() const override { return 0; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual bool IsAsyncWorkPending() const override;

	/** Chunks built in Prepare (also those already applied). For tests. */
	int32 GetPreparedChunkCount() const { return Chunks.Num(); }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FChunk
	{
		/** Chunk origin, local to the instance (vertex positions are relative to it). */
		FVector Origin = FVector::ZeroVector;
		TSharedPtr<UE::Geometry::FDynamicMesh3> Mesh;
		int32 NumTriangles = 0;
	};
	TArray<FChunk> Chunks;
	int32 NextChunk = 0;
	FSoftObjectPath MaterialPath;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDynamicMeshComponent>> ChunkComponents;
};
