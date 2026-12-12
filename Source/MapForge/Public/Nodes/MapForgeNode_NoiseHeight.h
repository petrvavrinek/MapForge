#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNode_NoiseHeight.generated.h"

/** Heightfield over the domain bounds from fBm (or ridged) noise with optional domain warp. */
UCLASS(meta = (DisplayName = "Noise Height", MapForgeCategory = "Height"))
class MAPFORGE_API UMapForgeNode_NoiseHeight : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Grid spacing, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Grid", meta = (ClampMin = "25"))
	float CellSize = 100.f;

	/** Chunk side, cm (rounded to whole cells). Matches realization chunks. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Grid", meta = (ClampMin = "500"))
	float ChunkSize = 6400.f;

	/** Height offset, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Noise")
	float BaseHeight = 0.f;

	/** Peak deviation from BaseHeight, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Noise", meta = (ClampMin = "0"))
	float Amplitude = 1500.f;

	/** Size of the largest features, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Noise", meta = (ClampMin = "100"))
	float Wavelength = 20000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Noise", meta = (ClampMin = "1", ClampMax = "12"))
	int32 Octaves = 5;

	UPROPERTY(EditAnywhere, Category = "MapForge|Noise", meta = (ClampMin = "1.1", ClampMax = "4"))
	float Lacunarity = 2.f;

	/** Amplitude multiplier per octave. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Noise", meta = (ClampMin = "0", ClampMax = "1"))
	float Gain = 0.5f;

	/** Ridged octaves: sharp crests and valleys. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Noise")
	bool bRidged = false;

	/** Domain warp offset, cm. 0 = off. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Warp", meta = (ClampMin = "0"))
	float WarpStrength = 3000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Warp", meta = (ClampMin = "100"))
	float WarpWavelength = 30000.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
