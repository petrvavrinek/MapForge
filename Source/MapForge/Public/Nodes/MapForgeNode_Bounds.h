#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNode_Bounds.generated.h"

/** Map extent centred on the instance origin, with an optional noise-warped organic boundary (impassable rim outside it). */
UCLASS(meta = (DisplayName = "Bounds", MapForgeCategory = "Domain & Sampling"))
class MAPFORGE_API UMapForgeNode_Bounds : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Full extent along X, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "1000"))
	float SizeX = 50000.f;

	/** Full extent along Y, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "1000"))
	float SizeY = 50000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds")
	bool bOrganicEdge = true;

	/** Minimum distance from the bounds rectangle to the boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "0", EditCondition = "bOrganicEdge"))
	float EdgeInset = 2000.f;

	/** Extra inward warp at the noise peaks, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "0", EditCondition = "bOrganicEdge"))
	float EdgeNoiseAmplitude = 5000.f;

	/** Roughly the number of bulges around the outline. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "0.1", EditCondition = "bOrganicEdge"))
	float EdgeNoiseFrequency = 3.f;

	/** Superellipse exponent: 2 = ellipse, higher = squarer outline. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "2", ClampMax = "16", EditCondition = "bOrganicEdge"))
	float CornerSquareness = 4.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Bounds", meta = (ClampMin = "16", ClampMax = "1024", EditCondition = "bOrganicEdge"))
	int32 BoundarySegments = 128;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
