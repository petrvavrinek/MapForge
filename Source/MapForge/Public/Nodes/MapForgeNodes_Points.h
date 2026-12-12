#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Points.generated.h"

/** Moves every point by a random offset. Optionally keeps points inside the organic boundary. */
UCLASS(meta = (DisplayName = "Jitter Points", MapForgeCategory = "Domain & Sampling"))
class MAPFORGE_API UMapForgeNode_JitterPoints : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Max offset, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Points", meta = (ClampMin = "0"))
	float Amount = 500.f;

	/** With a Domain connected: a point whose jittered position would leave the boundary keeps its old position. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Points")
	bool bKeepInsideBoundary = true;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Keeps the points that pass every enabled test (boundary, region tags, mask range, point tags). */
UCLASS(meta = (DisplayName = "Filter Points", MapForgeCategory = "Domain & Sampling"))
class MAPFORGE_API UMapForgeNode_FilterPoints : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Needs the Domain input. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	bool bInsideBoundaryOnly = true;

	/** Needs the Domain input. Distance the point must keep from the organic boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter", meta = (ClampMin = "0"))
	float MinDistanceFromBoundary = 0.f;

	/** Needs the Regions input. The region containing the point must have one of these tags (empty = any). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	FGameplayTagContainer RegionTags;

	/** Needs the Regions input. The region containing the point must have none of these tags. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	FGameplayTagContainer ExcludedRegionTags;

	/** Needs the Mask input. Mask value at the point must be in [MaskMin, MaskMax]. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	float MaskMin = 0.5f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	float MaskMax = 1.f;

	/** The point must have one of these tags (empty = any). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	FGameplayTagContainer PointTags;

	UPROPERTY(EditAnywhere, Category = "MapForge|Filter")
	FGameplayTagContainer ExcludedPointTags;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Seeded selection of N points, optionally weighted by point weight and spaced apart. */
UCLASS(meta = (DisplayName = "Select N", MapForgeCategory = "Domain & Sampling"))
class MAPFORGE_API UMapForgeNode_SelectN : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Select", meta = (ClampMin = "0"))
	int32 Count = 8;

	/** Points with a higher weight are more likely to be picked. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Select")
	bool bUseWeights = true;

	/** Picked points keep at least this distance from each other, cm (0 = off). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Select", meta = (ClampMin = "0"))
	float MinSpacing = 0.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
