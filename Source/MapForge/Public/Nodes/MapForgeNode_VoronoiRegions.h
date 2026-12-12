#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNode_VoronoiRegions.generated.h"

/** Voronoi cells around the input points, Lloyd-relaxed and clipped to the domain bounds. */
UCLASS(meta = (DisplayName = "Voronoi Regions", MapForgeCategory = "Regions"))
class MAPFORGE_API UMapForgeNode_VoronoiRegions : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_VoronoiRegions();

	/** Lloyd relaxation passes (0 = raw Voronoi). Each pass moves every site to its cell centroid. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "0", ClampMax = "16"))
	int32 LloydIterations = 2;

	/** Tag for cells whose site lies inside the organic boundary. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions")
	FGameplayTag CellTag;

	/** Tag for cells whose site lies outside the organic boundary. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions")
	FGameplayTag RimTag;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
