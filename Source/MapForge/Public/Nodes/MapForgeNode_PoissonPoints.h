#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNode_PoissonPoints.generated.h"

/** Blue-noise points over the domain (Bridson sampling): no two points closer than MinDistance. */
UCLASS(meta = (DisplayName = "Poisson Points", MapForgeCategory = "Domain & Sampling"))
class MAPFORGE_API UMapForgeNode_PoissonPoints : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Points", meta = (ClampMin = "100"))
	float MinDistance = 4000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Points", meta = (ClampMin = "1"))
	int32 MaxPoints = 4096;

	/** Candidates tried around an active point before it is retired (Bridson's k). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Points", meta = (ClampMin = "1", ClampMax = "100"))
	int32 AttemptsPerPoint = 30;

	/**
	 * Keep only points inside the organic boundary.
	 * Leave off when feeding Voronoi Regions, so the cells outside the boundary become the rim.
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|Points")
	bool bInsideBoundaryOnly = false;

	UPROPERTY(EditAnywhere, Category = "MapForge|Points")
	FGameplayTagContainer PointTags;

	// Later: region/mask filter (Filter Points covers it until then).

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
